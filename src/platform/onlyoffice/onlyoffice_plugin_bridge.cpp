#include "platform/onlyoffice/onlyoffice_plugin_bridge.hpp"

#ifndef _WIN32

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <set>

namespace mint_ink {
namespace {
constexpr guint16 kPort = 17643;
constexpr const char* kToken = "mint-ink-onlyoffice-slide-sync-v1";
constexpr gssize kMaxRequestBytes = 65536;

void respond(GSocketConnection* connection, const char* status,
             const char* body = "") {
    const std::string response =
        std::string("HTTP/1.1 ") + status + "\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Access-Control-Allow-Private-Network: true\r\n"
        "Cache-Control: no-store\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Length: " + std::to_string(std::strlen(body)) + "\r\n"
        "Connection: close\r\n\r\n" + body;
    GOutputStream* output = g_io_stream_get_output_stream(G_IO_STREAM(connection));
    gsize written = 0;
    GError* error = nullptr;
    g_output_stream_write_all(output, response.data(), response.size(),
                              &written, nullptr, &error);
    if (error) g_error_free(error);
    g_io_stream_close(G_IO_STREAM(connection), nullptr, nullptr);
}

bool parse_slide_request(const std::string& request, int& slide_index,
                         std::vector<std::string>& slide_ids) {
    const auto line_end = request.find("\r\n");
    if (line_end == std::string::npos) return false;
    const std::string line = request.substr(0, line_end);
    if (line.rfind("GET /slide?", 0) != 0) return false;
    const auto query_start = line.find('?');
    const auto query_end = line.find(' ', query_start);
    if (query_start == std::string::npos || query_end == std::string::npos) return false;
    const std::string query = line.substr(query_start + 1, query_end - query_start - 1);
    std::string index_text, token_text, ids_text;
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
    return true;
}
}  // namespace

OnlyOfficePluginBridge::~OnlyOfficePluginBridge() {
    stop();
}

bool OnlyOfficePluginBridge::start(SlideChangedHandler handler) {
    stop();
    handler_ = std::move(handler);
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
}

gboolean OnlyOfficePluginBridge::on_incoming(
    GSocketService*, GSocketConnection* connection, GObject*, gpointer user_data) {
    auto* self = static_cast<OnlyOfficePluginBridge*>(user_data);
    if (!self) return TRUE;

    char buffer[kMaxRequestBytes + 1]{};
    GInputStream* input = g_io_stream_get_input_stream(G_IO_STREAM(connection));
    GError* error = nullptr;
    const gssize count = g_input_stream_read(
        input, buffer, kMaxRequestBytes, nullptr, &error);
    if (error) {
        g_error_free(error);
        respond(connection, "400 Bad Request", "read-error");
        return TRUE;
    }
    if (count <= 0) {
        respond(connection, "400 Bad Request", "empty-request");
        return TRUE;
    }

    const std::string request(buffer, static_cast<std::size_t>(count));
    if (request.rfind("OPTIONS ", 0) == 0) {
        respond(connection, "204 No Content");
        return TRUE;
    }

    int slide_index = -1;
    std::vector<std::string> slide_ids;
    if (!parse_slide_request(request, slide_index, slide_ids)) {
        respond(connection, "403 Forbidden", "invalid-request");
        return TRUE;
    }

    if (self->handler_) self->handler_(slide_index, slide_ids);
    respond(connection, "200 OK", "slide-accepted");
    return TRUE;
}

}  // namespace mint_ink
#endif
