#include "platform/document_detector.hpp"
#include "core/document_title_parser.hpp"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <glib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace mint_ink {

namespace {

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string get_utf8_window_title(Display* dpy, Window win) {
    Atom net_wm_name = XInternAtom(dpy, "_NET_WM_NAME", False);
    Atom utf8_string = XInternAtom(dpy, "UTF8_STRING", False);
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned long bytes_after = 0;
    unsigned char* prop = nullptr;

    if (net_wm_name != None && utf8_string != None &&
        XGetWindowProperty(dpy, win, net_wm_name, 0, 4096, False, utf8_string,
                           &actual_type, &actual_format, &nitems, &bytes_after, &prop) == Success &&
        prop != nullptr) {
        std::string title(reinterpret_cast<const char*>(prop), nitems);
        XFree(prop);
        if (!title.empty()) return title;
    }

    char* wm_name = nullptr;
    if (XFetchName(dpy, win, &wm_name) && wm_name != nullptr) {
        std::string title(wm_name);
        XFree(wm_name);
        return title;
    }
    return {};
}

std::string get_window_class(Display* dpy, Window win) {
    XClassHint hint{};
    if (!XGetClassHint(dpy, win, &hint)) return {};
    std::string out;
    if (hint.res_name) {
        out += hint.res_name;
        XFree(hint.res_name);
    }
    if (hint.res_class) {
        if (!out.empty()) out += ' ';
        out += hint.res_class;
        XFree(hint.res_class);
    }
    return out;
}

bool is_deckcraft_identity(const std::string& title, const std::string& wm_class);

bool looks_like_supported_doc_app(const std::string& title, const std::string& wm_class) {
    const std::string t = to_lower_ascii(title);
    const std::string c = to_lower_ascii(wm_class);
    return t.find("onlyoffice") != std::string::npos ||
           t.find("desktopeditors") != std::string::npos ||
           c.find("onlyoffice") != std::string::npos ||
           c.find("desktopeditors") != std::string::npos ||
           c.find("libreoffice-impress") != std::string::npos ||
           c.find("soffice") != std::string::npos ||
           is_deckcraft_identity(title, wm_class) ||
           t.find(".pdf") != std::string::npos ||
           t.find(".pptx") != std::string::npos;
}

bool is_deckcraft_identity(const std::string& title, const std::string& wm_class) {
    const std::string t = to_lower_ascii(title);
    const std::string c = to_lower_ascii(wm_class);
    return t.find("deckcraft") != std::string::npos ||
           c.find("deckcraft") != std::string::npos ||
           c.find("ai.storyteller.deckcraft") != std::string::npos;
}

bool looks_like_known_document_editor(const std::string& title, const std::string& wm_class) {
    const std::string t = to_lower_ascii(title);
    const std::string c = to_lower_ascii(wm_class);
    return t.find("onlyoffice") != std::string::npos ||
           t.find("desktopeditors") != std::string::npos ||
           c.find("onlyoffice") != std::string::npos ||
           c.find("desktopeditors") != std::string::npos ||
           t.find("libreoffice impress") != std::string::npos ||
           c.find("libreoffice-impress") != std::string::npos ||
           c.find("impress") != std::string::npos ||
           t.find("powerpoint") != std::string::npos ||
           t.find("powerpnt") != std::string::npos ||
           c.find("powerpoint") != std::string::npos ||
           c.find("powerpnt") != std::string::npos ||
           is_deckcraft_identity(title, wm_class);
}

uint32_t get_window_pid(Display* dpy, Window win) {
    Atom pid_atom = XInternAtom(dpy, "_NET_WM_PID", False);
    if (pid_atom == None) return 0;

    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned long bytes_after = 0;
    unsigned char* prop = nullptr;
    if (XGetWindowProperty(dpy, win, pid_atom, 0, 1, False, XA_CARDINAL,
                           &actual_type, &actual_format, &nitems, &bytes_after, &prop) == Success &&
        prop != nullptr) {
        uint32_t pid = 0;
        if (nitems >= 1 && actual_format == 32) {
            pid = static_cast<uint32_t>(*reinterpret_cast<unsigned long*>(prop));
        }
        XFree(prop);
        return pid;
    }
    return 0;
}

bool get_window_rect(Display* dpy, Window win, int& x, int& y, int& w, int& h) {
    XWindowAttributes attrs{};
    if (!XGetWindowAttributes(dpy, win, &attrs)) return false;
    if (attrs.map_state != IsViewable || attrs.width <= 10 || attrs.height <= 10) return false;

    Window child = None;
    int rx = 0;
    int ry = 0;
    XTranslateCoordinates(dpy, win, DefaultRootWindow(dpy), 0, 0, &rx, &ry, &child);
    x = rx;
    y = ry;
    w = attrs.width;
    h = attrs.height;
    return true;
}

uint32_t resolve_host_pid_for_window(uint32_t window_pid, const std::string& wm_class) {
    if (window_pid == 0) return 0;

    const std::string class_lower = to_lower_ascii(wm_class);
    std::vector<std::string> class_tokens;
    {
        std::istringstream ss(class_lower);
        std::string token;
        while (ss >> token) {
            if (!token.empty()) class_tokens.push_back(token);
        }
    }

    uint32_t fallback = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", ec)) {
        if (ec) break;
        if (!entry.is_directory(ec)) continue;
        const std::string name = entry.path().filename().string();
        if (name.empty() || !std::all_of(name.begin(), name.end(), ::isdigit)) continue;

        std::ifstream status(entry.path() / "status");
        if (!status.is_open()) continue;
        std::string line;
        std::vector<uint32_t> nspids;
        while (std::getline(status, line)) {
            if (line.rfind("NSpid:", 0) != 0) continue;
            std::istringstream values(line.substr(6));
            uint32_t value = 0;
            while (values >> value) nspids.push_back(value);
            break;
        }
        if (nspids.size() < 2 || nspids.back() != window_pid) continue;

        const uint32_t host_pid = nspids.front();
        if (host_pid == 0) continue;

        std::ifstream comm(entry.path() / "comm");
        std::string comm_name;
        std::getline(comm, comm_name);
        const std::string comm_lower = to_lower_ascii(comm_name);
        const bool class_matches_comm =
            !comm_lower.empty() && class_lower.find(comm_lower) != std::string::npos;
        const bool token_matches_comm = std::any_of(
            class_tokens.begin(), class_tokens.end(), [&](const std::string& token) {
                return comm_lower.find(token) != std::string::npos;
            });
        if (class_matches_comm || token_matches_comm) {
            return host_pid;
        }
        if (fallback == 0) fallback = host_pid;
    }

