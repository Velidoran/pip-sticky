#include "pip/ui/glance.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "pip/state/clock.h"

namespace pip::ui {
namespace {

constexpr const char *kWeekdays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
constexpr const char *kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                                   "July",    "August",   "September", "October", "November", "December"};
constexpr size_t kItemBytes = 60;  // more than a line of the sleep screen holds
constexpr int kRainWorthSaying = 30;  // percent, as Environment has it

int32_t date_key(int year, int month, int day)
{
    return year * 10000 + month * 100 + day;
}

// Days since 1970-01-01 of a yyyymmdd date.
int64_t day_number(int32_t date)
{
    return state::to_epoch({static_cast<int>(date / 10000), static_cast<int>(date / 100 % 100),
                            static_cast<int>(date % 100), 0, 0, 0}) /
           86400;
}

int16_t whole(float value)
{
    return static_cast<int16_t>(std::clamp<long>(std::lround(value), -999, 999));
}

// At most max_bytes, cut between characters, with an ellipsis when cut.
std::string cut(const std::string &text, size_t max_bytes)
{
    if (text.size() <= max_bytes) {
        return text;
    }
    size_t end = max_bytes - std::strlen("…");
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    return text.substr(0, end) + "…";
}

GlanceZone pack_zone(const state::Zone &zone)
{
    GlanceZone out;
    out.std_offset_s = zone.std_offset_s;
    out.dst_offset_s = zone.dst_offset_s;
    out.has_dst = zone.has_dst ? 1 : 0;
    const auto pack = [](const state::ZoneDate &from, int32_t *to) {
        to[0] = from.month;
        to[1] = from.week;
        to[2] = from.weekday;
        to[3] = from.time_s;
    };
    pack(zone.start, out.start);
    pack(zone.end, out.end);
    return out;
}

state::Zone unpack_zone(const GlanceZone &zone)
{
    state::Zone out;
    out.std_offset_s = zone.std_offset_s;
    out.dst_offset_s = zone.dst_offset_s;
    out.has_dst = zone.has_dst != 0;
    const auto unpack = [](const int32_t *from) {
        state::ZoneDate to;
        to.month = static_cast<int>(from[0]);
        to.week = static_cast<int>(from[1]);
        to.weekday = static_cast<int>(from[2]);
        to.time_s = from[3];
        return to;
    };
    out.start = unpack(zone.start);
    out.end = unpack(zone.end);
    return out;
}

void fill_pin(Glance &out, const notes::Book &book)
{
    const notes::Entry *entry = book.pinned != 0 ? notes::find(book, book.pinned) : nullptr;
    if (entry == nullptr) {
        return;
    }
    std::snprintf(out.title, sizeof(out.title), "%s", cut(entry->title, sizeof(out.title) - 1).c_str());
    if (entry->kind == notes::Kind::Note) {
        out.pin = static_cast<uint8_t>(GlancePin::Note);
        std::snprintf(out.text, sizeof(out.text), "%s", cut(entry->body, sizeof(out.text) - 1).c_str());
        return;
    }
    out.pin = static_cast<uint8_t>(GlancePin::List);
    out.total = static_cast<uint16_t>(entry->items.size());
    out.open = static_cast<uint16_t>(notes::open_items(*entry));
    std::string text;
    for (const notes::Item &item : entry->items) {
        if (item.done) {
            continue;
        }
        const std::string line = cut(item.text, kItemBytes);
        if (text.size() + 1 + line.size() >= sizeof(out.text)) {
            break;  // the screen says how many more there are
        }
        text += text.empty() ? line : "\n" + line;
    }
    std::snprintf(out.text, sizeof(out.text), "%s", text.c_str());
}

}  // namespace

void fill_glance(Glance &out, bool dated, int64_t now, const state::Zone &zone, const env::Weather &weather,
                 const notes::Book *book, bool portrait, bool turned)
{
    std::memset(&out, 0, sizeof(out));
    out.portrait = portrait ? 1 : 0;
    out.turned = turned ? 1 : 0;
    if (dated) {
        out.zone = pack_zone(zone);
        out.shown_date = glance_date(out, now);
        const int count = weather.valid ? std::clamp(weather.day_count, 0, env::kDays) : 0;
        for (int i = 0; i < count; ++i) {
            const env::Day &day = weather.days[i];
            out.days[i] = {date_key(day.year, day.month, day.day), whole(day.max), whole(day.min),
                           static_cast<int16_t>(day.code), static_cast<int16_t>(day.rain_chance)};
        }
    }
    if (book != nullptr) {
        fill_pin(out, *book);
    }
}

bool glance_shown(const Glance &glance)
{
    return glance.shown_date != 0 || glance.pin != static_cast<uint8_t>(GlancePin::None);
}

int32_t glance_date(const Glance &glance, int64_t at)
{
    const state::CivilTime local = state::to_local(unpack_zone(glance.zone), at);
    return date_key(local.year, local.month, local.day);
}

bool glance_due(const Glance &glance, int64_t at)
{
    return glance.shown_date != 0 && glance_date(glance, at) != glance.shown_date;
}

const GlanceDay *glance_day(const Glance &glance, int32_t date)
{
    for (const GlanceDay &day : glance.days) {
        if (date != 0 && day.date == date) {
            return &day;
        }
    }
    return nullptr;
}

void glance_forecast(const GlanceDay &day, char *out, size_t size)
{
    char what[40];
    if (day.rain >= kRainWorthSaying) {
        std::snprintf(what, sizeof(what), "%d%% rain", day.rain);
    } else {
        std::snprintf(what, sizeof(what), "%s", env::describe(day.code));
    }
    std::snprintf(out, size, "%s%s%d° / %d°", what, what[0] != '\0' ? ", " : "", day.high, day.low);
}

const char *glance_weekday(int32_t date)
{
    return kWeekdays[((day_number(date) + 4) % 7 + 7) % 7];  // 1970-01-01 was a Thursday
}

void glance_month_day(int32_t date, char *out, size_t size)
{
    std::snprintf(out, size, "%s %d", kMonths[std::clamp(static_cast<int>(date / 100 % 100), 1, 12) - 1],
                  static_cast<int>(date % 100));
}

void glance_since(const Glance &glance, int64_t slept_at, int64_t now, const char *since, char *out, size_t size)
{
    std::snprintf(out, size, "%s", since);
    if (glance.shown_date == 0 || slept_at <= 0 || now <= 0 || since[0] == '\0') {
        return;
    }
    const int32_t then = glance_date(glance, slept_at);
    const int64_t days = day_number(glance_date(glance, now)) - day_number(then);
    if (days <= 0) {
        return;
    }
    if (days < 7) {
        std::snprintf(out, size, "%.3s %s", glance_weekday(then), since);
    } else {
        std::snprintf(out, size, "%.3s %d", kMonths[std::clamp(static_cast<int>(then / 100 % 100), 1, 12) - 1],
                      static_cast<int>(then % 100));
    }
}

}  // namespace pip::ui
