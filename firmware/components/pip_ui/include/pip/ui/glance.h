#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "pip/env/weather.h"
#include "pip/notes/notes.h"
#include "pip/state/zone.h"

// What the snoozing-Pip sleep screen says besides "asleep" (plan §4.5): the
// date, the day's forecast and the pinned list or note. Main keeps a copy in
// RTC memory, so a short timer wake after midnight can draw the new day
// without storage, the card or Wi-Fi. So: plain data with no constructor, no
// padding, and text cut to what a sleep screen can hold.
namespace pip::ui {

enum class GlancePin : uint8_t { None, List, Note };

// A time zone (state::Zone) as plain data.
struct GlanceZone {
    int32_t std_offset_s;
    int32_t dst_offset_s;
    int32_t has_dst;
    int32_t start[4];  // month, week, weekday, time_s
    int32_t end[4];
};

struct GlanceDay {
    int32_t date;  // yyyymmdd; 0 for none
    int16_t high;  // whole degrees, in the forecast's units
    int16_t low;
    int16_t code;  // WMO weather code; -1 unknown
    int16_t rain;  // percent; -1 unknown
};

struct Glance {
    int32_t shown_date;  // the local date on the panel (yyyymmdd); 0 when it shows none
    GlanceZone zone;
    GlanceDay days[env::kDays];  // the forecast kept; a day past its last has none
    uint16_t open;               // the pinned list's items not ticked off (text may hold fewer)...
    uint16_t total;              // ...and all of them
    uint8_t pin;                 // GlancePin
    uint8_t portrait;            // how Pip was held, for a wake that draws again
    uint8_t turned;
    uint8_t reserved;
    char title[64];  // the pinned entry's
    char text[604];  // a list's open items, one per line; or a note's body
};
static_assert(sizeof(Glance) == 760, "Glance has padding");
static_assert(std::is_trivially_copyable_v<Glance> && std::is_trivially_default_constructible_v<Glance>,
              "Glance lives in RTC memory");

// Fills `out` as Pip falls asleep at `now` (epoch seconds). `dated` is false
// when the clock or the time zone isn't known: then there's no date and no
// forecast, only the pin.
void fill_glance(Glance &out, bool dated, int64_t now, const state::Zone &zone, const env::Weather &weather,
                 const notes::Book *book, bool portrait, bool turned);
// Whether there's anything to show.
bool glance_shown(const Glance &glance);

// The local date at `at`, yyyymmdd.
int32_t glance_date(const Glance &glance, int64_t at);
// Whether the date on the panel will be out of date at `at`.
bool glance_due(const Glance &glance, int64_t at);
// The forecast for `date`, or nullptr when it isn't among those kept.
const GlanceDay *glance_day(const Glance &glance, int32_t date);
// "Partly cloudy, 50° / 39°", or "60% rain, 50° / 39°" when rain is likely.
void glance_forecast(const GlanceDay &day, char *out, size_t size);
// "Tuesday" and "December 22" for a yyyymmdd date.
const char *glance_weekday(int32_t date);
void glance_month_day(int32_t date, char *out, size_t size);

// When Pip fell asleep, for a later redraw: `since` as first drawn on the
// same day, "Tue 9:14 pm" within the week, then "Dec 22".
void glance_since(const Glance &glance, int64_t slept_at, int64_t now, const char *since, char *out, size_t size);

}  // namespace pip::ui
