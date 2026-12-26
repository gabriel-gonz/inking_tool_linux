#include "ui/save_prompt.hpp"

#ifdef _WIN32
#include "platform/win32/win32_types.hpp"
#include <gdk/gdkwin32.h>
#endif

#include <algorithm>

namespace mint_ink {

namespace {

// Colores explícitos: sin foco, el tema atenúa el texto de la ventana.
void apply_prompt_css(GtkWidget* dialog) {
    static bool installed = false;
    if (installed) return;
    static const char* css =
        "#mint-save-prompt { background-color: #182230; border: 1px solid #5b9bea; }"
        "#mint-save-prompt label { color: #ffffff; }"
        "#mint-save-prompt button { background-image: none; background-color: #2b3a4f;"
        "  border: 1px solid #46597a; box-shadow: none; }"
        "#mint-save-prompt button:hover { background-color: #3a4d68; }"
        "#mint-save-prompt button.suggested-action { background-color: #2563eb;"
        "  border-color: #5b9bea; }";
    GtkCssProvider* provider = gtk_css_provider_new();
    if (gtk_css_provider_load_from_data(provider, css, -1, nullptr)) {
        gtk_style_context_add_provider_for_screen(
            gtk_widget_get_screen(dialog), GTK_STYLE_PROVIDER(provider),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        installed = true;
    }
    g_object_unref(provider);
}

}  // namespace

SavePromptChoice show_save_prompt(SavePromptReason reason,
                                  const std::string& document_name,
                                  const GdkRectangle& monitor) {
    const char* title = "Hay trazos sin guardar";
    const char* question = "¿Guardar antes de iniciar la presentación?";
    const char* skip_label = "Continuar sin guardar";
    switch (reason) {
        case SavePromptReason::BEFORE_PRESENTATION:
            break;
        case SavePromptReason::PRESENTATION_STARTED:
            question = "Se inició la presentación. ¿Guardar los trazos?";
            break;
        case SavePromptReason::BEFORE_EXIT:
            question = "¿Guardar antes de salir de la presentación?";
            skip_label = "Salir sin guardar";
            break;
        case SavePromptReason::AFTER_PRESENTATION:
            question = "Saliste de la presentación. ¿Guardar los trazos?";
            skip_label = "Ahora no";
            break;
        case SavePromptReason::DOCUMENT_CLOSED:
            title = "La presentación se cerró con trazos sin guardar";
            question = "¿Guardarlos en el archivo? Si los descartas se perderán.";
            skip_label = "Descartar";
            break;
        case SavePromptReason::QUIT:
            question = "¿Guardar antes de cerrar Mint Ink?";
            skip_label = "Salir sin guardar";
            break;
        case SavePromptReason::QUIT_DOCUMENT_OPEN:
            question = "¿Guardar antes de cerrar Mint Ink? La presentación sigue abierta: "
                       "guarda primero sus cambios en el editor para que no pisen los trazos.";
            skip_label = "Salir sin guardar";
            break;
    }
    const bool cancellable = reason == SavePromptReason::BEFORE_PRESENTATION ||
                             reason == SavePromptReason::BEFORE_EXIT ||
                             reason == SavePromptReason::QUIT ||
                             reason == SavePromptReason::QUIT_DOCUMENT_OPEN;

    GtkWidget* dialog = gtk_dialog_new();
    GtkWindow* window = GTK_WINDOW(dialog);
    gtk_widget_set_name(dialog, "mint-save-prompt");
    apply_prompt_css(dialog);
    gtk_window_set_title(window, "Mint Ink - Guardar trazos");
    gtk_window_set_decorated(window, FALSE);
    gtk_window_set_resizable(window, FALSE);
    gtk_window_set_modal(window, TRUE);
    gtk_window_set_keep_above(window, TRUE);
    gtk_window_set_skip_taskbar_hint(window, TRUE);
    gtk_window_set_accept_focus(window, FALSE);
    gtk_window_set_focus_on_map(window, FALSE);

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 18);

    GtkWidget* title_label = gtk_label_new(nullptr);
    gchar* markup = g_markup_printf_escaped("<b>%s</b>", title);
    gtk_label_set_markup(GTK_LABEL(title_label), markup);
    g_free(markup);
    gtk_box_pack_start(GTK_BOX(box), title_label, FALSE, FALSE, 0);
    for (const char* text : {document_name.c_str(), question}) {
        GtkWidget* label = gtk_label_new(text);
        gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 48);
        gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    }
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), box);

    GtkDialog* dlg = GTK_DIALOG(dialog);
    if (cancellable) {
        gtk_dialog_add_button(dlg, "Cancelar", GTK_RESPONSE_CANCEL);
    }
    gtk_dialog_add_button(dlg, skip_label, GTK_RESPONSE_NO);
    GtkWidget* save = gtk_dialog_add_button(dlg, "Guardar", GTK_RESPONSE_YES);
    gtk_style_context_add_class(gtk_widget_get_style_context(save), "suggested-action");

    // Como la barra, queda fuera del gestor de ventanas: así se ve por encima
    // del lienzo y de una proyección a pantalla completa.
    gtk_widget_realize(dialog);
    GdkWindow* gdk_window = gtk_widget_get_window(dialog);
    if (gdk_window) gdk_window_set_override_redirect(gdk_window, TRUE);
#ifdef _WIN32
    if (gdk_window) {
        if (HWND hwnd = static_cast<HWND>(gdk_win32_window_get_handle(gdk_window))) {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
                              GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
        }
    }
#endif
    gtk_widget_show_all(dialog);
    int width = 0;
    int height = 0;
    gtk_window_get_size(window, &width, &height);
    const int scale = std::max(1, gtk_widget_get_scale_factor(dialog));
    gtk_window_move(window,
                    monitor.x / scale + std::max(0, (monitor.width / scale - width) / 2),
                    monitor.y / scale + std::max(0, (monitor.height / scale - height) / 2));
    if (gdk_window) gdk_window_raise(gdk_window);

    const int response = gtk_dialog_run(dlg);
    gtk_widget_destroy(dialog);
    while (gtk_events_pending()) gtk_main_iteration();

    if (response == GTK_RESPONSE_YES) return SavePromptChoice::SAVE;
    if (response == GTK_RESPONSE_NO) return SavePromptChoice::SKIP;
    return SavePromptChoice::CANCEL;
}

}  // namespace mint_ink
