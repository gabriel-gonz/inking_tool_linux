#include "ui/clipboard.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtk/gtk.h>

namespace mint_ink {

bool copy_png_to_clipboard(const std::vector<unsigned char>& png, std::string* error_out) {
    if (png.empty()) {
        if (error_out) *error_out = "PNG vacío";
        return false;
    }

    GError* error = nullptr;
    GInputStream* stream =
        g_memory_input_stream_new_from_data(png.data(), static_cast<gssize>(png.size()), nullptr);
    GdkPixbuf* pixbuf = gdk_pixbuf_new_from_stream(stream, nullptr, &error);
    g_object_unref(stream);

    if (!pixbuf) {
        if (error_out) *error_out = error ? error->message : "No se pudo decodificar el PNG";
        g_clear_error(&error);
        return false;
    }

    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    if (!clipboard) {
        g_object_unref(pixbuf);
        if (error_out) *error_out = "Portapapeles no disponible";
        return false;
    }

    gtk_clipboard_set_image(clipboard, pixbuf);
    g_object_unref(pixbuf);
    return true;
}

}  // namespace mint_ink