    if (fallback != 0) return fallback;

    // La ventana no está en un namespace de PID distinto (p. ej. app nativa).
    const std::filesystem::path proc_dir = std::filesystem::path("/proc") / std::to_string(window_pid);
    if (std::filesystem::exists(proc_dir, ec)) return window_pid;
    return 0;
}

std::optional<std::string> resolve_from_proc_pid(uint32_t pid,
                                                 const std::string& target_filename,
                                                 DocumentFormat expected_fmt) {
    if (pid == 0) return std::nullopt;
    const std::string target_lower = to_lower_ascii(
        std::filesystem::path(target_filename).filename().string());
    std::error_code ec;

    // 1. Check /proc/<pid>/fd/* symlinks
    std::filesystem::path fd_dir = std::filesystem::path("/proc") / std::to_string(pid) / "fd";
    if (std::filesystem::exists(fd_dir, ec)) {
        std::optional<std::string> fallback_fmt_match;
        for (const auto& entry : std::filesystem::directory_iterator(fd_dir, ec)) {
            if (ec) break;
            std::filesystem::path target = std::filesystem::read_symlink(entry.path(), ec);
            if (ec || target.empty()) continue;
            if (detect_format_from_path(target.string()) != expected_fmt) continue;
            if (!std::filesystem::exists(target, ec)) continue;

            const std::string base_lower = to_lower_ascii(target.filename().string());
            if (base_lower == target_lower) {
                return target.string();
            }
            if (!fallback_fmt_match) {
                fallback_fmt_match = target.string();
            }
        }
        if (fallback_fmt_match) return fallback_fmt_match;
    }

    // 2. Check /proc/<pid>/cmdline NUL-separated args
    std::filesystem::path cmd_path = std::filesystem::path("/proc") / std::to_string(pid) / "cmdline";
    std::ifstream cmd_in(cmd_path, std::ios::binary);
    if (cmd_in.is_open()) {
        std::string buf((std::istreambuf_iterator<char>(cmd_in)), std::istreambuf_iterator<char>());
        std::size_t start = 0;
        while (start < buf.size()) {
            const std::size_t end = buf.find('\0', start);
            const std::string arg = (end == std::string::npos) ? buf.substr(start) : buf.substr(start, end - start);
            if (!arg.empty() && detect_format_from_path(arg) == expected_fmt &&
                std::filesystem::exists(arg, ec)) {
                if (to_lower_ascii(std::filesystem::path(arg).filename().string()) == target_lower) {
                    return arg;
                }
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }

    return std::nullopt;
}

std::optional<std::string> resolve_from_common_dirs(const std::string& target_filename) {
    const char* home = std::getenv("HOME");
    if (!home) return std::nullopt;
    const std::filesystem::path home_path(home);
    const std::string target_lower = to_lower_ascii(
        std::filesystem::path(target_filename).filename().string());

    const std::vector<std::filesystem::path> roots = {
        home_path / "Documentos",
        home_path / "Documents",
        home_path / "Escritorio",
        home_path / "Desktop",
        home_path / "Descargas",
        home_path / "Downloads",
        home_path
    };

    std::error_code ec;
    for (const auto& root : roots) {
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
                return it->path().string();
            }
        }
    }
    return std::nullopt;
}

