#include "platform/onlyoffice/onlyoffice_plugin_bridge.hpp"

#include "core/plugin_origin.hpp"

#ifndef _WIN32

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include <set>

namespace mint_ink {
namespace {
constexpr guint16 kPort = 17643;
constexpr const char* kToken = "mint-ink-onlyoffice-slide-sync-v1";
constexpr gssize kMaxRequestBytes = 65536;

std::string header_value(const std::string& request, const std::string& name) {
    const auto first_end = request.find("\r\n");
    if (first_end == std::string::npos) return {};
    std::size_t pos = first_end + 2;
    while (pos < request.size()) {
        const auto end = request.find("\r\n", pos);
        if (end == std::string::npos || end == pos) break;
        const auto colon = request.find(':', pos);
        if (colon == std::string::npos || colon >= end) break;
        std::string key = request.substr(pos, colon - pos);
        std::transform(key.begin(), key.end(), key.begin(),
                       [](unsigned char c) { return static_cast<char>(g_ascii_tolower(c)); });
        if (key == name) {
            std::size_t value_start = colon + 1;
            while (value_start < end && (request[value_start] == ' ' || request[value_start] == '\t')) ++value_start;
            return request.substr(value_start, end - value_start);
        }
        pos = end + 2;
    }
    return {};
}

bool trusted_browser_request(const std::string& request) {
    // Lista cerrada de orígenes: un CORS con comodín permitiría que cualquier
    // sitio web manejara este servicio local. Validar Host además rechaza
    // nombres usados para DNS rebinding.
    return header_value(request, "host") == "127.0.0.1:17643" &&
           is_trusted_plugin_origin(header_value(request, "origin"));
}

void respond(GSocketConnection* connection, const char* status,
             const std::string& body = "", const std::string& allowed_origin = {}) {
    std::string response = std::string("HTTP/1.1 ") + status + "\r\n";
    if (!allowed_origin.empty()) {
        response += "Access-Control-Allow-Origin: " + allowed_origin + "\r\n";
        response += "Vary: Origin\r\n";
        response += "Access-Control-Allow-Methods: GET, OPTIONS\r\n";
        response += "Access-Control-Allow-Headers: Content-Type\r\n";
        response += "Access-Control-Allow-Private-Network: true\r\n";
    }
    response += "Cache-Control: no-store\r\n";
    response += "Content-Type: text/plain; charset=utf-8\r\n";
    response += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    response += "Connection: close\r\n\r\n";
    response += body;
    GOutputStream* output = g_io_stream_get_output_stream(G_IO_STREAM(connection));
    gsize written = 0;
    GError* error = nullptr;
    g_output_stream_write_all(output, response.data(), response.size(),
                              &written, nullptr, &error);
    if (error) g_error_free(error);
    g_io_stream_close(G_IO_STREAM(connection), nullptr, nullptr);
}

// Parámetros de la petición ya descodificados.
std::map<std::string, std::string> query_parameters(const std::string& target) {
    std::map<std::string, std::string> values;
    const auto query_start = target.find('?');
    if (query_start == std::string::npos) return values;
    gchar** parts = g_strsplit(target.c_str() + query_start + 1, "&", 64);
    for (gchar** part = parts; *part; ++part) {
        const std::string text = *part;
        const auto equal = text.find('=');
        if (equal == std::string::npos) continue;
        gchar* value = g_uri_unescape_string(text.c_str() + equal + 1, nullptr);
        if (value && g_utf8_validate(value, -1, nullptr)) values[text.substr(0, equal)] = value;
        g_free(value);
    }
    g_strfreev(parts);
    return values;
}

std::optional<SlideRect> parse_slide_rect(const std::string& text) {
    gchar** parts = g_strsplit(text.c_str(), ",", 5);
    std::optional<SlideRect> rect;
    if (g_strv_length(parts) == 4) {
        const SlideRect parsed{g_ascii_strtod(parts[0], nullptr), g_ascii_strtod(parts[1], nullptr),
                               g_ascii_strtod(parts[2], nullptr), g_ascii_strtod(parts[3], nullptr)};
        if (parsed.valid()) rect = parsed;
    }
    g_strfreev(parts);
    return rect;
}

bool parse_slide_request(const std::string& request, int& slide_index,
                         std::vector<std::string>& slide_ids, bool& from_slideshow,
                         bool& is_heartbeat) {
    const auto line_end = request.find("\r\n");
    if (line_end == std::string::npos) return false;
    const std::string line = request.substr(0, line_end);
    if (line.rfind("GET /slide?", 0) != 0) return false;
    const auto query_start = line.find('?');
    const auto query_end = line.find(' ', query_start);
    if (query_start == std::string::npos || query_end == std::string::npos) return false;
    const std::string query = line.substr(query_start + 1, query_end - query_start - 1);
    std::string index_text, token_text, ids_text, show_text, heartbeat_text;
    std::size_t start = 0;
    while (start <= query.size()) {
        const auto end = query.find('&', start);
        const std::string part = query.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const auto equal = part.find('=');
        if (equal != std::string::npos) {
            const auto key = part.substr(0, equal), value = part.substr(equal + 1);
            if (key == "index") index_text = value;
            if (key == "token") token_text = value;
            if (key == "ids") ids_text = value;
            if (key == "show") show_text = value;
            if (key == "hb") heartbeat_text = value;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (token_text != kToken || index_text.empty() || ids_text.empty()) return false;
    char* end_ptr = nullptr;
    const long value = std::strtol(index_text.c_str(), &end_ptr, 10);
    if (!end_ptr || *end_ptr != '\0' || value < 0 || value > 10000) return false;
    slide_ids.clear();
    std::size_t ids_start = 0;
    while (ids_start <= ids_text.size()) {
        const auto ids_end = ids_text.find(',', ids_start);
        const std::string id = ids_text.substr(ids_start, ids_end == std::string::npos ? std::string::npos : ids_end - ids_start);
        if (id.empty() || id.size() > 256) return false;
        slide_ids.push_back(id);
        if (slide_ids.size() > 1000) return false;
        if (ids_end == std::string::npos) break;
        ids_start = ids_end + 1;
    }
    if (slide_ids.empty() || static_cast<std::size_t>(value) >= slide_ids.size()) return false;
    if (std::set<std::string>(slide_ids.begin(), slide_ids.end()).size() != slide_ids.size()) return false;
    slide_index = static_cast<int>(value);
    from_slideshow = show_text == "1";
    is_heartbeat = heartbeat_text == "1";
    return true;
}
}  // namespace

OnlyOfficePluginBridge::~OnlyOfficePluginBridge() {
    stop();
}

bool OnlyOfficePluginBridge::start(
    SlideChangedHandler handler, SlideRectHandler rect_handler) {
    stop();
    handler_ = std::move(handler);
    rect_handler_ = std::move(rect_handler);
    service_ = g_socket_service_new();

    GInetAddress* address = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
    GSocketAddress* socket_address = g_inet_socket_address_new(address, kPort);
    GError* error = nullptr;
    const gboolean listening = g_socket_listener_add_address(
        G_SOCKET_LISTENER(service_), socket_address, G_SOCKET_TYPE_STREAM,
        G_SOCKET_PROTOCOL_TCP, nullptr, nullptr, &error);
    g_object_unref(socket_address);
    g_object_unref(address);

    if (!listening) {
        if (error) {
            g_warning("Mint Ink ONLYOFFICE bridge: %s", error->message);
            g_error_free(error);
        }
        g_clear_object(&service_);
        handler_ = {};
        rect_handler_ = {};
        return false;
    }

    g_signal_connect(service_, "incoming", G_CALLBACK(on_incoming), this);
    g_socket_service_start(service_);
    return true;
}

void OnlyOfficePluginBridge::stop() {
    if (service_) {
        g_socket_service_stop(service_);
        g_socket_listener_close(G_SOCKET_LISTENER(service_));
        g_clear_object(&service_);
    }
    handler_ = {};
    rect_handler_ = {};
    cancel_job();
}

void OnlyOfficePluginBridge::submit_job(
    const std::string& id, const std::string& document_title, std::string payload) {
    job_id_ = id;
    job_title_ = document_title;
    job_payload_ = std::move(payload);
    job_message_.clear();
    job_state_ = JobState::PENDING;
}

void OnlyOfficePluginBridge::cancel_job() {
    job_id_.clear();
    job_title_.clear();
    job_payload_.clear();
    job_message_.clear();
    job_state_ = JobState::NONE;
}

void OnlyOfficePluginBridge::handle_job_request(
    GSocketConnection* connection, const std::string& target, const std::string& origin) {
    // Los trazos del usuario solo se entregan al complemento instalado: una web
    // puede presentar «null», pero no «file://».
    const auto query = query_parameters(target);
    auto value = [&](const char* key) {
        const auto it = query.find(key);
        return it == query.end() ? std::string{} : it->second;
    };
    if (origin != "file://" || value("token") != kToken) {
        respond(connection, "403 Forbidden", "invalid-request");
        return;
    }
    if (target.rfind("/ink-job?", 0) == 0) {
        if (job_state_ != JobState::PENDING || value("title") != job_title_) {
            respond(connection, "404 Not Found", "no-job", origin);
            return;
        }
        job_state_ = JobState::CLAIMED;
        const std::string payload = std::move(job_payload_);
        job_payload_.clear();
        respond(connection, "200 OK", payload, origin);
        return;
    }
    if (job_state_ != JobState::CLAIMED || value("id") != job_id_) {
        respond(connection, "404 Not Found", "no-job", origin);
        return;
    }
    job_message_ = value("message").substr(0, 500);
    job_state_ = value("ok") == "1" ? JobState::SUCCEEDED : JobState::FAILED;
    respond(connection, "200 OK", "result-accepted", origin);
}

gboolean OnlyOfficePluginBridge::on_incoming(
    GSocketService*, GSocketConnection* connection, GObject*, gpointer user_data) {
    auto* self = static_cast<OnlyOfficePluginBridge*>(user_data);
    if (!self) return TRUE;

    GSocket* socket = g_socket_connection_get_socket(connection);
    g_socket_set_timeout(socket, 3);

    char buffer[kMaxRequestBytes + 1]{};
    GInputStream* input = g_io_stream_get_input_stream(G_IO_STREAM(connection));
    GError* error = nullptr;
    gsize total = 0;
    // Read a complete HTTP header, with a strict size and socket timeout.
    while (total < static_cast<gsize>(kMaxRequestBytes)) {
        const gssize count = g_input_stream_read(
            input, buffer + total, kMaxRequestBytes - total, nullptr, &error);
        if (count <= 0) break;
        total += static_cast<gsize>(count);
        buffer[total] = '\0';
        if (std::string(buffer, total).find("\r\n\r\n") != std::string::npos) break;
    }
    if (error) {
        g_error_free(error);
        respond(connection, "400 Bad Request", "read-error");
        return TRUE;
    }
    if (total == 0 || std::string(buffer, total).find("\r\n\r\n") == std::string::npos) {
        respond(connection, "400 Bad Request", "incomplete-request");
        return TRUE;
    }

    const std::string request(buffer, total);
    if (!trusted_browser_request(request)) {
        respond(connection, "403 Forbidden", "untrusted-origin");
        return TRUE;
    }

    // Ya validado contra la lista cerrada: se puede devolver tal cual.
    const std::string origin = header_value(request, "origin");
    if (request.rfind("OPTIONS ", 0) == 0) {
        respond(connection, "204 No Content", "", origin);
        return TRUE;
    }

    const auto method_end = request.find(' ');
    const auto target_end = request.find(' ', method_end + 1);
    const std::string target = target_end == std::string::npos
        ? std::string{} : request.substr(method_end + 1, target_end - method_end - 1);
    if (request.rfind("GET /ink-job?", 0) == 0 || request.rfind("GET /ink-result?", 0) == 0) {
        self->handle_job_request(connection, target, origin);
        return TRUE;
    }

    int slide_index = -1;
    std::vector<std::string> slide_ids;
    bool from_slideshow = false;
    bool is_heartbeat = false;
    if (!parse_slide_request(request, slide_index, slide_ids, from_slideshow, is_heartbeat)) {
        respond(connection, "403 Forbidden", "invalid-request", origin);
        return TRUE;
    }

    if (self->handler_) self->handler_(slide_index, slide_ids, from_slideshow, is_heartbeat);
    if (self->rect_handler_) {
        const auto query = query_parameters(target);
        const auto title = query.find("title");
        const auto rect = query.find("rect");
        if (title != query.end() && rect != query.end()) {
            self->rect_handler_(title->second, parse_slide_rect(rect->second));
        }
    }
    respond(connection, "200 OK",
            self->job_state_ == JobState::PENDING ? "ink-job" : "slide-accepted", origin);
    return TRUE;
}

}  // namespace mint_ink
#endif
