#include "platform/document_detector.hpp"
#include "core/document_title_parser.hpp"
#include "core/presentation_host.hpp"
#include "platform/win32/win32_powerpoint_exporter.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <sstream>
#include <vector>

namespace mint_ink {

namespace {

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                        out.data(), size, nullptr, nullptr);
    return out;
}

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::optional<std::string> resolve_from_windows_recent(const std::string& target_filename) {
    PWSTR recent_dir_w = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &recent_dir_w)) || !recent_dir_w) {
        return std::nullopt;
    }
    std::filesystem::path recent_dir(recent_dir_w);
    CoTaskMemFree(recent_dir_w);

    const std::string target_lower = to_lower_ascii(
        std::filesystem::path(target_filename).filename().string());

    std::error_code ec;
    if (!std::filesystem::exists(recent_dir, ec)) return std::nullopt;

    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, reinterpret_cast<void**>(&psl))) || !psl) {
        return std::nullopt;
    }
    IPersistFile* ppf = nullptr;
    if (FAILED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) || !ppf) {
        psl->Release();
        return std::nullopt;
    }

    std::optional<std::string> match;
    for (const auto& entry : std::filesystem::directory_iterator(recent_dir, ec)) {
        if (ec) break;
        if (entry.path().extension() != L".lnk") continue;

        if (SUCCEEDED(ppf->Load(entry.path().c_str(), STGM_READ))) {
            wchar_t resolved_w[MAX_PATH]{};
            if (SUCCEEDED(psl->GetPath(resolved_w, MAX_PATH, nullptr, SLGP_RAWPATH)) && resolved_w[0] != L'\0') {
                std::filesystem::path p(resolved_w);
                if (to_lower_ascii(p.filename().string()) == target_lower &&
                    std::filesystem::exists(p, ec)) {
                    match = wide_to_utf8(p.wstring());
                    break;
                }
            }
        }
    }

    ppf->Release();
    psl->Release();
    return match;
}

std::optional<std::string> resolve_from_common_win_dirs(const std::string& target_filename) {
    const std::string target_lower = to_lower_ascii(
        std::filesystem::path(target_filename).filename().string());

    const KNOWNFOLDERID folders[] = {FOLDERID_Documents, FOLDERID_Desktop, FOLDERID_Downloads};
    std::error_code ec;
    for (const auto& fid : folders) {
        PWSTR dir_w = nullptr;
        if (FAILED(SHGetKnownFolderPath(fid, 0, nullptr, &dir_w)) || !dir_w) continue;
        std::filesystem::path root(dir_w);
        CoTaskMemFree(dir_w);

        if (!std::filesystem::exists(root, ec)) continue;
        for (auto it = std::filesystem::recursive_directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec);
             it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) continue;
            if (it.depth() > 2) {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec)) continue;
            if (to_lower_ascii(it->path().filename().string()) == target_lower) {
                return wide_to_utf8(it->path().wstring());
            }
        }
    }
    return std::nullopt;
}

std::optional<std::string> resolve_common_win_dirs_by_stem(const std::string& stem,
                                                           DocumentFormat fmt) {
    if (stem.empty()) return std::nullopt;
    const std::string stem_lower = to_lower_ascii(stem);
    const KNOWNFOLDERID folders[] = {FOLDERID_Documents, FOLDERID_Desktop, FOLDERID_Downloads};
    std::error_code ec;
    std::optional<std::string> best;
    std::filesystem::file_time_type best_time{};

    for (const auto& fid : folders) {
        PWSTR dir_w = nullptr;
        if (FAILED(SHGetKnownFolderPath(fid, 0, nullptr, &dir_w)) || !dir_w) continue;
        std::filesystem::path root(dir_w);
        CoTaskMemFree(dir_w);

        if (!std::filesystem::exists(root, ec)) continue;
        for (auto it = std::filesystem::recursive_directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec);
             it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) continue;
            if (it.depth() > 3) {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec)) continue;
            const auto& p = it->path();
            if (detect_format_from_path(wide_to_utf8(p.wstring())) != fmt) continue;
            if (to_lower_ascii(p.stem().string()) != stem_lower) continue;
            const auto t = std::filesystem::last_write_time(p, ec);
            if (!best || t > best_time) {
                best = wide_to_utf8(p.wstring());
                best_time = t;
            }
        }
    }
    return best;
}

