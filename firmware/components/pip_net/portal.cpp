// The setup page on Pip's hotspot (plan §3.15), and a DNS responder that
// answers every name with the hotspot's address. Phones look up their
// connectivity-check hosts, reach this server, get redirected to the page and
// open it by themselves as a captive portal.
//
// The page takes a network's name and password (Pip keeps up to four; a name
// it already knows gets the new password) and the PIN from Pip's screen.
// Optionally it takes a town for the weather, a name for Pip and the
// transcription service: the bridge's address and its token, or an OpenAI key.
// Its script adds the phone's time zone, so one visit sets everything the
// clock and the weather need (plan §3.17). With a network saved, the Wi-Fi
// fields may stay empty to set the rest alone. It never sends any secret back: after a success
// it says "Wi-Fi connected" and, for a key, "ends in …abcd".
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>

#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "internal.h"
#include "lwip/sockets.h"
#include "pip/net/wire.h"
#include "zone_script.h"

namespace pip::net {
namespace {

constexpr char kTag[] = "net";
constexpr uint8_t kHotspotIp[4] = {192, 168, 4, 1};
constexpr char kPageUrl[] = "http://192.168.4.1/";
constexpr size_t kMaxBody = 2600;  // every field at its longest, URL-encoded

SemaphoreHandle_t s_lock = nullptr;
httpd_handle_t s_server = nullptr;
PinGuard s_pin;
SetupKnown s_known;
SetupPhase s_phase = SetupPhase::Waiting;
char s_detail[260] = "";
bool s_key_saved = false;  // with the last details
bool s_submitted = false;
Submission s_pending;

TaskHandle_t s_dns_task = nullptr;
volatile bool s_dns_stop = false;

struct Lock {
    Lock() { xSemaphoreTake(s_lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_lock); }
};

constexpr char kPageHead[] =
    "<!doctype html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Blip setup</title>"
    "<style>body{font-family:system-ui,sans-serif;max-width:30em;margin:1em auto;padding:0 1em;line-height:1.4}"
    "label{display:block;margin-top:1em}input{width:100%;font-size:1.1em;padding:.4em;box-sizing:border-box}"
    "input[type=checkbox]{width:auto}h2{font-size:1.2em;margin-top:1.5em}"
    ".hint{font-size:.9em;margin:.2em 0 0}button{margin-top:1.5em;font-size:1.1em;padding:.5em 1.5em}</style>";

// The form's parts, around what depends on what Pip already knows.
constexpr char kFormWifi[] =
    "<p>Blip joins this Wi-Fi to check the details, then keeps them encrypted and never shows them again. It "
    "remembers up to four networks; a name it already knows gets the new password.</p>"
    "<form method=\"post\" action=\"/save\" autocomplete=\"off\">"
    "<label>Wi-Fi name<input name=\"ssid\" maxlength=\"32\" autocapitalize=\"none\" "
    "autocorrect=\"off\" spellcheck=\"false\"";
constexpr char kFormPassword[] =
    "></label><label>Wi-Fi password<input name=\"pass\" type=\"password\" maxlength=\"63\"></label>";
constexpr char kFormPlace[] =
    "<h2>Weather and clock (optional)</h2>"
    "<label>Your town or postal code<input name=\"place\" maxlength=\"60\" placeholder=\"Springfield\"></label>"
    "<label>Temperatures in <select id=\"u\" name=\"units\"><option value=\"c\">&deg;C</option>"
    "<option value=\"f\"";
constexpr char kFormZone[] =
    ">&deg;F</option></select></label>"
    "<input id=\"zn\" name=\"zone\" type=\"hidden\"><input id=\"zr\" name=\"rule\" type=\"hidden\">"
    "<input id=\"zh\" name=\"twelve\" type=\"hidden\">"
    "<p class=\"hint\" id=\"zt\"></p><p class=\"hint\">Weather data by Open-Meteo.com (CC BY 4.0).</p>";
constexpr char kFormVoice[] =
    "<details><summary>Voice notes as text (optional)</summary>"
    "<p class=\"hint\">Blip sends voice notes to your own transcription bridge for their text.</p>"
    "<label>Bridge address<input name=\"service\" maxlength=\"95\" placeholder=\"http://192.168.1.10:8178\" "
    "autocapitalize=\"none\" autocorrect=\"off\" spellcheck=\"false\"></label>"
    "<label>Bridge token (or an OpenAI API key, with no address)<input id=\"k\" name=\"key\" type=\"password\" "
    "maxlength=\"199\" autocapitalize=\"none\" autocorrect=\"off\" spellcheck=\"false\"></label>"
    "<label class=\"hint\"><input type=\"checkbox\" onclick=\"k.type=this.checked?'text':'password'\"> Show it"
    "</label><p class=\"hint\">";
constexpr char kFormEnd[] =
    "</p></details>"
    "<label>Setup PIN (on Blip's screen)<input name=\"pin\" inputmode=\"numeric\" maxlength=\"6\" required></label>"
    "<button>Save and connect</button></form>";
// Fills in the phone's time zone and, until Pip has a town, the units its
// region uses. Without scripts Pip goes by the town's offset instead.
constexpr char kFormScript[] =
    "<script>" PIP_PHONE_ZONE_JS
    "try{const z=phoneZone(),$=i=>document.getElementById(i);$('zn').value=z.name;$('zr').value=z.rule;"
    "$('zh').value=z.twelve_hour?'1':'0';"
    "if(!zone)$('zt').textContent='Blip takes the time zone from this phone: '+z.name+'.'}"
    "catch(e){}"
    "if(!place&&/-(US|LR|BS|BZ|KY|PW|FM|MH)\\b/i.test(navigator.language))document.getElementById('u').value='f'"
    "</script>";

esp_err_t send_page(httpd_req_t *req, const char *body, bool refresh = false)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req, kPageHead);
    if (refresh) {
        httpd_resp_sendstr_chunk(req, "<meta http-equiv=\"refresh\" content=\"3;url=/status\">");
    }
    httpd_resp_sendstr_chunk(req, "</head><body>");
    httpd_resp_sendstr_chunk(req, body);
    httpd_resp_sendstr_chunk(req, "</body></html>");
    return httpd_resp_sendstr_chunk(req, nullptr);
}