std::optional<std::string> find_any_open_document_in_proc(uint32_t pid,
                                                           DocumentFormat expected_fmt) {
    if (pid == 0) return std::nullopt;
    std::error_code ec;

    auto scan_dir = [&](const std::filesystem::path& dir) -> std::optional<std::string> {
        if (!std::filesystem::exists(dir, ec)) return std::nullopt;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) break;
            std::filesystem::path target = std::filesystem::read_symlink(entry.path(), ec);
            if (ec || target.empty()) continue;
            if (detect_format_from_path(target.string()) != expected_fmt) continue;
            if (!std::filesystem::exists(target, ec)) continue;
            return target.string();
        }
        return std::nullopt;
    };

    // 1) FDs del PID de la ventana.
    if (auto p = scan_dir(std::filesystem::path("/proc") / std::to_string(pid) / "fd")) return p;

    // 2) Hijos declarados por /proc/<pid>/task/*/children (algunas builds).
    std::filesystem::path task_dir = std::filesystem::path("/proc") / std::to_string(pid) / "task";
    if (std::filesystem::exists(task_dir, ec)) {
        for (const auto& task : std::filesystem::directory_iterator(task_dir, ec)) {
            if (ec) break;
            std::filesystem::path children = task.path() / "children";
            std::ifstream in(children);
            std::string child_pid;
            while (in >> child_pid) {
                if (auto p = scan_dir(std::filesystem::path("/proc") / child_pid / "fd")) return p;
            }
        }
    }

    // 3) Fallback: buscar procesos descendientes por PPID (OnlyOffice usa varios procesos).
    std::vector<uint32_t> stack{pid};
    for (std::size_t i = 0; i < stack.size() && i < 64; ++i) {
        const uint32_t parent = stack[i];
        for (const auto& entry : std::filesystem::directory_iterator("/proc", ec)) {
            if (ec) break;
            if (!entry.is_directory(ec)) continue;
            const std::string name = entry.path().filename().string();
            if (name.empty() || !std::all_of(name.begin(), name.end(), ::isdigit)) continue;
            std::ifstream stat(entry.path() / "stat");
            if (!stat.is_open()) continue;
            std::string stat_line;
            std::getline(stat, stat_line);
            // format: pid (comm) state ppid ...
            const auto rparen = stat_line.rfind(')');
            if (rparen == std::string::npos || rparen + 4 >= stat_line.size()) continue;
            std::istringstream rest(stat_line.substr(rparen + 2));
            char state = 0;
            uint32_t ppid = 0;
            rest >> state >> ppid;
            if (ppid != parent) continue;
            uint32_t child = static_cast<uint32_t>(std::strtoul(name.c_str(), nullptr, 10));
            if (child == 0) continue;
            if (std::find(stack.begin(), stack.end(), child) == stack.end()) {
                stack.push_back(child);
                if (auto p = scan_dir(entry.path() / "fd")) return p;
            }
        }
    }

    // 4) Último recurso para OnlyOffice: cualquier proceso desktopeditors con el doc abierto.
    //    Solo se usa cuando ya sabemos que la ventana es de OnlyOffice (el caller filtra).
    for (const auto& entry : std::filesystem::directory_iterator("/proc", ec)) {
        if (ec) break;
        if (!entry.is_directory(ec)) continue;
        const std::string name = entry.path().filename().string();
        if (name.empty() || !std::all_of(name.begin(), name.end(), ::isdigit)) continue;
        std::ifstream comm(entry.path() / "comm");
        std::string comm_name;
        std::getline(comm, comm_name);
        std::string comm_lower = comm_name;
        std::transform(comm_lower.begin(), comm_lower.end(), comm_lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (comm_lower.find("desktopeditors") == std::string::npos &&
            comm_lower.find("editors_helper") == std::string::npos &&
            comm_lower.find("onlyoffice") == std::string::npos) {
            continue;
        }
        if (auto p = scan_dir(entry.path() / "fd")) return p;
    }

    return std::nullopt;
}

std::optional<std::string> find_recent_document_by_stem(const std::string& stem,
                                                        DocumentFormat expected_fmt) {
    if (stem.empty()) return std::nullopt;
    const char* home = std::getenv("HOME");
    if (!home) return std::nullopt;
    std::filesystem::path xbel = std::filesystem::path(home) / ".local" / "share" / "recently-used.xbel";
    std::error_code ec;
    if (!std::filesystem::exists(xbel, ec)) return std::nullopt;
    std::ifstream in(xbel);
    if (!in.is_open()) return std::nullopt;

    const std::string stem_lower = to_lower_ascii(stem);
    std::string line;
    std::optional<std::string> last;
    while (std::getline(in, line)) {
        const std::size_t pos = line.find("href=\"file://");
        if (pos == std::string::npos) continue;
        const std::size_t start = pos + 6;
        const std::size_t end = line.find('"', start);
        if (end == std::string::npos) continue;
        const std::string decoded = decode_file_uri(line.substr(start, end - start));
        if (detect_format_from_path(decoded) != expected_fmt) continue;
        if (!std::filesystem::exists(decoded, ec)) continue;
        const std::string base_stem = to_lower_ascii(std::filesystem::path(decoded).stem().string());
        if (base_stem == stem_lower) last = decoded;
    }
    return last;
}

std::optional<std::string> resolve_from_common_dirs_by_stem(const std::string& stem,
                                                            DocumentFormat expected_fmt) {
    if (stem.empty()) return std::nullopt;
    const char* home = std::getenv("HOME");
    if (!home) return std::nullopt;
    const std::filesystem::path home_path(home);
    const std::string stem_lower = to_lower_ascii(stem);

    const std::vector<std::filesystem::path> roots = {
        home_path / "Documentos",
        home_path / "Documents",
        home_path / "Escritorio",
        home_path / "Desktop",
        home_path / "Descargas",
        home_path / "Downloads",
        home_path
    };

    std::error_code ec;
    std::optional<std::string> best;
    std::filesystem::file_time_type best_time{};
    for (const auto& root : roots) {
        if (!std::filesystem::exists(root, ec)) continue;
        for (auto it = std::filesystem::recursive_directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec);
             it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) continue;
            if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
            if (!it->is_regular_file(ec)) continue;
            const auto& p = it->path();
            if (detect_format_from_path(p.string()) != expected_fmt) continue;
            if (to_lower_ascii(p.stem().string()) != stem_lower) continue;
            const auto t = std::filesystem::last_write_time(p, ec);
            if (!best || t > best_time) { best = p.string(); best_time = t; }
        }
    }
    return best;
}

