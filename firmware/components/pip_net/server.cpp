// What the setup page and the phone page share: a web server that a stalled or
// hostile connection can't hold open. ESP-IDF's server has one thread, and
// httpd_stop() waits for it, so a request that never finished used to keep the
// page, the network task and Pip awake (review finding 3, 2026-12-22). Here,
// once server_stop() starts, every read gives up at its next turn (at most the
// server's 5 s timeout) and every write a few seconds later.
#include <atomic>
#include <cerrno>

#include "esp_log.h"
#include "esp_timer.h"
#include "internal.h"
#include "lwip/sockets.h"

namespace pip::net {
namespace {

constexpr char kTag[] = "net";
constexpr int64_t kSendGraceUs = 3 * 1000000LL;   // for the answer on its way when the page closes
constexpr int64_t kBodyBaseUs = 15 * 1000000LL;   // for a whole request body,
constexpr int64_t kBodyBytesPerSecond = 16 * 1024;  // and a second more for each of these

// When the server began to close (esp_timer time), 0 while it's open. Only one
// of the two servers runs at a time: both use port 80.
std::atomic<int64_t> s_closing{0};
std::atomic<bool> s_hotspot_only{false};

constexpr uint32_t kHotspotAddress = 0xC0A80401;  // 192.168.4.1, Pip's address on its hotspot (a /24)

// An IPv4 address in host order; 0 for anything else. The server listens on
// IPv6 too, so IPv4 connections carry mapped addresses (::ffff:a.b.c.d).
uint32_t ipv4_of(const sockaddr_storage &address)
{
    if (address.ss_family == AF_INET) {
        return ntohl(reinterpret_cast<const sockaddr_in &>(address).sin_addr.s_addr);
    }
    if (address.ss_family != AF_INET6) {
        return 0;
    }
    const uint8_t *b = reinterpret_cast<const sockaddr_in6 &>(address).sin6_addr.s6_addr;
    bool mapped = b[10] == 0xFF && b[11] == 0xFF;
    for (int i = 0; i < 10; ++i) {
        mapped = mapped && b[i] == 0;
    }
    return mapped ? static_cast<uint32_t>(b[12]) << 24 | static_cast<uint32_t>(b[13]) << 16 |
                        static_cast<uint32_t>(b[14]) << 8 | b[15]
                  : 0;
}

// Both ends, because a home network may use 192.168.4.x as well.
bool on_hotspot(int fd)
{
    sockaddr_storage own = {};
    sockaddr_storage peer = {};
    socklen_t own_size = sizeof(own);
    socklen_t peer_size = sizeof(peer);
    return getsockname(fd, reinterpret_cast<sockaddr *>(&own), &own_size) == 0 &&
           getpeername(fd, reinterpret_cast<sockaddr *>(&peer), &peer_size) == 0 &&
           ipv4_of(own) == kHotspotAddress && (ipv4_of(peer) >> 8) == (kHotspotAddress >> 8);
}

int socket_result(int n)
{
    if (n >= 0) {
        return n;
    }
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
}

int guarded_recv(httpd_handle_t, int fd, char *into, size_t size, int flags)
{
    if (s_closing.load() != 0) {
        return HTTPD_SOCK_ERR_FAIL;
    }
    return socket_result(recv(fd, into, size, flags));
}

int guarded_send(httpd_handle_t, int fd, const char *data, size_t size, int flags)
{
    const int64_t closing = s_closing.load();
    if (closing != 0 && esp_timer_get_time() - closing > kSendGraceUs) {
        return HTTPD_SOCK_ERR_FAIL;
    }
    return socket_result(send(fd, data, size, flags));
}

esp_err_t guard_session(httpd_handle_t server, int fd)
{
    if (s_hotspot_only.load() && !on_hotspot(fd)) {
        return ESP_FAIL;  // closes it
    }
    httpd_sess_set_recv_override(server, fd, guarded_recv);
    httpd_sess_set_send_override(server, fd, guarded_send);
    return ESP_OK;
}

}  // namespace

bool server_start(httpd_handle_t &server, const ServerRoute *routes, size_t count, bool hotspot_only)
{
    s_closing = 0;
    s_hotspot_only = hotspot_only;
    // Phones probe for internet every few seconds; each probe is a "not found"
    // warning from the server before it reaches the redirect.
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.lru_purge_enable = true;
    config.keep_alive_enable = true;  // a phone that left the Wi-Fi frees its connection
    config.max_uri_handlers = static_cast<uint16_t>(count);
    config.open_fn = guard_session;
    esp_err_t result = httpd_start(&server, &config);
    if (result != ESP_OK) {
        server = nullptr;
    }
    for (size_t i = 0; i < count && result == ESP_OK; ++i) {
        httpd_uri_t uri = {};
        uri.uri = routes[i].uri;
        uri.method = routes[i].method;
        uri.handler = routes[i].handler;
        result = httpd_register_uri_handler(server, &uri);
    }
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "the web server didn't start: %s", esp_err_to_name(result));
        server_stop(server);
        return false;
    }
    return true;
}

void server_stop(httpd_handle_t &server)
{
    if (server != nullptr) {
        s_closing = esp_timer_get_time();
        httpd_stop(server);
        server = nullptr;
    }
}

bool server_closing()
{
    return s_closing.load() != 0;
}

bool server_read_body(httpd_req_t *req, char *out)
{
    const int64_t deadline =
        esp_timer_get_time() + kBodyBaseUs + static_cast<int64_t>(req->content_len) * 1000000 / kBodyBytesPerSecond;
    size_t got = 0;
    while (got < req->content_len) {
        const int n = httpd_req_recv(req, out + got, req->content_len - got);
        if (n > 0) {
            got += static_cast<size_t>(n);
        } else if (n != HTTPD_SOCK_ERR_TIMEOUT) {
            return false;
        }
        if (got < req->content_len && esp_timer_get_time() > deadline) {
            return false;
        }
    }
    return true;
}

}  // namespace pip::net
