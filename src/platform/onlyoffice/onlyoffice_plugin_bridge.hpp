#pragma once

#ifndef _WIN32
#include <gio/gio.h>
#include <functional>\n#include <string>\n#include <vector>

namespace mint_ink {

/**
 * Receives active-slide notifications from the ONLYOFFICE plugin over loopback.
 * The listener is intentionally bound to 127.0.0.1 only.
 */
class OnlyOfficePluginBridge {
public:
    using SlideChangedHandler = std::function<void(int, const std::vector<std::string>&)>;

    OnlyOfficePluginBridge() = default;
    ~OnlyOfficePluginBridge();

    OnlyOfficePluginBridge(const OnlyOfficePluginBridge&) = delete;
    OnlyOfficePluginBridge& operator=(const OnlyOfficePluginBridge&) = delete;

    bool start(SlideChangedHandler handler);
    void stop();

private:
    static gboolean on_incoming(
        GSocketService* service,
        GSocketConnection* connection,
        GObject* source_object,
        gpointer user_data);

    GSocketService* service_{nullptr};
    SlideChangedHandler handler_;
};

}  // namespace mint_ink
#endif