std::optional<std::string> resolve_recent_by_stem(const std::string& stem, DocumentFormat fmt) {
    if (stem.empty()) return std::nullopt;
    PWSTR recent_dir_w = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &recent_dir_w)) || !recent_dir_w) return std::nullopt;
    std::filesystem::path recent_dir(recent_dir_w);
    CoTaskMemFree(recent_dir_w);

    const std::string stem_lower = to_lower_ascii(stem);
    std::error_code ec;
    if (!std::filesystem::exists(recent_dir, ec)) return std::nullopt;

    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, reinterpret_cast<void**>(&psl))) || !psl) return std::nullopt;
    IPersistFile* ppf = nullptr;
    if (FAILED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) || !ppf) { psl->Release(); return std::nullopt; }

    std::optional<std::string> match;
    std::filesystem::file_time_type best_time{};
    for (const auto& entry : std::filesystem::directory_iterator(recent_dir, ec)) {
        if (ec) break;
        if (entry.path().extension() != L".lnk") continue;
        if (SUCCEEDED(ppf->Load(entry.path().c_str(), STGM_READ))) {
            wchar_t resolved_w[MAX_PATH]{};
            if (SUCCEEDED(psl->GetPath(resolved_w, MAX_PATH, nullptr, SLGP_RAWPATH)) && resolved_w[0] != L'\0') {
                std::filesystem::path p(resolved_w);
                if (detect_format_from_path(wide_to_utf8(p.wstring())) != fmt) continue;
                if (!std::filesystem::exists(p, ec)) continue;
                if (to_lower_ascii(p.stem().string()) != stem_lower) continue;
                const auto t = std::filesystem::last_write_time(entry.path(), ec);
                if (!match || t > best_time) { match = wide_to_utf8(p.wstring()); best_time = t; }
            }
        }
    }
    ppf->Release();
    psl->Release();
    return match;
}

// Recorrer Recientes y las carpetas del usuario es caro y la detección se repite
// varias veces por segundo: se recuerda el resultado, también si no hubo.
template <typename Search>
std::optional<std::string> cached_search(const std::string& key, Search&& search) {
    using Clock = std::chrono::steady_clock;
    struct Entry {
        std::optional<std::string> result;
        Clock::time_point expires;
    };
    constexpr std::chrono::seconds kLifetime{5};
    // Sin destruir al salir: un sondeo en segundo plano puede seguir en marcha.
    static auto* mutex = new std::mutex;
    static auto* entries = new std::map<std::string, Entry>;
    {
        const std::lock_guard<std::mutex> lock(*mutex);
        const auto it = entries->find(key);
        if (it != entries->end() && Clock::now() < it->second.expires) {
            return it->second.result;
        }
    }
    auto result = search();
    const std::lock_guard<std::mutex> lock(*mutex);
    if (entries->size() > 64) entries->clear();
    (*entries)[key] = Entry{result, Clock::now() + kLifetime};
    return result;
}

std::optional<std::string> find_by_filename(const std::string& filename) {
    return cached_search("name:" + filename, [&]() {
        auto found = resolve_from_windows_recent(filename);
        return found ? found : resolve_from_common_win_dirs(filename);
    });
}

std::optional<std::string> find_by_stem(const std::string& stem, DocumentFormat fmt) {
    return cached_search(
        "stem:" + std::to_string(static_cast<int>(fmt)) + ":" + stem, [&]() {
            auto found = resolve_recent_by_stem(stem, fmt);
            return found ? found : resolve_common_win_dirs_by_stem(stem, fmt);
        });
}

bool is_deckcraft_identity(const std::string& title, const std::string& class_name) {
    return identify_presentation_host(title, class_name) == FocusedApp::DECKCRAFT;
}

bool looks_like_known_document_editor(const std::string& title, const std::string& class_name) {
    return is_known_presentation_host(title, class_name);
}

}  // namespace

bool DocumentDetector::is_window_open(std::uintptr_t native_window_id) {
    if (native_window_id == 0) return true;
    return IsWindow(reinterpret_cast<HWND>(native_window_id)) != FALSE;
}

bool DocumentDetector::is_slideshow_visible() {
    // Solo PowerPoint: su proyección usa una ventana de clase propia.
    const HWND show = FindWindowW(L"screenClass", nullptr);
    return show != nullptr && IsWindowVisible(show);
}

