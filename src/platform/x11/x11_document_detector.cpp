#include "platform/document_detector.hpp"
#include "core/document_title_parser.hpp"

#include <X11/Xatom.h>
#include <X11/Xutil.h>

#include <algorithm>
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

bool looks_like_supported_doc_app(const std::string& title, const std::string& wm_class) {
    const std::string t = to_lower_ascii(title);
    const std::string c = to_lower_ascii(wm_class);
    return t.find("onlyoffice") != std::string::npos ||
           t.find("desktopeditors") != std::string::npos ||
           c.find("onlyoffice") != std::string::npos ||
           c.find("desktopeditors") != std::string::npos ||
           c.find("libreoffice-impress") != std::string::npos ||
           c.find("soffice") != std::string::npos ||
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

bool window_has_fullscreen_state(Display* dpy, Window win) {
    Atom state_atom = XInternAtom(dpy, "_NET_WM_STATE", False);
    Atom fs_atom = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
    if (state_atom == None || fs_atom == None) return false;

    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned long bytes_after = 0;
    unsigned char* prop = nullptr;
    if (XGetWindowProperty(dpy, win, state_atom, 0, 64, False, XA_ATOM,
                           &actual_type, &actual_format, &nitems, &bytes_after, &prop) != Success ||
        prop == nullptr) {
        return false;
    }
    bool found = false;
    auto* atoms = reinterpret_cast<Atom*>(prop);
    for (unsigned long i = 0; i < nitems; ++i) {
        if (atoms[i] == fs_atom) {
            found = true;
            break;
        }
    }
    XFree(prop);
    return found;
}

bool rect_covers_monitor(Display* dpy, int x, int y, int w, int h) {
    const Window root = DefaultRootWindow(dpy);
    XWindowAttributes root_attrs{};
    if (!XGetWindowAttributes(dpy, root, &root_attrs)) return false;
    const int root_w = root_attrs.width;
    const int root_h = root_attrs.height;
    const int tol = 40;
    // Cubre la pantalla completa (caso común) o un monitor completo aproximado.
    if (std::abs(x) <= tol && std::abs(y) <= tol &&
        std::abs(w - root_w) <= tol && std::abs(h - root_h) <= tol) {
        return true;
    }
    // Heurística para monitores individuales: ventana grande pegada a bordes.
    return (w >= 800 && h >= 600 &&
            x >= -tol && y >= -tol &&
            (w >= root_w - tol || h >= root_h - tol));
}

Window top_level_for_window(Display* dpy, Window root, Window win) {
    Window current = win;
    Window root_ret = None;
    Window parent = None;
    Window* children = nullptr;
    unsigned int count = 0;
    for (int depth = 0; depth < 16; ++depth) {
        if (XQueryTree(dpy, current, &root_ret, &parent, &children, &count) == 0) break;
        if (children) XFree(children);
        children = nullptr;
        if (parent == None || parent == root_ret || parent == root) {
            return current;
        }
        current = parent;
    }
    return current;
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
                                                 const TitleDocumentCandidate& cand) {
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
    if (auto path = find_any_open_document_in_proc(pid, cand.format)) {
        return path;
    }

    return std::nullopt;
}

}  // namespace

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

        const Window top_level = top_level_for_window(dpy, root, win);
        const std::string wm_class = get_window_class(dpy, win);
        auto cand = extract_document_candidate_from_title(title);
        const uint32_t window_pid = get_window_pid(dpy, win);
        const uint32_t pid = resolve_host_pid_for_window(window_pid, wm_class);

        std::optional<std::string> resolved;
        DocumentFormat fmt = DocumentFormat::UNKNOWN;

        if (cand) {
            resolved = resolve_document_path(pid, *cand);
            fmt = cand->format;
        } else if (is_deckcraft_identity(title, wm_class)) {
            // DeckCraft es un editor de presentaciones: su ventana no
            // incluye el nombre del archivo, por lo que se trata como PPTX.
            fmt = DocumentFormat::PPTX;
        }

        // OnlyOffice a veces no incluye la extensión en el título; para evitar
        // falsos positivos sólo hacemos fallback si la ventana es de una app de
        // documentos conocida.
        std::string title_stem;
        if (!resolved && looks_like_supported_doc_app(title, wm_class)) {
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

        const Window state_win = top_level != None ? top_level : win;
        const bool fs_state = window_has_fullscreen_state(dpy, state_win) ||
                              window_has_fullscreen_state(dpy, win);
        // Usar la geometría del toplevel para fullscreen (la ventana hija puede ser sólo el área de slide).
        int fx = wx, fy = wy, fw = ww, fh = wh;
        int tx = 0, ty = 0, tw = 0, th = 0;
        if (state_win != win && get_window_rect(dpy, state_win, tx, ty, tw, th)) {
            fx = tx; fy = ty; fw = tw; fh = th;
        }
        const bool fs_geom = rect_covers_monitor(dpy, fx, fy, fw, fh);
        const bool is_fullscreen = fs_state || fs_geom;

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
            doc.is_fullscreen = is_fullscreen;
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
        doc.is_fullscreen = is_fullscreen;
        doc.window_title = title;
        return doc;
    }

    return std::nullopt;
}

}  // namespace mint_ink
