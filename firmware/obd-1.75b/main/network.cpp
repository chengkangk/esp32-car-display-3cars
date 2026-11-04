#include "runtime.hpp"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "lwip/ip4_addr.h"
#include <cstdio>
#include <cstring>

extern const char index_start[] asm("_binary_index_html_start");
extern const char index_end[] asm("_binary_index_html_end");
extern const char app_start[] asm("_binary_app_mjs_start");
extern const char app_end[] asm("_binary_app_mjs_end");
extern const char input_start[] asm("_binary_input_mjs_start");
extern const char input_end[] asm("_binary_input_mjs_end");

namespace app {
namespace {
httpd_handle_t server;
constexpr const char *tag = "obd_network";
esp_err_t respond(httpd_req_t *req, const char *type, const char *body, size_t length) {
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    return httpd_resp_send(req, body, length);
}
esp_err_t unavailable(httpd_req_t *req, bool conflict, const char *message) {
    httpd_resp_set_status(req, conflict ? "409 Conflict" : "503 Service Unavailable");
    return respond(req, "text/plain", message, std::strlen(message));
}
esp_err_t page(httpd_req_t *req) {
    if (std::strcmp(req->uri, "/app.mjs") == 0)
        return respond(req, "text/javascript", app_start, app_end - app_start - 1);
    if (std::strcmp(req->uri, "/input.mjs") == 0)
        return respond(req, "text/javascript", input_start, input_end - input_start - 1);
    return respond(req, "text/html; charset=utf-8", index_start, index_end - index_start - 1);
}
void number(char *out, size_t size, const obd::Value &v) {
    if (v.valid) std::snprintf(out, size, "%d", v.value);
    else std::snprintf(out, size, "null");
}
esp_err_t state(httpd_req_t *req) {
    View view;
    if (!read_view(view)) return unavailable(req, false, "Busy");
    char rpm[16], speed[16], coolant[16], load[16], json[320];
    number(rpm, sizeof(rpm), view.dashboard.data.rpm);
    number(speed, sizeof(speed), view.dashboard.data.speed);
    number(coolant, sizeof(coolant), view.dashboard.data.coolant);
    number(load, sizeof(load), view.dashboard.data.load);
    std::snprintf(json, sizeof(json),
        "{\"rpm\":%s,\"speed\":%s,\"coolant\":%s,\"load\":%s,\"target\":%u,\"effect\":%s}",
        rpm, speed, coolant, load, view.dashboard.target,
        view.dashboard.effect == obd::EffectPhase::Playing ? "true" : "false");
    return respond(req, "application/json", json, std::strlen(json));
}
bool same_origin(httpd_req_t *req) {
    // Browser controls are same-origin, text/plain. Refuse cross-site POSTs.
    char origin[128], host[96], expected[128], fetch_site[24];
    if (httpd_req_get_hdr_value_str(req, "Sec-Fetch-Site", fetch_site, sizeof(fetch_site)) == ESP_OK &&
        std::strcmp(fetch_site, "cross-site") == 0) return false;
    if (httpd_req_get_hdr_value_len(req, "Origin")) {
        if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK ||
            httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) return false;
        std::snprintf(expected, sizeof(expected), "http://%s", host);
        return std::strcmp(origin, expected) == 0;
    }
    return true;
}
esp_err_t session(httpd_req_t *req) {
    if (!same_origin(req) || req->content_len != 0)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid session request");
    Command cmd;
    cmd.action = Action::Session;
    do { cmd.token = esp_random(); } while (!cmd.token);
    if (!request(cmd)) return unavailable(req, true, "Controller busy");
    char json[48];
    std::snprintf(json, sizeof(json), "{\"session\":%lu}", static_cast<unsigned long>(cmd.token));
    return respond(req, "application/json", json, std::strlen(json));
}
esp_err_t control(httpd_req_t *req) {
    if (!same_origin(req) || req->content_len <= 0 || req->content_len >= 80)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid control request");
    char body[80] = {};
    int offset = 0;
    while (offset < req->content_len) {
        const int count = httpd_req_recv(req, body + offset, req->content_len - offset);
        if (count <= 0) return ESP_FAIL;
        offset += count;
    }
    if (std::strlen(body) != static_cast<size_t>(req->content_len))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Embedded null");
    // Decimal unsigned values only; reject overflow, signs, suffixes and extras.
    uint32_t values[4] = {};
    const char *cursor = body;
    for (unsigned i = 0; i < 4; ++i) {
        if (*cursor < '0' || *cursor > '9')
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid control body");
        uint64_t value = 0;
        while (*cursor >= '0' && *cursor <= '9') {
            value = value * 10 + (*cursor++ - '0');
            if (value > UINT32_MAX) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Overflow");
        }
        values[i] = value;
        if (i < 3 && *cursor++ != ' ')
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid separator");
    }
    if (*cursor || values[2] > 3 || values[3] > 1)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid control values");
    Command cmd;
    cmd.action = Action::Control;
    cmd.token = values[0]; cmd.sequence = values[1];
    cmd.value = values[2]; cmd.restore = values[3] != 0;
    if (!request(cmd)) return unavailable(req, true, "Expired session");
    return respond(req, "application/json", "{}", 2);
}
void serve() {
    if (server) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 2;
    cfg.send_wait_timeout = 2;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    const httpd_uri_t routes[] = {
        {"/", HTTP_GET, page, nullptr},
        {"/app.mjs", HTTP_GET, page, nullptr},
        {"/input.mjs", HTTP_GET, page, nullptr},
        {"/api/state", HTTP_GET, state, nullptr},
        {"/api/session", HTTP_POST, session, nullptr},
        {"/api/control", HTTP_POST, control, nullptr},
    };
    for (const auto &route : routes) ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
}
void event(void *, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) esp_wifi_connect();
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        Command cmd; cmd.action = Action::Network;
        std::snprintf(cmd.address, sizeof(cmd.address), "Wi-Fi disconnected"); post(cmd);
        cmd.action = Action::RealConnection; cmd.value = 0; post(cmd);
        esp_wifi_connect();
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *ip = static_cast<ip_event_got_ip_t *>(data);
        Command cmd; cmd.action = Action::Network;
        std::snprintf(cmd.address, sizeof(cmd.address), "http://" IPSTR, IP2STR(&ip->ip_info.ip));
        post(cmd);
        ESP_LOGI(tag, "Controller: %s", cmd.address);
        serve();
    }
}
}
void start_network() {
    if (!std::strlen(CONFIG_OBD_WIFI_SSID)) {
        ESP_LOGI(tag, "Configure development STA Wi-Fi in menuconfig");
        return;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event, nullptr));
    wifi_config_t config = {};
    std::snprintf(reinterpret_cast<char *>(config.sta.ssid), sizeof(config.sta.ssid), "%s", CONFIG_OBD_WIFI_SSID);
    std::snprintf(reinterpret_cast<char *>(config.sta.password), sizeof(config.sta.password), "%s", CONFIG_OBD_WIFI_PASSWORD);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
}
} // namespace app