std::optional<std::string> resolve_document_path(uint32_t pid,
                                                 const TitleDocumentCandidate& cand,
                                                 bool allow_unmatched_open_file = true) {
    std::error_code ec;
    std::filesystem::path p(cand.filename);
    if (p.is_absolute() && std::filesystem::exists(p, ec)) {
        return p.string();
    }

    if (auto path = resolve_from_proc_pid(pid, cand.filename, cand.format)) {
        return path;
    }

    if (const char* home = std::getenv("HOME")) {
        std::filesystem::path xbel = std::filesystem::path(home) / ".local" / "share" / "recently-used.xbel";
        if (auto path = find_in_recently_used_xbel(xbel, cand.filename)) {
            return path;
        }
    }

    if (auto path = resolve_from_common_dirs(cand.filename)) {
        return path;
    }

    // Fallback por nombre base (sin extensión) para casos donde el título/URI
    // difiere ligeramente del nombre real.
    const std::string stem = std::filesystem::path(cand.filename).stem().string();
    if (auto path = find_recent_document_by_stem(stem, cand.format)) {
        return path;
    }
    if (auto path = resolve_from_common_dirs_by_stem(stem, cand.format)) {
        return path;
    }
    if (allow_unmatched_open_file) {
        if (auto path = find_any_open_document_in_proc(pid, cand.format)) {
            return path;
        }
    }

    return std::nullopt;
}

// Consulta la instancia DeckCraft ya abierta mediante su cliente oficial.
// Se exige que document.inspect (documento activo) coincida con uno de los
// documentos reportados por ui.inspect; nunca se elige un archivo reciente.
std::optional<std::string> query_deckcraft_active_pptx() {
    auto run_app_method = [](const char* method) -> std::optional<nlohmann::json> {
        gchar* argv[] = {
            const_cast<gchar*>("deckcraft-cli"),
            const_cast<gchar*>("app"),
            const_cast<gchar*>("--method"),
            const_cast<gchar*>(method),
            const_cast<gchar*>("{}"),
            nullptr
        };
        gchar* stdout_text = nullptr;
        gchar* stderr_text = nullptr;
        gint wait_status = 0;
        GError* error = nullptr;
        const gboolean spawned = g_spawn_sync(
            nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
            &stdout_text, &stderr_text, &wait_status, &error);
        if (!spawned) {
            if (error) g_error_free(error);
            g_free(stdout_text);
            g_free(stderr_text);
            return std::nullopt;
        }

        GError* status_error = nullptr;
        const gboolean exited_ok = g_spawn_check_wait_status(wait_status, &status_error);
        if (!exited_ok) {
            if (status_error) g_error_free(status_error);
            g_free(stdout_text);
            g_free(stderr_text);
            return std::nullopt;
        }
        g_free(stderr_text);

        std::optional<nlohmann::json> result;
        try {
            if (stdout_text && *stdout_text) {
                result = nlohmann::json::parse(stdout_text);
            }
        } catch (const nlohmann::json::exception&) {
            result = std::nullopt;
        }
        g_free(stdout_text);
        return result;
    };

    const auto ui = run_app_method("ui.inspect");
    const auto document = run_app_method("document.inspect");
    if (!ui || !document || !ui->is_object() || !document->is_object()) {
        return std::nullopt;
    }

    const auto docs_it = ui->find("documents");
    const auto path_it = document->find("path");
    if (docs_it == ui->end() || !docs_it->is_array() ||
        path_it == document->end() || !path_it->is_string()) {
        return std::nullopt;
    }

    const std::string active_path = path_it->get<std::string>();
    if (active_path.empty()) return std::nullopt;

    std::error_code ec;
    const std::filesystem::path active(active_path);
    if (!active.is_absolute() || !std::filesystem::is_regular_file(active, ec)) {
        return std::nullopt;
    }
    if (to_lower_ascii(active.extension().string()) != ".pptx") {
        return std::nullopt;
    }

    // ui.inspect lista los documentos abiertos; document.inspect identifica
    // cuál está activo. Deben referirse inequívocamente al mismo archivo.
    bool active_is_open = false;
    for (const auto& item : *docs_it) {
        if (!item.is_object()) continue;
        const auto item_path = item.find("path");
        if (item_path == item.end() || !item_path->is_string()) continue;
        const std::filesystem::path listed(item_path->get<std::string>());
        std::error_code listed_ec;
        const auto listed_abs = std::filesystem::weakly_canonical(listed, listed_ec);
        const auto active_abs = std::filesystem::weakly_canonical(active, ec);
        if (!listed_ec && !ec && listed_abs == active_abs) {
            active_is_open = true;
            break;
        }
    }
    if (!active_is_open) return std::nullopt;

    const auto canonical = std::filesystem::weakly_canonical(active, ec);
    return ec ? std::optional<std::string>(active.string())
              : std::optional<std::string>(canonical.string());
}

}  // namespace

