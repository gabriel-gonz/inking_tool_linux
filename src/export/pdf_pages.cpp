#include "export/pdf_pages.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>

namespace mint_ink {
namespace {

std::string quote(const std::string& s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
}

GrayThumbnail read_pgm(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string magic;
    GrayThumbnail image;
    int max_value = 0;
    in >> magic >> image.width >> image.height >> max_value;
    if (magic != "P5" || max_value != 255 || image.width <= 0 || image.height <= 0 ||
        image.width > 4096 || image.height > 16384) {
        return {};
    }
    in.get();
    image.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
    in.read(reinterpret_cast<char*>(image.pixels.data()),
            static_cast<std::streamsize>(image.pixels.size()));
    return in ? image : GrayThumbnail{};
}

}  // namespace

std::vector<GrayThumbnail> render_pdf_pages_gray(const std::string& pdf_path) {
    std::string dir = (std::filesystem::temp_directory_path() / "mintink_pages_XXXXXX").string();
    if (!mkdtemp(dir.data())) return {};
    const std::string command = "pdftoppm -gray -cropbox -scale-to-x 384 -scale-to-y -1 " +
                                quote(pdf_path) + " " + quote(dir + "/page");
    std::vector<GrayThumbnail> pages;
    std::error_code ec;
    if (std::system(command.c_str()) == 0) {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            files.push_back(entry.path());
        }
        // pdftoppm rellena con ceros: el orden alfabético es el de las páginas.
        std::sort(files.begin(), files.end());
        for (const auto& file : files) pages.push_back(read_pgm(file));
    }
    std::filesystem::remove_all(dir, ec);
    return pages;
}

std::vector<std::pair<double, double>> read_pdf_page_sizes(const std::string& pdf_path) {
    const std::string command = "LC_ALL=C pdfinfo -f 1 -l 100000 " + quote(pdf_path);
    FILE* pipe = popen(command.c_str(), "r");
    if (!pipe) return {};
    std::vector<std::pair<double, double>> sizes;
    char line[512];
    while (std::fgets(line, sizeof line, pipe)) {
        int page = 0;
        int rotation = 0;
        double w = 0;
        double h = 0;
        if (std::sscanf(line, "Page %d size: %lf x %lf", &page, &w, &h) == 3) {
            sizes.emplace_back(w, h);
        } else if (std::sscanf(line, "Page %d rot: %d", &page, &rotation) == 2 &&
                   rotation % 180 != 0 && !sizes.empty()) {
            std::swap(sizes.back().first, sizes.back().second);
        }
    }
    return pclose(pipe) == 0 ? sizes : std::vector<std::pair<double, double>>{};
}

}  // namespace mint_ink
