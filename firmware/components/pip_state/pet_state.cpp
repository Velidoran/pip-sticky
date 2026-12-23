#include "pip/state/pet_state.h"

#include <cmath>
#include <memory>

#include "cJSON.h"

namespace pip::state {
namespace {

using JsonPtr = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

// Reads a whole number in [low, high] (all values here fit a double exactly).
bool read_whole(const cJSON *object, const char *key, double low, double high, double &out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!cJSON_IsNumber(item)) {
        return false;
    }
    const double value = item->valuedouble;
    if (value < low || value > high || value != std::floor(value)) {
        return false;
    }
    out = value;
    return true;
}

bool read_count(const cJSON *object, const char *key, uint32_t &out)
{
    double value = 0;
    if (!read_whole(object, key, 0, 4294967295.0, value)) {
        return false;
    }
    out = static_cast<uint32_t>(value);
    return true;
}

bool read_time(const cJSON *object, const char *key, int64_t &out)
{
    double value = 0;
    if (!read_whole(object, key, 0, 9007199254740991.0, value)) {
        return false;
    }
    out = static_cast<int64_t>(value);
    return true;
}

bool read_level(const cJSON *object, const char *key, int &out)
{
    double value = 0;
    if (!read_whole(object, key, 0, kMoodMax, value)) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

}  // namespace

std::string to_json(const PetState &state)
{
    JsonPtr root(cJSON_CreateObject(), cJSON_Delete);
    cJSON_AddNumberToObject(root.get(), "v", kPetStateVersion);
    cJSON_AddNumberToObject(root.get(), "seq", state.seq);
    cJSON_AddStringToObject(root.get(), "name", state.name.c_str());
    cJSON_AddNumberToObject(root.get(), "seed", state.seed);
    cJSON_AddNumberToObject(root.get(), "hatched_at", static_cast<double>(state.hatched_at));
    cJSON_AddNumberToObject(root.get(), "last_seen", static_cast<double>(state.last_seen));
    cJSON_AddNumberToObject(root.get(), "boots", state.boots);
    cJSON_AddNumberToObject(root.get(), "tickles", state.tickles);
    cJSON_AddNumberToObject(root.get(), "cheer", state.cheer);
    cJSON_AddNumberToObject(root.get(), "energy", state.energy);
    cJSON_AddNumberToObject(root.get(), "focus_sessions", state.focus_sessions);
    cJSON_AddNumberToObject(root.get(), "focus_minutes", state.focus_minutes);
    cJSON_AddNumberToObject(root.get(), "networks_met", state.networks_met);
    if (state.tune_day != 0) {
        cJSON_AddNumberToObject(root.get(), "tune_day", state.tune_day);  // optional: older copies lack it
    }
    if (state.welcome != WelcomeStep::Done) {
        cJSON_AddNumberToObject(root.get(), "welcome", static_cast<int>(state.welcome));  // optional too
    }
    char *text = cJSON_PrintUnformatted(root.get());
    std::string json = text != nullptr ? text : "";
    cJSON_free(text);
    return json;
}

bool from_json(const std::string &json, PetState &state)
{
    if (json.empty()) {
        return false;
    }
    JsonPtr root(cJSON_ParseWithLength(json.data(), json.size()), cJSON_Delete);
    if (!cJSON_IsObject(root.get())) {
        return false;
    }
    uint32_t version = 0;
    if (!read_count(root.get(), "v", version) || version < 1 || version > kPetStateVersion) {
        return false;
    }

    // Fields every version has.
    PetState parsed;
    if (!read_count(root.get(), "seq", parsed.seq) || !read_count(root.get(), "boots", parsed.boots) ||
        !read_count(root.get(), "tickles", parsed.tickles)) {
        return false;
    }
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root.get(), "name");
    if (!cJSON_IsString(name) || name->valuestring == nullptr) {
        return false;
    }
    parsed.name = name->valuestring;
    if (parsed.name.empty() || parsed.name.size() > kMaxNameLength) {
        return false;
    }
    // Only a backup edited by hand has a name Pip can't draw; the rest of it
    // is still good (review finding 28, 2026-12-22).
    parsed.name = clean_name(parsed.name);
    if (parsed.name.empty() || !can_draw_name(parsed.name)) {
        parsed.name = PetState().name;
    }