bool read_body(httpd_req_t *req, char *body, size_t size)
{
    if (req->content_len >= size) {
        return false;
    }
    if (!server_read_body(req, body)) {
        return false;
    }
    body[req->content_len] = '\0';
    return true;
}

// An optional field: one that's absent counts as empty. False only when it's
// there but too long (or holds a NUL), never quietly emptied.
bool optional_field(const char *body, const char *name, char *out, size_t size)
{
    if (form_value(body, name, out, size)) {
        return true;
    }
    const size_t length = std::strlen(name);
    for (const char *p = body; p != nullptr; p = std::strchr(p, '&') != nullptr ? std::strchr(p, '&') + 1 : nullptr) {
        if (std::strncmp(p, name, length) == 0 && p[length] == '=') {
            return false;
        }
    }
    return true;
}

// Called with the lock held.
bool pin_matches(const char *body)
{
    char pin[12];
    const PinGuard::Answer answer = s_pin.check(form_value(body, "pin", pin, sizeof(pin)) ? pin : "");
    if (answer == PinGuard::Answer::Wrong) {
        ESP_LOGW(kTag, "setup: wrong PIN");
    } else if (answer == PinGuard::Answer::UsedUp) {
        ESP_LOGW(kTag, "setup: too many wrong PINs; a new PIN goes on the screen");
    }
    return answer == PinGuard::Answer::Right;
}

esp_err_t handle_form(httpd_req_t *req)
{
    std::string page = "<h1>Blip setup</h1>";
    SetupKnown known;
    {
        Lock lock;
        if (s_phase == SetupPhase::Connected) {
            page += "<p><b>" + html_escape(s_detail) + "</b> You can enter different details below.</p>";
        }
        known = s_known;
    }
    page += kFormWifi;
    page += known.wifi ? "" : " required";
    page += kFormPassword;
    // Before anything is saved on this unit, say that the save makes Pip's
    // permanent encryption key (the user's choice for release, 2026-12-15).
    if (known.wifi) {
        page += "<p class=\"hint\">Leave both empty to keep the networks Blip knows.</p>";
    } else if (!store_is_open()) {
        page += "<p class=\"hint\">This first save also makes the key that encrypts your details. It stays in Blip's "
                "chip for good; other firmware still installs afterwards.</p>";
    }
    page += kFormPlace;
    page += known.fahrenheit ? " selected" : "";
    page += kFormZone;
    page += std::string("<input name=\"had\" type=\"hidden\" value=\"") + (known.fahrenheit ? "f" : "c") + "\">";
    if (known.place) {
        page += "<p class=\"hint\">Blip has a town already. Leave it empty to keep it.</p>";
    }
    page += "<h2>Blip's name (optional)</h2><label>What to call Blip<input name=\"name\" maxlength=\"16\" placeholder=\"" +
            html_escape(pet_name()) + "\"></label>";
    page += kFormVoice;
    page += known.key ? "Transcription is set. Leave these empty to keep it, or enter just a new token."
                      : "You can also add these later.";
    page += kFormEnd;
    page += std::string("<script>const place=") + (known.place ? "1" : "0") + ",zone=" + (known.zone ? "1" : "0") +
            "</script>";
    page += kFormScript;
    return send_page(req, page.c_str());
}