bool DocumentDetector::save_deckcraft_active_pptx(
    const std::string& expected_path, std::string* error_out) {
    auto run_app_method = [](const char* method) -> std::optional<nlohmann::json> {
        gchar* argv[] = {
            const_cast<gchar*>("deckcraft-cli"),
            const_cast<gchar*>("app"),
            const_cast<gchar*>("--method"),
            const_cast<gchar*>(method),
            const_cast<gchar*>("{}"),
            nullptr
        };
        gchar* stdout_text = nullptr;
        gchar* stderr_text = nullptr;
        gint wait_status = 0;
        GError* error = nullptr;
        const gboolean spawned = g_spawn_sync(
            nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
            &stdout_text, &stderr_text, &wait_status, &error);
        if (!spawned) {
            if (error) g_error_free(error);
            g_free(stdout_text);
            g_free(stderr_text);
            return std::nullopt;
        }

        GError* status_error = nullptr;
        const gboolean exited_ok = g_spawn_check_wait_status(wait_status, &status_error);
        if (!exited_ok) {
            if (status_error) g_error_free(status_error);
            g_free(stdout_text);
            g_free(stderr_text);
            return std::nullopt;
        }

        std::optional<nlohmann::json> result;
        try {
            if (stdout_text && *stdout_text) {
                result = nlohmann::json::parse(stdout_text);
            }
        } catch (const nlohmann::json::exception&) {
            result = std::nullopt;
        }
        g_free(stdout_text);
        g_free(stderr_text);
        return result;
    };

    auto same_active_document = [&](const nlohmann::json& state) {
        if (!state.is_object()) return false;
        const auto path_it = state.find("path");
        if (path_it == state.end() || !path_it->is_string()) return false;
        std::error_code ec_a, ec_b;
        const auto expected = std::filesystem::weakly_canonical(expected_path, ec_a);
        const auto actual = std::filesystem::weakly_canonical(path_it->get<std::string>(), ec_b);
        return !ec_a && !ec_b && expected == actual;
    };

    // No guardar un documento distinto al que Mint Ink tiene vinculado.
    const auto before = run_app_method("document.inspect");
    if (!before || !same_active_document(*before)) {
        if (error_out) *error_out =
            "DeckCraft no confirmó que el PPTX activo sea el mismo archivo que Mint Ink tiene abierto.";
        return false;
    }

    // Guardar una copia previa para poder recuperar overlays Mint Ink que
    // DeckCraft no conserva al serializar el PPTX.
    const auto backup_dir = std::filesystem::temp_directory_path() /
        ("mint_ink_deckcraft_backup_" +
         std::to_string(g_get_monotonic_time()));
    std::error_code backup_ec;
    std::filesystem::create_directories(backup_dir, backup_ec);
    const auto backup_pptx = backup_dir / "before_deckcraft_save.pptx";
    if (backup_ec || !std::filesystem::copy_file(
            expected_path, backup_pptx,
            std::filesystem::copy_options::overwrite_existing, backup_ec) || backup_ec) {
        if (error_out) *error_out =
            "No se pudo crear una copia de seguridad de los trazos antes del guardado de DeckCraft.";
        std::filesystem::remove_all(backup_dir, backup_ec);
        return false;
    }

    // app.save persiste el documento que está activo en DeckCraft.
    if (!run_app_method("app.save")) {
        if (error_out) *error_out =
            "DeckCraft no pudo ejecutar el guardado nativo de la presentación.";
        std::filesystem::remove_all(backup_dir, backup_ec);
        return false;
    }

    // Esperar confirmación real del modelo; no basta con que el CLI termine.
    for (int attempt = 0; attempt < 50; ++attempt) {
        const auto state = run_app_method("document.inspect");
        if (state && same_active_document(*state)) {
            const auto dirty_it = state->find("dirty");
            if (dirty_it != state->end() && dirty_it->is_boolean() &&
                !dirty_it->get<bool>()) {
                std::error_code ec;
                if (std::filesystem::is_regular_file(expected_path, ec) && !ec) {
                    // Restaurar únicamente objetos gráficos MintInk_ de la copia
                    // previa. Se conserva el contenido actual de DeckCraft y se
                    // fusionan los overlays por posición de diapositiva.
                    static const char* restore_script = R"PY(
import os, posixpath, sys, tempfile, zipfile
import xml.etree.ElementTree as ET
backup, target = sys.argv[1], sys.argv[2]
P = "http://schemas.openxmlformats.org/presentationml/2006/main"
A = "http://schemas.openxmlformats.org/drawingml/2006/main"
R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
REL = "http://schemas.openxmlformats.org/package/2006/relationships"
IMG = "http://schemas.openxmlformats.org/officeDocument/2006/relationships/image"
CT = "http://schemas.openxmlformats.org/package/2006/content-types"
ET.register_namespace("p", P); ET.register_namespace("a", A)
ET.register_namespace("r", R); ET.register_namespace("", REL)
def slides(z):
    pres = ET.fromstring(z.read("ppt/presentation.xml"))
    relroot = ET.fromstring(z.read("ppt/_rels/presentation.xml.rels"))
    rels = {x.attrib.get("Id"):x.attrib.get("Target") for x in relroot}
    out={}
    for sid in pres.findall(f".//{{{P}}}sldId"):
        # p:sldId/@id is the presentation-level identity of an existing
        # slide. It survives slide reordering and avoids pairing overlays
        # with a different slide merely because its numeric position changed.
        slide_id=sid.attrib.get("id")
        rid=sid.attrib.get(f"{{{R}}}id")
        t=rels.get(rid)
        if not slide_id or not t: continue
        p=posixpath.normpath(t.lstrip("/") if t.startswith("/") else
            (t if t.startswith("ppt/") else posixpath.join("ppt",t)))
        if p in z.namelist(): out[slide_id]=p
    return out
with zipfile.ZipFile(backup) as bz, zipfile.ZipFile(target) as tz:
    bnames=set(bz.namelist()); tnames=set(tz.namelist())
    bs=slides(bz); ts=slides(tz)
    updates={}; media={}
    for index,(slide_id,bp) in enumerate(bs.items(),1):
        tp=ts.get(slide_id)
        if tp is None: continue
        broot=ET.fromstring(bz.read(bp))
        b_rel_name=posixpath.join(posixpath.dirname(bp),"_rels",posixpath.basename(bp)+".rels")
        if b_rel_name not in bnames: continue
        brr=ET.fromstring(bz.read(b_rel_name))
        b_rel={x.attrib.get("Id"):x for x in brr}
        t_rel_name=posixpath.join(posixpath.dirname(tp),"_rels",posixpath.basename(tp)+".rels")
        trr=ET.fromstring(tz.read(t_rel_name)) if t_rel_name in tnames else ET.Element(f"{{{REL}}}Relationships")
        used={x.attrib.get("Id") for x in trr}
        troot=ET.fromstring(tz.read(tp))
        tsp=troot.find(f".//{{{P}}}spTree")
        if tsp is None: continue
        changed=False
        # The post-save file may still contain overlays. Replace them with
        # the backup copies rather than appending duplicates on every save.
        for existing in list(tsp.findall(f"{{{P}}}pic")):
            nv=existing.find(f".//{{{P}}}cNvPr")
            if nv is not None and nv.attrib.get("name","").startswith("MintInk_"):
                tsp.remove(existing)
                changed=True
        for pic in broot.findall(f".//{{{P}}}pic"):
            nv=pic.find(f".//{{{P}}}cNvPr")
            if nv is None or not nv.attrib.get("name","").startswith("MintInk_"): continue
            blip=pic.find(f".//{{{A}}}blip")
            if blip is None: continue
            oldrid=blip.attrib.get(f"{{{R}}}embed")
            oldrel=b_rel.get(oldrid)
            if oldrel is None or oldrel.attrib.get("Type") != IMG: continue
            oldtarget=oldrel.attrib.get("Target","")
            source=posixpath.normpath(posixpath.join(posixpath.dirname(bp),oldtarget))
            if source not in bnames: continue
            ext=os.path.splitext(source)[1] or ".bin"
            media_name=f"mint_ink_preserved_slide_{index}_{len(media)+1}{ext}"
            new_media=f"ppt/media/{media_name}"
            media[new_media]=bz.read(source)
            rid=f"rIdMintInkPreserved{index}_{len(used)+1}"
            while rid in used: rid += "x"
            used.add(rid)
            ET.SubElement(trr,f"{{{REL}}}Relationship",
                Id=rid,Type=IMG,Target=f"../media/{media_name}")
            clone=ET.fromstring(ET.tostring(pic))
            clone_blip=clone.find(f".//{{{A}}}blip")
            clone_blip.set(f"{{{R}}}embed",rid)
            clone_nv=clone.find(f".//{{{P}}}cNvPr")
            ids=[]
            for node in tsp.iter(f"{{{P}}}cNvPr"):
                try: ids.append(int(node.attrib.get("id","0")))
                except ValueError: pass
            clone_nv.set("id",str(max(ids+[1])+1))
            extlst=tsp.find(f"{{{P}}}extLst")
            pos=list(tsp).index(extlst) if extlst is not None else len(tsp)
            tsp.insert(pos,clone); changed=True
        if changed:
            updates[tp]=ET.tostring(troot,encoding="utf-8",xml_declaration=True)
            updates[t_rel_name]=ET.tostring(trr,encoding="utf-8",xml_declaration=True)
    if media:
        ctroot=ET.fromstring(tz.read("[Content_Types].xml"))
        if not any(x.attrib.get("Extension","").lower()=="png" for x in ctroot):
            ET.SubElement(ctroot,f"{{{CT}}}Default",Extension="png",ContentType="image/png")
        updates["[Content_Types].xml"]=ET.tostring(ctroot,encoding="utf-8",xml_declaration=True)
    fd,tmp=tempfile.mkstemp(suffix=".pptx",dir=os.path.dirname(os.path.abspath(target)))
    os.close(fd)
    with zipfile.ZipFile(tmp,"w",zipfile.ZIP_DEFLATED) as out:
        for item in tz.infolist():
            if item.filename not in updates and item.filename not in media:
                out.writestr(item,tz.read(item.filename))
        for name,data in updates.items(): out.writestr(name,data)
        for name,data in media.items(): out.writestr(name,data)
os.replace(tmp,target)
)PY";
                    const auto restore_py = backup_dir / "restore_mint_ink.py";
                    {
                        std::ofstream script_file(restore_py, std::ios::binary);
                        script_file << restore_script;
                    }
                    gchar* restore_argv[] = {
                        const_cast<gchar*>("python3"),
                        const_cast<gchar*>(restore_py.c_str()),
                        const_cast<gchar*>(backup_pptx.c_str()),
                        const_cast<gchar*>(expected_path.c_str()),
                        nullptr
                    };
                    gchar* restore_out = nullptr;
                    gchar* restore_err = nullptr;
                    gint restore_status = 0;
                    GError* restore_error = nullptr;
                    const gboolean restore_spawned = g_spawn_sync(
                        nullptr, restore_argv, nullptr, G_SPAWN_SEARCH_PATH,
                        nullptr, nullptr, &restore_out, &restore_err,
                        &restore_status, &restore_error);
                    const gboolean restore_ok = restore_spawned &&
                        g_spawn_check_wait_status(restore_status, nullptr);
                    g_free(restore_out);
                    if (restore_err && *restore_err) {
                        if (error_out) *error_out =
                            std::string("DeckCraft guardó, pero no se pudieron restaurar los trazos antiguos: ") +
                            restore_err;
                    }
                    g_free(restore_err);
                    if (restore_error) g_error_free(restore_error);
                    std::filesystem::remove_all(backup_dir, backup_ec);
                    if (!restore_ok) {
                        if (error_out && error_out->empty()) *error_out =
                            "DeckCraft guardó el archivo, pero falló la restauración de las anotaciones antiguas.";
                        return false;
                    }
                    return true;
                }
            }
        }
        g_usleep(100000);
    }

    std::filesystem::remove_all(backup_dir, backup_ec);
    if (error_out) *error_out =
        "DeckCraft recibió la solicitud de guardado, pero no confirmó dirty=false "
        "para el mismo PPTX. No se modificó el archivo con los trazos.";
    return false;
}

