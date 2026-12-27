#include "export/ink_layer_files.hpp"

#include "graphics/cairo_renderer.hpp"

#include <glib.h>

#include <algorithm>
#include <cmath>
#include <system_error>

namespace mint_ink {

InkLayerFiles::~InkLayerFiles() {
    if (directory_.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(directory_, ec);
}

bool InkLayerFiles::render(const std::vector<InkLayerPlan>& plans, std::string* error_out) {
    if (plans.empty()) return true;

    GError* error = nullptr;
    gchar* directory = g_dir_make_tmp("mint-ink-layers-XXXXXX", &error);
    if (!directory) {
        if (error_out) *error_out = error ? error->message : "No se pudo crear el directorio temporal.";
        g_clear_error(&error);
        return false;
    }
    directory_ = directory;
    g_free(directory);

    const std::string stamp = std::to_string(g_get_real_time() / 1000);
    int index = 0;
    for (const auto& plan : plans) {
        const SlideRect& slide = plan.slide_rect;
        // El área abarca también lo dibujado fuera de la diapositiva: al
        // limpiar la pizarra no debe perderse ninguna parte de un trazo.
        double x0 = slide.x, y0 = slide.y;
        double x1 = slide.x + slide.width, y1 = slide.y + slide.height;
        for (const auto& stroke : plan.strokes) {
            const double pad = std::max(8.0, stroke.base_width_px * 0.75 + 6.0);
            x0 = std::min(x0, stroke.bounding_box.min_x - pad);
            y0 = std::min(y0, stroke.bounding_box.min_y - pad);
            x1 = std::max(x1, stroke.bounding_box.max_x + pad);
            y1 = std::max(y1, stroke.bounding_box.max_y + pad);
        }
        const int ref_x = static_cast<int>(std::floor(x0));
        const int ref_y = static_cast<int>(std::floor(y0));
        const int ref_w = static_cast<int>(std::ceil(x1)) - ref_x;
        const int ref_h = static_cast<int>(std::ceil(y1)) - ref_y;

        ++index;
        InkLayer layer;
        layer.slide_id = plan.slide_id;
        // «History»: el exportador a disco nunca sustituye estas capas.
        layer.name = "MintInk_History_" + std::to_string(plan.page_number) + "_" +
                     stamp + "_" + std::to_string(index);
        layer.png = directory_ / (layer.name + ".png");

        CairoRenderer::RenderedStrokesPng image{};
        if (!CairoRenderer::render_transparent_strokes_png(
                plan.strokes, ref_x, ref_y, ref_w, ref_h, layer.png, &image, error_out)) {
            return false;
        }
        layer.x = (ref_x + image.image_x - slide.x) / slide.width;
        layer.y = (ref_y + image.image_y - slide.y) / slide.height;
        layer.width = image.image_w / slide.width;
        layer.height = image.image_h / slide.height;
        layers_.push_back(std::move(layer));
    }
    return true;
}

bool pptx_contains_layers(
    const std::filesystem::path& pptx, const std::vector<InkLayer>& layers) {
    static constexpr const char* kScript =
        "import sys, zipfile\n"
        "with zipfile.ZipFile(sys.argv[1]) as z:\n"
        " text = b''.join(z.read(n) for n in z.namelist()\n"
        "                 if n.startswith('ppt/slides/slide') and n.endswith('.xml'))\n"
        "missing = [n for n in sys.argv[2:] if ('name=\"%s\"' % n).encode() not in text]\n"
        "sys.exit(1 if missing else 0)\n";

    std::vector<std::string> args{"python3", "-I", "-c", kScript, pptx.string()};
    for (const auto& layer : layers) args.push_back(layer.name);
    std::vector<gchar*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);

    gint wait_status = 0;
    const gboolean spawned = g_spawn_sync(
        nullptr, argv.data(), nullptr,
        static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                                 G_SPAWN_STDERR_TO_DEV_NULL),
        nullptr, nullptr, nullptr, nullptr, &wait_status, nullptr);
    return spawned && g_spawn_check_wait_status(wait_status, nullptr);
}

}  // namespace mint_ink
