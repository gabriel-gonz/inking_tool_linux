#include "core/document_title_parser.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace mint_ink {

namespace {

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string trim_whitespace(std::string s) {
    const auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && is_space(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && is_space(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::optional<TitleDocumentCandidate> check_powerpoint_copy_title(const std::string& title) {
    // PowerPoint can append " - copia" to the visible title while the actual
    // filename retains the original extension inside the name and adds it
    // again at the end, e.g.:
    // "deck.pptm [Autoguardado] - copia - PowerPoint"
    // -> "deck.pptm [Autoguardado] - copia.pptm".
    const std::string lower = to_lower_ascii(title);
    const std::string app_suffix = " - powerpoint";
    const std::string copy_suffix = " - copia";
    if (lower.size() <= app_suffix.size() ||
        lower.compare(lower.size() - app_suffix.size(), app_suffix.size(), app_suffix) != 0) {
        return std::nullopt;
    }

    const std::string title_without_app =
        trim_whitespace(title.substr(0, title.size() - app_suffix.size()));
    const std::string lower_without_app = to_lower_ascii(title_without_app);
    if (lower_without_app.size() <= copy_suffix.size() ||
        lower_without_app.compare(lower_without_app.size() - copy_suffix.size(),
                                  copy_suffix.size(), copy_suffix) != 0) {
        return std::nullopt;
    }

    for (const char* ext : {".pptx", ".pptm", ".pdf"}) {
        if (lower_without_app.find(ext) == std::string::npos) continue;
        DocumentFormat fmt = DocumentFormat::UNKNOWN;
        if (std::string(ext) == ".pdf") fmt = DocumentFormat::PDF;
        else if (std::string(ext) == ".pptm") fmt = DocumentFormat::PPTM;
        else fmt = DocumentFormat::PPTX;
        return TitleDocumentCandidate{title_without_app + ext, fmt};
    }
    return std::nullopt;
}

std::optional<TitleDocumentCandidate> check_segment(const std::string& raw_seg) {
    std::string seg = trim_whitespace(raw_seg);
    if (seg.empty()) return std::nullopt;

    // Strip leading modified marker like "*documento.pptx"
    if (seg.front() == '*') {
        seg = trim_whitespace(seg.substr(1));
    }

    const std::string lower = to_lower_ascii(seg);
    for (const char* ext : {".pptx", ".pptm", ".pdf"}) {
        const std::size_t ext_len = std::string(ext).size();
        const std::size_t pos = lower.rfind(ext);
        if (pos == std::string::npos) continue;

        // Ensure extension is at end of segment or followed by whitespace / separator / parens.
        const std::size_t after = pos + ext_len;
        if (after < lower.size()) {
            const char next = lower[after];
            if (next != ' ' && next != '\t' && next != ')' && next != ']' && next != ',') {
                continue;
            }
        }

        std::string filename = trim_whitespace(seg.substr(0, after));
        // If there is a path prefix inside the title, keep only the filename if needed,
        // or return as-is if it's already a full path.
        if (filename.empty()) continue;

        DocumentFormat fmt = DocumentFormat::UNKNOWN;
        if (std::string(ext) == ".pdf") fmt = DocumentFormat::PDF;
        else if (std::string(ext) == ".pptm") fmt = DocumentFormat::PPTM;
        else fmt = DocumentFormat::PPTX;
        return TitleDocumentCandidate{filename, fmt};
    }
    return std::nullopt;
}

}  // namespace

std::optional<TitleDocumentCandidate> extract_document_candidate_from_title(
    const std::string& window_title) {
    if (window_title.empty()) return std::nullopt;

    // Preserve PowerPoint's copied-file suffix before generic title splitting.
    if (auto copied = check_powerpoint_copy_title(window_title)) {
        return copied;
    }

    // Split by common title separators: " - ", " — ", " – ", " | "
    const std::vector<std::string> seps = {" - ", " \xE2\x80\x94 ", " \xE2\x80\x93 ", " | "};
    std::vector<std::string> parts{window_title};
    for (const auto& sep : seps) {
        std::vector<std::string> next_parts;
        for (const auto& p : parts) {
            std::size_t start = 0;
            while (true) {
                const std::size_t idx = p.find(sep, start);
                if (idx == std::string::npos) {
                    next_parts.push_back(p.substr(start));
                    break;
                }
                next_parts.push_back(p.substr(start, idx - start));
                start = idx + sep.size();
            }
        }
        parts = std::move(next_parts);
    }

    for (const auto& part : parts) {
        if (auto cand = check_segment(part)) {
            return cand;
        }
    }
    return check_segment(window_title);
}

std::string document_stem_from_title(const std::string& window_title) {
    if (auto cand = extract_document_candidate_from_title(window_title)) {
        return std::filesystem::path(cand->filename).stem().string();
    }
    if (window_title.empty()) return {};

    const std::vector<std::string> seps = {" - ", " \xE2\x80\x94 ", " \xE2\x80\x93 ", " | "};
    std::vector<std::string> parts{window_title};
    for (const auto& sep : seps) {
        std::vector<std::string> next_parts;
        for (const auto& p : parts) {
            std::size_t start = 0;
            while (true) {
                const std::size_t idx = p.find(sep, start);
                if (idx == std::string::npos) {
                    next_parts.push_back(p.substr(start));
                    break;
                }
                next_parts.push_back(p.substr(start, idx - start));
                start = idx + sep.size();
            }
        }
        parts = std::move(next_parts);
    }
    for (auto part : parts) {
        part = trim_whitespace(part);
        if (part.empty()) continue;
        if (part.front() == '*') part = trim_whitespace(part.substr(1));
        const std::string lower = to_lower_ascii(part);
        if (lower == "onlyoffice" || lower == "onlyoffice desktop editors" ||
            lower == "desktop editors" || lower == "presentación" || lower == "presentation" ||
            lower == "libreoffice impress" || lower == "powerpoint") {
            continue;
        }
        return part;
    }
    return {};
}

std::string decode_file_uri(const std::string& uri) {
    std::string s = uri;
    const std::string prefix = "file://";
    if (s.rfind(prefix, 0) == 0) {
        s = s.substr(prefix.size());
    }
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() &&
            std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            const int hi = std::stoi(s.substr(i + 1, 2), nullptr, 16);
            out.push_back(static_cast<char>(hi));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::optional<std::string> find_in_recently_used_xbel(
    const std::filesystem::path& xbel_path,
    const std::string& target_filename) {
    std::error_code ec;
    if (!std::filesystem::exists(xbel_path, ec)) return std::nullopt;

    std::ifstream in(xbel_path);
    if (!in.is_open()) return std::nullopt;

    const std::string target_lower = to_lower_ascii(
        std::filesystem::path(target_filename).filename().string());

    std::string line;
    std::optional<std::string> last_match;
    while (std::getline(in, line)) {
        const std::size_t pos = line.find("href=\"file://");
        if (pos == std::string::npos) continue;
        const std::size_t start = pos + 6;  // after href="
        const std::size_t end = line.find('"', start);
        if (end == std::string::npos) continue;

        const std::string decoded = decode_file_uri(line.substr(start, end - start));
        const std::string base = to_lower_ascii(std::filesystem::path(decoded).filename().string());
        if (base == target_lower && std::filesystem::exists(decoded, ec)) {
            last_match = decoded;
        }
    }
    return last_match;
}

}  // namespace mint_ink