esp_err_t handle_save(httpd_req_t *req)
{
    char body[kMaxBody];
    if (!read_body(req, body, sizeof(body))) {
        wipe(body, sizeof(body));
        return send_page(req, "<p>That didn't arrive in one piece.</p><p><a href=\"/\">Back</a></p>");
    }
    Submission entered = {};
    const char *problem = nullptr;
    {
        Lock lock;
        if (!pin_matches(body)) {
            problem = "Wrong PIN. Check Blip's screen.";
        } else if (s_phase == SetupPhase::Connecting || s_submitted) {
            problem = "Blip is still trying the last details.";
        }
    }
    if (problem == nullptr) {
        char address[96] = "";
        char name[80] = "";
        char choice[4] = "";
        const bool fits = optional_field(body, "ssid", entered.wifi.ssid, sizeof(entered.wifi.ssid)) &&
                          optional_field(body, "pass", entered.wifi.password, sizeof(entered.wifi.password)) &&
                          optional_field(body, "service", address, sizeof(address)) &&
                          optional_field(body, "key", entered.key, sizeof(entered.key)) &&
                          optional_field(body, "place", entered.place, sizeof(entered.place)) &&
                          optional_field(body, "name", name, sizeof(name));
        entered.units_changed = units_changed(body, entered.fahrenheit);
        // The zone comes from the page's script, not from the person: one Pip
        // can't use is left out rather than reported.
        entered.twelve_hour = form_value(body, "twelve", choice, sizeof(choice)) && choice[0] == '1';
        if (!form_value(body, "zone", entered.zone_name, sizeof(entered.zone_name)) ||
            !form_value(body, "rule", entered.zone_rule, sizeof(entered.zone_rule)) ||
            !check_zone(entered.zone_name, entered.zone_rule)) {
            entered.zone_name[0] = '\0';
            entered.zone_rule[0] = '\0';
        }
        tidy_key(entered.key);
        bool wifi_saved = false;
        {
            Lock lock;
            wifi_saved = s_known.wifi;
        }
        const bool keep_wifi = entered.wifi.ssid[0] == '\0' && entered.wifi.password[0] == '\0' && wifi_saved;
        if (!fits) {
            problem = "One of the fields is too long.";
        } else if (keep_wifi && address[0] == '\0' && entered.key[0] == '\0' && entered.place[0] == '\0' &&
                   name[0] == '\0' && !entered.units_changed) {
            problem = "Enter a Wi-Fi network, or something else to change.";
        } else if (!keep_wifi) {
            problem = check_wifi(entered.wifi.ssid, entered.wifi.password);
        }
        if (problem == nullptr) {
            problem = check_service(address, entered.service, sizeof(entered.service));
        }
        if (problem == nullptr) {
            const bool openai = entered.service[0] == '\0' && std::strncmp(entered.key, "sk-", 3) == 0;
            problem = check_key(entered.key, openai);
        }
        if (problem == nullptr && name[0] != '\0') {
            problem = page_set_name(name);  // needs no Wi-Fi: Pip takes it at once
        }
        wipe(address, sizeof(address));
    }
    wipe(body, sizeof(body));
    if (problem != nullptr) {
        wipe(&entered, sizeof(entered));
        char page[200];
        std::snprintf(page, sizeof(page), "<p>%s</p><p><a href=\"/\">Back</a></p>", problem);
        return send_page(req, page);
    }
    {
        Lock lock;
        s_pending = entered;
        s_submitted = true;
        s_phase = SetupPhase::Connecting;
        std::snprintf(s_detail, sizeof(s_detail), "Trying your Wi-Fi...");
    }
    wipe(&entered, sizeof(entered));
    ESP_LOGI(kTag, "setup: details received");
    return send_page(req, "<p>Connecting to your Wi-Fi&hellip; This page updates by itself, and Blip's screen "
                          "shows the result too.</p>",
                     true);
}