bool DocumentDetector::get_deckcraft_selection(
    const std::string& expected_path, int* page_number, int* total_pages,
    std::vector<std::string>* slide_ids) {
    if (!page_number || !total_pages) return false;
    gchar* argv[] = {
        const_cast<gchar*>("deckcraft-cli"),
        const_cast<gchar*>("app"),
        const_cast<gchar*>("--method"),
        const_cast<gchar*>("document.inspect"),
        const_cast<gchar*>("{}"),
        nullptr
    };
    gchar* stdout_text = nullptr;
    gchar* stderr_text = nullptr;
    gint wait_status = 0;
    GError* error = nullptr;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
        &stdout_text, &stderr_text, &wait_status, &error);
    if (!spawned) {
        if (error) g_error_free(error);
        g_free(stdout_text);
        g_free(stderr_text);
        return false;
    }
    GError* status_error = nullptr;
    const gboolean exited_ok = g_spawn_check_wait_status(wait_status, &status_error);
    if (!exited_ok) {
        if (status_error) g_error_free(status_error);
        g_free(stdout_text);
        g_free(stderr_text);
        return false;
    }

    std::optional<nlohmann::json> state;
    try {
        if (stdout_text && *stdout_text) state = nlohmann::json::parse(stdout_text);
    } catch (const nlohmann::json::exception&) {
        state = std::nullopt;
    }
    g_free(stdout_text);
    g_free(stderr_text);
    if (!state || !state->is_object()) return false;

    const auto path_it = state->find("path");
    const auto selection_it = state->find("selection");
    const auto slides_it = state->find("slides");
    if (path_it == state->end() || !path_it->is_string() ||
        selection_it == state->end() || !selection_it->is_object() ||
        slides_it == state->end() || !slides_it->is_array() ||
        slides_it->empty()) return false;

    std::error_code ec_a, ec_b;
    const auto expected = std::filesystem::weakly_canonical(expected_path, ec_a);
    const auto actual = std::filesystem::weakly_canonical(path_it->get<std::string>(), ec_b);
    if (ec_a || ec_b || expected != actual) return false;

    const auto slide_it = selection_it->find("slide");
    if (slide_it == selection_it->end() || !slide_it->is_number_integer()) return false;
    const int zero_based = slide_it->get<int>();
    const int count = static_cast<int>(slides_it->size());
    if (zero_based < 0 || zero_based >= count) return false;

    std::vector<std::string> resolved_ids;
    resolved_ids.reserve(slides_it->size());
    for (const auto& slide : *slides_it) {
        if (!slide.is_object()) return false;
        const auto id_it = slide.find("id");
        if (id_it == slide.end() ||
            !(id_it->is_string() || id_it->is_number_integer())) return false;
        resolved_ids.push_back(id_it->is_string()
            ? id_it->get<std::string>() : id_it->dump());
    }
    if (std::set<std::string>(resolved_ids.begin(), resolved_ids.end()).size() !=
        resolved_ids.size()) return false;

    *page_number = zero_based + 1;
    *total_pages = count;
    if (slide_ids) *slide_ids = std::move(resolved_ids);
    return true;
}

