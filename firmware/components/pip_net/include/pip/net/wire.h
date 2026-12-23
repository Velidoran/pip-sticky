#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// The byte-level parts of Pip's setup hotspot that don't need ESP-IDF, so the
// host tests cover them: the captive DNS answer, the setup form's decoding and
// the checks on what was entered.
namespace pip::net {

// Answers a DNS query with `ip` (e.g. {192, 168, 4, 1}) for an A question and
// with no records for any other type, so a phone looking up its
// connectivity-check host lands on the setup page. Returns the reply's
// length, or 0 when the query isn't a well-formed standard query with one
// question (nothing is sent back then).
size_t dns_reply(const uint8_t *query, size_t length, const uint8_t ip[4], uint8_t *out, size_t capacity);

// URL-decodes the value of `name` from an application/x-www-form-urlencoded
// body. False when it's missing, doesn't fit, or decodes to a NUL byte; out
// is wiped then.
bool form_value(const char *body, const char *name, char *out, size_t size);

// nullptr when the entered details are usable, otherwise a sentence for the
// setup page.
const char *check_wifi(const char *ssid, const char *password);
// The transcription key: an OpenAI API key (sk-...) when `openai`, else a
// bridge token (letters, digits, - and _). An empty key is fine: nothing changes.
const char *check_key(const char *key, bool openai);
// Takes out the spaces people type or paste into a key, in place.
void tidy_key(char *key);

// --- Transcription (plan §4.1) --------------------------------------------------
// The bridge and OpenAI take the same request, so a service is a base URL.
inline constexpr char kOpenAiBase[] = "https://api.openai.com";
// Tidies the service address from the setup page into `base`
// ("http://192.168.1.10:8178"): http:// is assumed, and a trailing / or /v1
// is dropped. Empty stays empty. nullptr when usable, otherwise a sentence.
const char *check_service(const char *address, char *base, size_t size);
bool is_openai(const char *base);
// What Pip's own screen calls it: "192.168.1.10:8178", or "OpenAI".
void service_label(const char *base, char *out, size_t size);
// The model to ask for: the bridge uses its own whatever the name.
const char *transcription_model(const char *base);
// The multipart/form-data around a note's WAV: the model field and the file
// part's headers, then the closing boundary.
std::string multipart_head(const char *boundary, const char *model, const char *file_name);
std::string multipart_tail(const char *boundary);
// The text from the service's answer ({"text": "..."}); false otherwise.
bool parse_transcript(const std::string &body, std::string &text);
// A time zone from the phone page: an IANA-style name of at most 47
// characters (letters, digits, / _ + -) and a POSIX rule Pip can compute with.
bool check_zone(const char *name, const char *rule);
// The user's birthday from the phone page (plan §3.11): month 1-12 and a day
// that month can have (February 29 too), or 0 and 0 for none.
bool check_birthday(int month, int day);

// The PIN on Pip's screen, as a page checks it. Five wrong ones use it up: it
// stops working at once, and the caller shows a new one. After three used up,
// the phone page closes, so guessing gets 15 tries in a million, not days of
// them (review finding 4, 2026-12-22). Not thread-safe: the pages hold their lock.
class PinGuard {
public:
    static constexpr int kTries = 5;
    static constexpr int kUsedUpMax = 3;
    enum class Answer : uint8_t { Right, Wrong, UsedUp };

    void open(const char *pin);    // a page opens: nothing counted yet
    void renew(const char *pin);   // a new PIN for a page that's open; what's counted stays
    void close();                  // no PIN is right any more
    Answer check(const char *pin);
    // True once after the PIN was used up: time to show a new one.
    bool take_used_up();
    bool locked() const { return used_up_ >= kUsedUpMax; }

private:
    char pin_[8] = "";
    int wrong_ = 0;
    int used_up_ = 0;
    bool renew_ = false;
};

// When the setup hotspot closes: 10 minutes after it opened or the last try
// ended, or a minute after a try that worked, so the page can show the result.
// Each new try starts this again, so a second one is never cut off by the
// first one's minute (review finding 12, 2026-12-22). Times are esp_timer's.
class SetupWindow {
public:
    static constexpr int64_t kOpenUs = 10 * 60 * 1000000LL;
    static constexpr int64_t kLingerUs = 60 * 1000000LL;
    enum class End : uint8_t { None, TimedOut, Done };

    void open(int64_t now);
    void tried(int64_t now, bool worked);  // a try with the page's details ended
    End check(int64_t now) const;          // Done once any try worked
    bool worked() const { return any_worked_; }

private:
    int64_t since_ = 0;
    bool last_worked_ = false;
    bool any_worked_ = false;
};

// The setup page's temperature units. The page also sends the ones it showed
// ("had"), so Pip can tell a choice from what was there already. True when
// they were changed.
bool units_changed(const char *body, bool &fahrenheit);

// The phone page takes a backup of at most this many bytes. More than the
// largest one Pip makes: a notes book at every limit (test_large_notes).
inline constexpr size_t kMaxBackupBytes = 1536 * 1024;

// {"error":"..."} for a page, with whatever is in the message escaped.
std::string error_json(const char *message);

// Text for a page's HTML, in an element or a quoted attribute.
std::string html_escape(const std::string &text);

// The text of a Wi-Fi QR code (WIFI:T:WPA;S:<name>;P:<passphrase>;;), with
// \ ; , : and " escaped, which phone cameras read to join a network.
std::string wifi_qr_payload(const char *name, const char *passphrase);

// "…abcd": the last four characters, the most any screen or page shows of a key.
void key_hint(const char *key, char *out, size_t size);

// Overwrites a buffer that held a secret, in a way the compiler keeps.
void wipe(void *data, size_t size);

}  // namespace pip::net