esp_err_t handle_status(httpd_req_t *req)
{
    std::string page;
    bool refresh = false;
    {
        Lock lock;
        // The detail can hold a town's name from the place search: escape it.
        switch (s_phase) {
        case SetupPhase::Waiting:
            page = "<p>Nothing entered yet.</p><p><a href=\"/\">Enter the details</a></p>";
            break;
        case SetupPhase::Connecting:
            page = "<p>Connecting to your Wi-Fi&hellip;</p>";
            refresh = true;
            break;
        case SetupPhase::Connected:
            page = "<p><b>" + html_escape(s_detail) + "</b></p>";
            if (s_key_saved) {
                page += "<p>Your transcription token is saved.</p>";
            }
            page += "<p>Blip turns this network off in a minute. You can close this page.</p>";
            break;
        case SetupPhase::Failed:
            page = "<p>" + html_escape(s_detail) + "</p><p><a href=\"/\">Try again</a></p>";
            break;
        }
    }
    return send_page(req, page.c_str(), refresh);
}

// Everything else, including phones' connectivity checks, goes to the page.
esp_err_t handle_missing(httpd_req_t *req, httpd_err_code_t error)
{
    if (std::strcmp(req->uri, "/favicon.ico") == 0) {
        return httpd_resp_send_err(req, error, nullptr);
    }
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", kPageUrl);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, nullptr, 0);
}

void dns_task(void *)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || bind(sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        ESP_LOGE(kTag, "setup: the DNS responder couldn't open port 53");
    } else {
        timeval timeout = {0, 200000};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        uint8_t query[512];
        uint8_t reply[512];
        while (!s_dns_stop) {
            sockaddr_in from = {};
            socklen_t from_length = sizeof(from);
            const int n = recvfrom(sock, query, sizeof(query), 0, reinterpret_cast<sockaddr *>(&from), &from_length);
            if (n <= 0) {
                continue;
            }
            // Only devices on the hotspot (192.168.4.0/24), never the home network.
            const uint32_t source = ntohl(from.sin_addr.s_addr);
            if ((source & 0xFFFFFF00u) != 0xC0A80400u) {
                continue;
            }
            const size_t length = dns_reply(query, static_cast<size_t>(n), kHotspotIp, reply, sizeof(reply));
            if (length > 0) {
                sendto(sock, reply, length, 0, reinterpret_cast<sockaddr *>(&from), from_length);
            }
        }
    }
    if (sock >= 0) {
        close(sock);
    }
    s_dns_task = nullptr;
    vTaskDelete(nullptr);
}

}  // namespace

bool portal_open(const char *pin, const SetupKnown &known)
{
    if (s_lock == nullptr) {
        s_lock = xSemaphoreCreateMutex();
    }
    {
        Lock lock;
        s_pin.open(pin);
        s_known = known;
        s_phase = SetupPhase::Waiting;
        s_detail[0] = '\0';
        s_key_saved = false;
        s_submitted = false;
    }
    static constexpr ServerRoute kRoutes[] = {
        {"/", HTTP_GET, handle_form},
        {"/save", HTTP_POST, handle_save},
        {"/status", HTTP_GET, handle_status},
    };
    // Pip is on the home network too while it tries the details. This page has
    // no sign-in, so only the hotspot's phones get it (review finding 13).
    if (!server_start(s_server, kRoutes, std::size(kRoutes), true)) {
        Lock lock;
        s_pin.close();
        return false;
    }
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, handle_missing);
    s_dns_stop = false;
    if (xTaskCreate(dns_task, "dns", 3072, nullptr, 4, &s_dns_task) != pdPASS) {
        ESP_LOGW(kTag, "setup: no captive DNS; the page still opens at its address");
    }
    return true;
}

void portal_close()
{
    server_stop(s_server);
    s_dns_stop = true;
    for (int i = 0; i < 20 && s_dns_task != nullptr; ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    Lock lock;
    wipe(&s_pending, sizeof(s_pending));
    s_submitted = false;
    s_pin.close();
}

void portal_set_known(const SetupKnown &known)
{
    Lock lock;
    s_known = known;
}

void portal_set_phase(SetupPhase phase, const char *detail, bool key_saved)
{
    Lock lock;
    s_phase = phase;
    std::snprintf(s_detail, sizeof(s_detail), "%s", detail);
    s_key_saved = key_saved;
    if (key_saved) {
        s_known.key = true;
    }
}

bool portal_take(Submission &out)
{
    Lock lock;
    if (!s_submitted) {
        return false;
    }
    out = s_pending;
    wipe(&s_pending, sizeof(s_pending));
    s_submitted = false;
    return true;
}

bool portal_take_pin_reset()
{
    Lock lock;
    return s_pin.take_used_up();
}

void portal_set_pin(const char *pin)
{
    Lock lock;
    s_pin.renew(pin);
}

}  // namespace pip::net