std::optional<DetectedDocument> DocumentDetector::detect_visible_document(
    Display* dpy, Window own_canvas_win, Window own_toolbar_win) {
    if (!dpy) return std::nullopt;

    Window root = DefaultRootWindow(dpy);
    Atom client_list_atom = XInternAtom(dpy, "_NET_CLIENT_LIST_STACKING", False);
    std::vector<Window> candidates;
    std::vector<Window> top_level;

    auto add_candidate = [&](Window win) {
        if (win == None) return;
        if (std::find(candidates.begin(), candidates.end(), win) == candidates.end()) {
            candidates.push_back(win);
        }
    };

    // Priorizar la ventana activa: en escritorios con ventanas always-on-top,
    // el orden de apilamiento puede colocar otra ventana por encima de OnlyOffice.
    Atom active_atom = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
    Window active_win = None;
    if (active_atom != None) {
        Atom actual_type = None;
        int actual_format = 0;
        unsigned long nitems = 0;
        unsigned long bytes_after = 0;
        unsigned char* prop = nullptr;
        if (XGetWindowProperty(dpy, root, active_atom, 0, 1, False, XA_WINDOW,
                               &actual_type, &actual_format, &nitems, &bytes_after, &prop) == Success &&
            prop != nullptr) {
            if (nitems >= 1) active_win = *reinterpret_cast<Window*>(prop);
            XFree(prop);
        }
    }
    if (active_win != None) add_candidate(active_win);

    if (client_list_atom != None) {
        Atom actual_type = None;
        int actual_format = 0;
        unsigned long nitems = 0;
        unsigned long bytes_after = 0;
        unsigned char* prop = nullptr;
        if (XGetWindowProperty(dpy, root, client_list_atom, 0, 1024, False, XA_WINDOW,
                               &actual_type, &actual_format, &nitems, &bytes_after, &prop) == Success &&
            prop != nullptr) {
            auto* wins = reinterpret_cast<Window*>(prop);
            // Iterate top-to-bottom in stacking order.
            for (unsigned long i = nitems; i > 0; --i) {
                top_level.push_back(wins[i - 1]);
                add_candidate(wins[i - 1]);
            }
            XFree(prop);
        }
    }

    // Algunas aplicaciones (OnlyOffice entre ellas) ponen el título del
    // documento en una ventana hija en lugar de en el marco principal.
    std::function<void(Window, int)> collect_children = [&](Window parent, int depth) {
        if (depth > 4) return;
        Window tree_root = None;
        Window tree_parent = None;
        Window* children = nullptr;
        unsigned int count = 0;
        if (XQueryTree(dpy, parent, &tree_root, &tree_parent, &children, &count) == 0) return;
        for (unsigned int i = 0; i < count; ++i) {
            add_candidate(children[i]);
            collect_children(children[i], depth + 1);
        }
        if (children) XFree(children);
    };
    for (Window win : top_level) {
        collect_children(win, 0);
    }

    for (Window win : candidates) {
        if (win == None || win == own_canvas_win || win == own_toolbar_win) continue;

        int wx = 0, wy = 0, ww = 0, wh = 0;
        if (!get_window_rect(dpy, win, wx, wy, ww, wh)) continue;

        const std::string title = get_utf8_window_title(dpy, win);
        if (title.empty()) continue;

        const std::string wm_class = get_window_class(dpy, win);
        auto cand = extract_document_candidate_from_title(title);
        const uint32_t window_pid = get_window_pid(dpy, win);
        const uint32_t pid = resolve_host_pid_for_window(window_pid, wm_class);

        std::optional<std::string> resolved;
        DocumentFormat fmt = DocumentFormat::UNKNOWN;

        if (is_deckcraft_identity(title, wm_class)) {
            // DeckCraft no expone la ruta en el título X11. Consultamos su
            // canal oficial (deckcraft --control PORT) y vinculamos el archivo
            // activo, sin recurrir a archivos recientes ni descriptores FD.
            resolved = query_deckcraft_active_pptx();
            if (resolved) fmt = DocumentFormat::PPTX;
        } else if (cand) {
            resolved = resolve_document_path(pid, *cand);
            fmt = cand->format;
        }

        // OnlyOffice a veces no incluye la extensión en el título; para evitar
        // falsos positivos sólo hacemos fallback si la ventana es de una app de
        // documentos conocida.
        std::string title_stem;
        if (!resolved && looks_like_supported_doc_app(title, wm_class) &&
            !is_deckcraft_identity(title, wm_class)) {
            title_stem = document_stem_from_title(title);

            if (fmt == DocumentFormat::UNKNOWN) {
                fmt = (to_lower_ascii(wm_class).find("impress") != std::string::npos ||
                       to_lower_ascii(title).find("presentación") != std::string::npos ||
                       to_lower_ascii(title).find("presentation") != std::string::npos)
                          ? DocumentFormat::PPTX
                          : DocumentFormat::UNKNOWN;
            }

            if (fmt == DocumentFormat::UNKNOWN) {
                if (auto p = find_any_open_document_in_proc(pid, DocumentFormat::PPTX)) {
                    resolved = p;
                    fmt = DocumentFormat::PPTX;
                } else if (auto p = find_any_open_document_in_proc(pid, DocumentFormat::PDF)) {
                    resolved = p;
                    fmt = DocumentFormat::PDF;
                }
            } else if (is_deckcraft_identity(title, wm_class)) {
                // Si el canal oficial no confirma la ruta activa, no intentamos
                // adivinarla mediante /proc, títulos o archivos recientes.
            } else {
                resolved = find_any_open_document_in_proc(pid, fmt);
            }

            if (!resolved && !title_stem.empty()) {
                if (fmt != DocumentFormat::UNKNOWN) {
                    resolved = find_recent_document_by_stem(title_stem, fmt);
                    if (!resolved) resolved = resolve_from_common_dirs_by_stem(title_stem, fmt);
                } else {
                    if (auto p = find_recent_document_by_stem(title_stem, DocumentFormat::PPTX)) {
                        resolved = p; fmt = DocumentFormat::PPTX;
                    } else if (auto p = resolve_from_common_dirs_by_stem(
                                   title_stem, DocumentFormat::PPTX)) {
                        resolved = p; fmt = DocumentFormat::PPTX;
                    } else if (auto p = find_recent_document_by_stem(title_stem, DocumentFormat::PDF)) {
                        resolved = p; fmt = DocumentFormat::PDF;
                    } else if (auto p = resolve_from_common_dirs_by_stem(
                                   title_stem, DocumentFormat::PDF)) {
                        resolved = p; fmt = DocumentFormat::PDF;
                    }
                }
            }

            // No usamos "el documento reciente" sin coincidencia de nombre:
            // daría lugar a anotar el archivo equivocado.
        }

        if (fmt == DocumentFormat::UNKNOWN) continue;

        // Un .pptx/.pdf abierto en un editor conocido puede no tener ruta
        // resoluble en el host (p. ej. una presentación nueva de OnlyOffice
        // Flatpak o un archivo aún sin guardar). Se devuelve igualmente el
        // formato detectado para funciones que solo dependen de él, como el
        // botón de modo presentación; file_path queda vacío y valid() es false.
        if (!resolved) {
            if (!looks_like_known_document_editor(title, wm_class)) continue;
            DetectedDocument doc;
            doc.file_path.clear();
            doc.display_name = cand ? cand->filename
                                    : (title_stem.empty() ? title : title_stem);
            doc.format = fmt;
            doc.win_x = wx;
            doc.win_y = wy;
            doc.win_w = ww;
            doc.win_h = wh;
            doc.window_title = title;
            return doc;
        }

        DetectedDocument doc;
        doc.file_path = *resolved;
        doc.display_name = std::filesystem::path(*resolved).filename().string();
        doc.format = fmt;
        doc.win_x = wx;
        doc.win_y = wy;
        doc.win_w = ww;
        doc.win_h = wh;
        doc.window_title = title;
        return doc;
    }

    return std::nullopt;
}

}  // namespace mint_ink