bool DocumentDetector::is_slideshow_focused() {
    wchar_t window_class[32]{};
    const HWND foreground = GetForegroundWindow();
    return foreground != nullptr && GetClassNameW(foreground, window_class, 32) > 0 &&
           std::wstring(window_class) == L"screenClass";
}

std::optional<DetectedDocument> DocumentDetector::detect_visible_document(
    HWND own_canvas_win, HWND own_toolbar_win, std::string* diagnostic_out) {
    std::ostringstream diagnostic;
    diagnostic << "Diagnóstico de ventanas Win32 candidatas:";

    for (HWND hwnd = GetTopWindow(nullptr); hwnd != nullptr; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
        if (hwnd == own_canvas_win || hwnd == own_toolbar_win) continue;
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) continue;
        // Ninguna ventana propia es un documento. Además, leer su título desde
        // otro hilo esperaría a la interfaz.
        DWORD owner_pid = 0;
        GetWindowThreadProcessId(hwnd, &owner_pid);
        if (owner_pid == GetCurrentProcessId()) continue;

        const LONG ex_style = GetWindowLongW(hwnd, GWL_EXSTYLE);
        if ((ex_style & WS_EX_TOOLWINDOW) != 0) continue;

        RECT rc{};
        if (!GetWindowRect(hwnd, &rc)) continue;
        const int ww = rc.right - rc.left;
        const int wh = rc.bottom - rc.top;
        if (ww <= 10 || wh <= 10) continue;

        wchar_t title_w[512]{};
        const int len = GetWindowTextW(hwnd, title_w, 512);
        if (len <= 0) continue;

        const std::string title = wide_to_utf8(std::wstring(title_w, static_cast<std::size_t>(len)));
        auto cand = extract_document_candidate_from_title(title);

        wchar_t class_w[256]{};
        const int class_len = GetClassNameW(hwnd, class_w, 256);
        const std::string class_name = class_len > 0
            ? wide_to_utf8(std::wstring(class_w, static_cast<std::size_t>(class_len)))
            : std::string{};
        const FocusedApp host = identify_presentation_host(title, class_name);
        const bool resolves_document_stem =
            host == FocusedApp::ONLYOFFICE || host == FocusedApp::POWERPOINT;

        std::error_code ec;
        std::optional<std::string> resolved;
        DocumentFormat fmt = cand ? cand->format : DocumentFormat::UNKNOWN;
        if (!cand && is_deckcraft_identity(title, class_name)) {
            fmt = DocumentFormat::PPTX;
        }

        // PowerPoint puede omitir la extensión y el nombre del archivo en sus
        // títulos de ventana. Resolverlo por COM usando el HWND exacto evita
        // inferir PPTX/PPTM a partir del nombre visible.
        std::string powerpoint_com_diagnostic;
        if (host == FocusedApp::POWERPOINT) {
            std::filesystem::path com_path;
            if (resolve_open_powerpoint_document(
                    reinterpret_cast<std::uintptr_t>(hwnd), com_path,
                    &powerpoint_com_diagnostic)) {
                const std::string com_path_utf8 = wide_to_utf8(com_path.wstring());
                const DocumentFormat com_format = detect_format_from_path(com_path_utf8);
                if ((com_format == DocumentFormat::PPTX ||
                     com_format == DocumentFormat::PPTM) &&
                    std::filesystem::is_regular_file(com_path, ec)) {
                    resolved = com_path_utf8;
                    fmt = com_format;
                } else {
                    powerpoint_com_diagnostic +=
                        "FullName no corresponde a un archivo PPTX/PPTM accesible.\n";
                }
            }
        }

        // Solo si PowerPoint no lo confirmó: buscar en disco es lo más lento.
        if (!resolved && cand) {
            std::filesystem::path direct_p(cand->filename);
            if (direct_p.is_absolute() && std::filesystem::exists(direct_p, ec)) {
                resolved = cand->filename;
            }
            if (!resolved) resolved = find_by_filename(cand->filename);
        }

        // PowerPoint y ONLYOFFICE suelen omitir la extensión del archivo
        // en el título. Reutilizar la resolución por nombre base evita exigir
        // una integración específica de PowerPoint para identificar el PPTX.
        std::string title_stem;
        if (!resolved && resolves_document_stem) {
            title_stem = cand ? std::filesystem::path(cand->filename).stem().string()
                              : document_stem_from_title(title);
            if (title_stem.empty()) title_stem = document_stem_from_title(title);
            if (!title_stem.empty()) {
                if (fmt == DocumentFormat::UNKNOWN) {
                    resolved = find_by_stem(title_stem, DocumentFormat::PPTX);
                    if (resolved) fmt = DocumentFormat::PPTX;
                } else if (fmt == DocumentFormat::PPTX || fmt == DocumentFormat::PPTM) {
                    resolved = find_by_stem(title_stem, fmt);
                } else if (fmt == DocumentFormat::PDF && host == FocusedApp::ONLYOFFICE) {
                    resolved = find_by_stem(title_stem, DocumentFormat::PDF);
                }

                // ONLYOFFICE también puede presentar PDFs sin extensión; no
                // inferir PDF para PowerPoint a partir de un nombre ambiguo.
                if (!resolved && fmt == DocumentFormat::UNKNOWN &&
                    host == FocusedApp::ONLYOFFICE) {
                    resolved = find_by_stem(title_stem, DocumentFormat::PDF);
                    if (resolved) fmt = DocumentFormat::PDF;
                }
            }
        }
        // Diagnóstico acotado a ventanas relacionadas con presentaciones o
        // títulos que contienen una extensión reconocible. No altera la selección.
        const std::string title_lower = to_lower_ascii(title);
        const bool diagnostic_candidate =
            host != FocusedApp::OTHER || cand.has_value() ||
            title_lower.find("powerpoint") != std::string::npos ||
            title_lower.find("ppt") != std::string::npos ||
            title_lower.find("onlyoffice") != std::string::npos ||
            title_lower.find("deckcraft") != std::string::npos ||
            title_lower.find("impress") != std::string::npos;
        if (diagnostic_candidate) {
            diagnostic << "\n[ventana]"
                       << " hwnd=0x" << std::hex
                       << reinterpret_cast<std::uintptr_t>(hwnd) << std::dec
                       << " pid=" << owner_pid
                       << " title=\"" << title << "\""
                       << " class=\"" << class_name << "\""
                       << " host=" << static_cast<int>(host)
                       << " candidate=\"" << (cand ? cand->filename : std::string{}) << "\""
                       << " format=" << static_cast<int>(fmt)
                       << " resolved=\"" << (resolved ? *resolved : std::string{}) << "\"";
            if (!powerpoint_com_diagnostic.empty()) {
                diagnostic << " com=\"" << powerpoint_com_diagnostic << "\"";
            }
            if (fmt == DocumentFormat::UNKNOWN) {
                diagnostic << " decision=descartada_formato_desconocido";
            } else if (!resolved && !looks_like_known_document_editor(title, class_name)) {
                diagnostic << " decision=descartada_editor_no_reconocido";
            } else if (!resolved) {
                diagnostic << " decision=editor_reconocido_sin_ruta";
            } else {
                diagnostic << " decision=documento_resuelto";
            }
        }

        if (fmt == DocumentFormat::UNKNOWN) continue;

        if (!resolved) {
            if (!looks_like_known_document_editor(title, class_name)) continue;
            DetectedDocument doc;
            doc.file_path.clear();
            doc.display_name = cand ? cand->filename
                                    : (title_stem.empty() ? title : title_stem);
            doc.format = fmt;
            doc.win_x = rc.left;
            doc.win_y = rc.top;
            doc.win_w = ww;
            doc.win_h = wh;
            doc.window_title = title;
            doc.window_class = class_name;
            doc.native_window_id = reinterpret_cast<std::uintptr_t>(hwnd);
            return doc;
        }

        DetectedDocument doc;
        doc.file_path = *resolved;
        doc.display_name = std::filesystem::path(*resolved).filename().string();
        doc.format = fmt;
        doc.win_x = rc.left;
        doc.win_y = rc.top;
        doc.win_w = ww;
        doc.win_h = wh;
        doc.window_title = title;
        doc.window_class = class_name;
        doc.native_window_id = reinterpret_cast<std::uintptr_t>(hwnd);
        return doc;
    }

    if (diagnostic_out) {
        *diagnostic_out = diagnostic.str();
    }
    return std::nullopt;
}

}  // namespace mint_ink