    // Added in version 2; a version 1 copy keeps the defaults.
    if (version >= 2) {
        if (!read_count(root.get(), "seed", parsed.seed) || !read_time(root.get(), "hatched_at", parsed.hatched_at) ||
            !read_time(root.get(), "last_seen", parsed.last_seen) || !read_level(root.get(), "cheer", parsed.cheer) ||
            !read_level(root.get(), "energy", parsed.energy) ||
            !read_count(root.get(), "focus_sessions", parsed.focus_sessions) ||
            !read_count(root.get(), "focus_minutes", parsed.focus_minutes)) {
            return false;
        }
    }
    // Added in version 3.
    if (version >= 3 && !read_count(root.get(), "networks_met", parsed.networks_met)) {
        return false;
    }
    // Optional (2026-11-20, holiday tunes): absent is 0; present must be valid.
    if (cJSON_GetObjectItemCaseSensitive(root.get(), "tune_day") != nullptr &&
        !read_count(root.get(), "tune_day", parsed.tune_day)) {
        return false;
    }
    // Optional (2026-12-22, the welcome): absent is Done, and so is a step
    // this version doesn't know.
    if (cJSON_GetObjectItemCaseSensitive(root.get(), "welcome") != nullptr) {
        uint32_t step = 0;
        if (!read_count(root.get(), "welcome", step)) {
            return false;
        }
        parsed.welcome = step <= kWelcomeSteps ? static_cast<WelcomeStep>(step) : WelcomeStep::Done;
    }
    state = parsed;
    return true;
}

std::string clean_name(const std::string &text)
{
    std::string out;
    size_t characters = 0;
    bool space = false;
    for (size_t at = 0; at < text.size();) {
        const auto lead = static_cast<unsigned char>(text[at]);
        const size_t length = lead < 0x80 ? 1 : lead >= 0xC2 && lead < 0xE0 ? 2 : (lead & 0xF0) == 0xE0 ? 3
                              : lead >= 0xF0 && lead < 0xF5                  ? 4
                                                                             : 0;
        bool whole = length > 0 && at + length <= text.size();
        for (size_t i = 1; whole && i < length; ++i) {
            whole = (static_cast<unsigned char>(text[at + i]) & 0xC0) == 0x80;
        }
        if (!whole) {
            ++at;  // a stray byte
            continue;
        }
        const auto second = length > 1 ? static_cast<unsigned char>(text[at + 1]) : 0;
        const bool control = lead < 0x20 || lead == 0x7F || (lead == 0xC2 && second < 0xA0);
        // Overlong forms, surrogates and beyond U+10FFFF.
        const bool bad = (lead == 0xE0 && second < 0xA0) || (lead == 0xED && second >= 0xA0) ||
                         (lead == 0xF0 && second < 0x90) || (lead == 0xF4 && second >= 0x90);
        if (lead == ' ' || lead == '\t' || lead == '\n') {
            space = !out.empty();
        } else if (!control && !bad) {
            const size_t extra = space ? 1 : 0;
            if (characters + extra + 1 > kMaxNameCharacters || out.size() + extra + length > kMaxNameLength) {
                break;
            }
            if (space) {
                out += ' ';
            }
            out.append(text, at, length);
            characters += extra + 1;
            space = false;
        }
        at += length;
    }
    return out;
}

int load_newest(const std::vector<std::string> &copies, PetState &state)
{
    int best = -1;
    PetState best_state;
    for (size_t i = 0; i < copies.size(); ++i) {
        PetState candidate;
        if (from_json(copies[i], candidate) && (best < 0 || candidate.seq > best_state.seq)) {
            best = static_cast<int>(i);
            best_state = candidate;
        }
    }
    if (best >= 0) {
        state = best_state;
    }
    return best;
}

bool can_draw_name(const std::string &name)
{
    for (size_t at = 0; at < name.size();) {
        const auto lead = static_cast<unsigned char>(name[at]);
        if (lead < 0x80) {
            if (lead < 0x20 || lead == 0x7F) {
                return false;
            }
            at += 1;
        } else if ((lead == 0xC2 || lead == 0xC3) && at + 1 < name.size()) {
            at += 2;  // U+0080-U+00FF; clean_name() dropped the controls
        } else if (name.compare(at, 3, "\u2018") == 0 || name.compare(at, 3, "\u2019") == 0 ||
                   name.compare(at, 3, "\u2013") == 0) {
            at += 3;  // what phones type for ' and -
        } else {
            return false;
        }
    }
    return true;
}

}  // namespace pip::state
