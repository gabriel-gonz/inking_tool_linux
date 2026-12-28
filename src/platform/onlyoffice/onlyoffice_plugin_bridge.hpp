#pragma once

#ifndef _WIN32
#include "core/slide_rect.hpp"

#include <gio/gio.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace mint_ink {

/**
 * Receives active-slide notifications from the ONLYOFFICE plugin over loopback.
 * The listener is intentionally bound to 127.0.0.1 only.
 */
class OnlyOfficePluginBridge {
public:
    using SlideChangedHandler = std::function<void(
        int, const std::vector<std::string>&, bool from_slideshow,
        bool is_heartbeat)>;

    // Rectángulo de la diapositiva en la pantalla; vacío si no es visible.
    using SlideRectHandler = std::function<void(
        const std::string& document_title, const std::optional<SlideRect>&)>;

    enum class JobState { NONE, PENDING, CLAIMED, SUCCEEDED, FAILED };

    OnlyOfficePluginBridge() = default;
    ~OnlyOfficePluginBridge();

    OnlyOfficePluginBridge(const OnlyOfficePluginBridge&) = delete;
    OnlyOfficePluginBridge& operator=(const OnlyOfficePluginBridge&) = delete;

    bool start(SlideChangedHandler handler, SlideRectHandler rect_handler);
    void stop();

    // Encargo para el complemento que tenga abierto `document_title`. Solo hay
    // uno a la vez y se entrega una sola vez.
    void submit_job(const std::string& id, const std::string& document_title,
                    std::string payload);
    void cancel_job();
    [[nodiscard]] JobState job_state() const noexcept { return job_state_; }
    [[nodiscard]] const std::string& job_message() const noexcept { return job_message_; }

private:
    static gboolean on_incoming(
        GSocketService* service,
        GSocketConnection* connection,
        GObject* source_object,
        gpointer user_data);

    GSocketService* service_{nullptr};
    void handle_job_request(GSocketConnection* connection, const std::string& target,
                            const std::string& origin);

    SlideChangedHandler handler_;
    SlideRectHandler rect_handler_;
    JobState job_state_{JobState::NONE};
    std::string job_id_;
    std::string job_title_;
    std::string job_payload_;
    std::string job_message_;
};

}  // namespace mint_ink
#endif
