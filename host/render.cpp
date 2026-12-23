// Renders the firmware's screens to PNG for design review.
// Usage: pip_render OUT_DIR
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "pip/books/book.h"
#include "pip/env/history.h"
#include "pip/env/weather.h"
#include "pip/focus/timer.h"
#include "pip/net/listen.h"
#include "pip/net/survey.h"
#include "pip/gfx/canvas.h"
#include "pip/gfx/gray_image.h"
#include "pip/input/event.h"
#include "pip/notes/notes.h"
#include "pip/pet/engine.h"
#include "pip/state/journal.h"
#include "pip/state/life.h"
#include "pip/state/pet_state.h"
#include "pip/voice/voice.h"
#include "pip/social/encounters.h"
#include "pip/sudoku/game.h"
#include "pip/gfx/picture.h"
#include "pip/ui/reader_fonts.h"
#include "pip/ui/screens.h"
#include "pip/ui/settings.h"
#include "pip/ui/life_screen.h"
#include "pip/ui/pip_art.h"
#include "pip/ui/shell.h"
#include "png.h"

namespace {

using pip::input::Button;
using pip::input::Event;
using pip::input::Kind;

constexpr int64_t kWallAtBoot = 1793811709;  // 2026-11-04 17:01:49 UTC

Event click(Button button)
{
    Event event;
    event.kind = Kind::ButtonClick;
    event.button = button;
    return event;
}

Event hold_up()
{
    Event event;
    event.kind = Kind::ButtonLong;
    event.button = Button::Up;
    return event;
}

Event tap(int x, int y)
{
    Event event;
    event.kind = Kind::Tap;
    event.x = x;
    event.y = y;
    return event;
}



// A real Open-Meteo reply for Berlin in Fahrenheit, fetched 2026-11-05.
const char kForecastBerlinF[] = R"JSON({"latitude":52.512604,"longitude":13.419517,"generationtime_ms":0.6071329116821289,"utc_offset_seconds":3600,"timezone":"Europe/Berlin","timezone_abbreviation":"GMT+1","elevation":38.0,"current_units":{"time":"iso8601","interval":"seconds","temperature_2m":"°F","relative_humidity_2m":"%","weather_code":"wmo code","wind_speed_10m":"mp/h"},"current":{"time":"2026-11-05T22:45","interval":900,"temperature_2m":39.8,"relative_humidity_2m":90,"weather_code":0,"wind_speed_10m":3.2},"daily_units":{"time":"iso8601","weather_code":"wmo code","temperature_2m_max":"°F","temperature_2m_min":"°F","precipitation_probability_max":"%"},"daily":{"time":["2026-11-05","2026-11-06","2026-11-07"],"weather_code":[2,45,3],"temperature_2m_max":[50.4,45.0,45.0],"temperature_2m_min":[39.0,34.5,34.7],"precipitation_probability_max":[0,0,0]}})JSON";

// A short story for the Reader's screens: book text (pip/books/text.h), with
// two chapters, italics, a verse and a rule.
std::string sample_book()
{
    const std::string heading(1, static_cast<char>(pip::books::text::kKindBase + 1));
    const std::string plain(1, static_cast<char>(pip::books::text::kKindBase + 7));
    const std::string verse(1, static_cast<char>(pip::books::text::kKindBase + 5));
    const std::string rule(1, static_cast<char>(pip::books::text::kKindBase + 9));
    const std::string page_break(1, static_cast<char>(pip::books::text::kKindBase + 8));
    std::string t;
    t += heading + "Chapter One\x0BThe Lighthouse\n";
    t += plain + "The lighthouse stood at the end of a long stone arm, and every evening its keeper climbed the "
                 "hundred and twelve steps to light the lamp. Nobody had told him that the light was no longer "
                 "needed, and nobody, he suspected, ever would.\n";
    t += "On the night the storm came in, a small creature knocked on the door at the bottom of the tower. "
         "It had two antennae, round eyes, and the look of someone who had walked a very long way.\n";
    t += "\u201cI saw your light,\u201d it said. \u201cI hope you don\u2019t mind. Everything else was "
         "\x01so\x02 dark.\u201d\n";
    t += "The keeper did not mind at all. He put the kettle on, found a blanket that had belonged to a cat, and "
         "listened while the rain went sideways past the windows\u2014first in sheets, then in whole "
         "rooms, and finally in what he would later describe as \x01" "furniture\x02.\n";
    t += verse + "\u00a0\u00a0Keep the lamp and keep the tea,\x0B\u00a0\u00a0keep a chair for company;\x0B"
                 "\u00a0\u00a0when the weather turns to stone,\x0B\u00a0\u00a0no one keeps a light alone.\n";
    t += plain + "They sat up until the storm had worn itself out. In the morning the sea was flat and silver, and "
                 "the creature was asleep in the blanket, one antenna twitching as if it were still listening to "
                 "the wind.\n";
    t += rule + "\n";
    for (int i = 0; i < 6; ++i) {
        t += plain + "Days went by in the easy way that days do when there is somebody to share them with. The "
                     "keeper taught the creature to trim a wick and to read the barometer; the creature taught "
                     "the keeper that biscuits could be dunked, and that a nap in the afternoon was not a "
                     "failure of character but a kind of weather of its own.\n";
    }
    t += page_break + "\n" + heading + "Chapter Two\x0BLetters\n";
    for (int i = 0; i < 12; ++i) {
        t += plain + "Every week a boat brought letters, and every week there were none for the lighthouse. The "
                     "creature found this unfair, so it began to write them itself: short notes about the colour "
                     "of the sea, the number of gulls, and whether the tea had been strong enough.\n";
    }
    return t;
}

// A made-up picture in four grays for the Images renders: a sky that darkens
// upwards, a sun, and hills, ordered-dithered as the phone page would send it.
// A made-up book cover in 256 grays: a shaded ground, a title band and an
// emblem, differing by seed.
pip::gfx::GrayImage sample_cover(int w, int h, int seed)
{
    pip::gfx::GrayImage image{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h)};
    const double base = 0.25 + 0.15 * (seed % 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            double value = base + 0.45 * (seed % 2 == 0 ? y : h - y) / h;
            if (y > h * 0.12 && y < h * 0.3) {
                value = seed % 3 == 0 ? 0.95 : 0.1;  // the title band
                if (y > h * 0.17 && y < h * 0.2 && x > w * 0.15 && x < w * 0.85) {
                    value = 1.0 - value;  // a line of "title"
                }
            }
            const double dx = x - w * 0.5;
            const double dy = y - h * (0.6 + 0.05 * (seed % 3));
            const double r = w * (0.18 + 0.04 * (seed % 3));
            if (dx * dx + dy * dy < r * r) {
                value = 0.08 + 0.85 * (dx * dx + dy * dy) / (r * r);
            }
            image.pixels[static_cast<size_t>(y) * w + x] =
                static_cast<uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255));
        }
    }
    return image;
}

// The library's books, with thumbnails for four of them (the text book and
// one other have none: plain covers).
std::vector<pip::ui::LibraryEntry> sample_shelf(const std::vector<pip::gfx::GrayImage> &covers)
{
    std::vector<pip::ui::LibraryEntry> shelf = {
        {"moby.epub", "Moby Dick; Or, The Whale", "Herman Melville", 24, false, {}},
        {"light.epub", "The Lighthouse Keeper's Visitor", "A. Friend", 61, false, {}},
        {"pride.epub", "Pride and Prejudice", "Jane Austen", -1, false, {}},
        {"alice.txt", "alice in wonderland", "", -1, false, {}},
        {"frank.epub", "Frankenstein; Or, The Modern Prometheus", "Mary Wollstonecraft Shelley", 100, false, {}},
        {"time.epub", "The Time Machine", "H. G. Wells", -1, false, {}},
    };
    const int with[] = {0, 1, 2, 4};
    for (size_t i = 0; i < covers.size() && i < 4; ++i) {
        shelf[static_cast<size_t>(with[i])].cover = pip::gfx::view_of(covers[i]);
    }
    return shelf;
}

std::vector<uint8_t> sample_picture(int w, int h)
{
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h / 4);
    pip::gfx::Canvas canvas(w, h, pixels.data());
    static constexpr int kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            double value = 0.35 + 0.6 * y / h;  // 0 black .. 1 white
            const double dx = x - w * 0.62;
            const double dy = y - h * 0.32;
            if (dx * dx + dy * dy < (w * 0.16) * (w * 0.16)) {
                value = 0.97;
            }
            const double hill = h * (0.72 + 0.06 * std::sin(x * 6.283 / w * 1.5));
            if (y > hill) {
                value = 0.18 + 0.1 * std::sin(x * 0.05) * std::sin(y * 0.04);
            }
            const double level = value * 3 + (kBayer[y % 4][x % 4] / 16.0 - 0.47);
            const int gray = static_cast<int>(std::lround(std::clamp(level, 0.0, 3.0)));
            canvas.set_pixel(x, y, static_cast<pip::gfx::Gray>(gray));
        }
    }
    return pixels;
}

pip::notes::Book sample_notes()
{
    namespace notes = pip::notes;
    notes::Book book;
    auto edit = [&](notes::Op op, uint32_t entry, const char *title, const char *text, uint32_t *created = nullptr) {
        notes::Edit e;
        e.op = op;
        e.entry = entry;
        e.title = title;
        if (text != nullptr) {
            e.text = text;
            e.has_text = true;
        }
        notes::apply(book, e, kWallAtBoot, created);
    };
    uint32_t id = 0;
    edit(notes::Op::AddNote, 0, "Weekend",
         "Ideas for the weekend: walk along the river, try the new bakery, and finally fix the bike's back brake.\n"
         "Call the library about the hold.\n\nTo pack: rain jacket, flask, the small notebook, spare batteries for "
         "the head torch, a map.");
    for (const char *title : {"Hardware store", "Birthday party", "Garden"}) {
        edit(notes::Op::AddList, 0, title, nullptr, &id);
        edit(notes::Op::AddItems, id, "", "one\ntwo\nthree");
    }
    edit(notes::Op::AddList, 0, "Books to read", nullptr, &id);
    edit(notes::Op::AddItems, id, "", "The Left Hand of Darkness\nPiranesi");
    for (const notes::Item &item : notes::find(book, id)->items) {
        notes::Edit tick;
        tick.op = notes::Op::SetItem;
        tick.entry = id;
        tick.item = item.id;
        tick.done = 1;
        notes::apply(book, tick, kWallAtBoot);
    }
    edit(notes::Op::AddList, 0, "Shopping", nullptr, &id);
    edit(notes::Op::AddItems, id, "",
         "Milk\nEggs (a dozen)\nRice\nOat biscuits\nCoffee beans, medium roast\nLemons\nBin bags");
    const notes::Entry *shopping = notes::find(book, id);
    for (int i : {1, 3}) {
        notes::Edit tick;
        tick.op = notes::Op::SetItem;
        tick.entry = id;
        tick.item = shopping->items[i].id;
        tick.done = 1;
        notes::apply(book, tick, kWallAtBoot);
    }
    return book;
}

}  // namespace


// A listening session for the Wi-Fi tool's Listen view: made-up names and counts.
pip::net::Listening sample_listening(bool running, int pinned)
{
    pip::net::Listening heard;
    heard.revision = 1;
    heard.running = running;
    heard.pinned = static_cast<uint8_t>(pinned);
    heard.seconds = running ? 130 : pip::net::kListenMaxS;
    heard.capped = !running;
    heard.frames = 52130;
    heard.networks = 14;
    heard.deauth = 42;
    heard.disassoc = 3;
    heard.eapol = 9;
    heard.handshakes = 2;
    heard.bursts = 1;
    heard.pwn_seen = 1;  // a Pwnagotchi recognised this session (Stage 2)
    const uint16_t rates[] = {0, 120, 4, 9, 0, 2, 340, 18, 0, 3, 7, 61};
    const uint16_t nets[] = {0, 4, 0, 1, 0, 0, 5, 1, 0, 0, 1, 2};
    for (int c = 1; c <= 11; ++c) {
        heard.rate[c] = rates[c];
        heard.networks_on[c] = nets[c];
    }
    heard.notable_count = 3;
    std::snprintf(heard.notable[0].ssid, sizeof(heard.notable[0].ssid), "Willow Lane");
    heard.notable[0].channel = 6;
    heard.notable[0].deauth = 40;
    heard.notable[0].most = 32;
    heard.notable[1].channel = 11;
    heard.notable[1].eapol = 5;
    heard.notable[1].handshakes = 2;
    std::snprintf(heard.notable[2].ssid, sizeof(heard.notable[2].ssid), "Corner Cafe Guest");
    heard.notable[2].channel = 1;
    heard.notable[2].deauth = 2;
    heard.notable[2].disassoc = 3;
    heard.notable[2].eapol = 4;
    return heard;
}

int main(int argc, char **argv)
{
    const std::string out_dir = argc > 1 ? argv[1] : ".";
    std::vector<uint8_t> frame(pip::gfx::kGrayFrameBytes);
    pip::gfx::Canvas canvas(pip::gfx::kScreenWidth, pip::gfx::kScreenHeight, frame.data());
    int failures = 0;

    // As the panel shows it: mono for screens, four grays for pictures (the sleep screen).
    std::vector<pip::gfx::GrayImage> covers;
    for (int seed = 0; seed < 4; ++seed) {
        const pip::gfx::GrayImage big = sample_cover(320, 480, seed);
        const pip::gfx::Size fit = pip::gfx::fit_size(big.width, big.height, pip::ui::ReaderScreen::kCoverW,
                                                      pip::ui::ReaderScreen::kCoverH);
        covers.push_back(pip::gfx::resample(pip::gfx::view_of(big), fit.w, fit.h));
    }
    auto save = [&](const char *name, bool picture = false) {
        const std::string path = out_dir + "/" + name + ".png";
        if (write_canvas_png(path, canvas, !picture)) {
            std::printf("wrote %s\n", path.c_str());
        } else {
            std::fprintf(stderr, "failed to write %s\n", path.c_str());
            ++failures;
        }
    };

    pip::state::PetState pet;
    pet.boots = 2;
    pet.last_seen = kWallAtBoot - 5 * 3600;
    pip::pet::Engine engine(pet);
    engine.wake(kWallAtBoot, 3);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.set_wall_clock(kWallAtBoot, true);
    shell.set_battery(82);
    pip::env::History history;
    pip::env::clear(history);
    shell.attach_history(history);
    pip::sudoku::Game sudoku;
    shell.attach_sudoku(sudoku);
    pip::state::LifeGame life;
    shell.attach_life(life);
    shell.attach_reader();
    pip::state::Journal journal;
    shell.attach_journal(journal);
    // A tap on a target's middle, as the landscape touch screen reports it
    // for the frame on screen.
    const auto tap_id = [&shell](int id, uint32_t at) {
        const int index = shell.targets().index_of(id);
        if (index < 0) {
            std::fprintf(stderr, "no target %d to tap\n", id);
            return;
        }
        const pip::gfx::Rect &r = shell.targets().at(index).rect;
        const int x = r.x + r.w / 2;
        const int y = r.y + r.h / 2;
        switch (shell.frame_turn()) {
        case pip::gfx::Turn::PortraitClockwise:
            shell.handle(tap(y, pip::gfx::kScreenHeight - 1 - x), at);
            break;
        case pip::gfx::Turn::PortraitCounter:
            shell.handle(tap(pip::gfx::kScreenWidth - 1 - y, x), at);
            break;
        default:
            shell.handle(tap(x, y), at);
            break;
        }
    };

    shell.render(canvas);
    save("companion");

    shell.handle(click(Button::Down), 1000);  // focus the first target
    shell.handle(click(Button::Down), 1100);  // ...then "Start focus"
    shell.render(canvas);
    save("companion_focus_ring");

    shell.handle(tap(190, 230), 2000);  // poke Pip
    shell.render(canvas);
    save("companion_tickled");

    shell.handle(tap(300, 440), 3000);  // Tools tab
    shell.render(canvas);
    save("tools");

    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolFocus, 4000);  // the Focus tile
    shell.render(canvas);
    save("focus_ready");

    shell.handle(tap(674, 330), 5000);  // Start
    shell.tick(9000);
    shell.render(canvas);
    save("focus_running");

    shell.handle(tap(100, 440), 10000);  // back to Companion while it runs
    shell.tick(10000);
    shell.render(canvas);
    save("companion_while_focusing");

    shell.tick(5000 + 25 * 60 * 1000);  // the session ends
    shell.handle(tap(494, 330), 5000 + 25 * 60 * 1000 + 100);
    shell.render(canvas);
    save("focus_done");

    shell.handle(tap(300, 440), 5000 + 25 * 60 * 1000 + 200);  // Tools
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolJournal, 5000 + 25 * 60 * 1000 + 250);  // the Journal tile
    shell.render(canvas);
    save("journal");

    // Settings: nothing saved yet, the setup hotspot, saved, and the Forget question.
    constexpr uint32_t kSettingsAt = 5000 + 25 * 60 * 1000 + 210;
    pip::ui::NetView net;
    net.revision = 1;
    net.ready = true;
    shell.set_net(net);
    shell.handle(tap(700, 440), kSettingsAt);
    shell.render(canvas);
    save("settings_new");

    net.revision = 2;
    net.activity = pip::ui::NetActivity::Setup;
    std::snprintf(net.hotspot, sizeof(net.hotspot), "Blip-ab3k");  // made up, as every value here
    std::snprintf(net.passphrase, sizeof(net.passphrase), "abcd-efgh-jkmn");
    std::snprintf(net.pin, sizeof(net.pin), "123456");
    std::snprintf(net.setup_line, sizeof(net.setup_line), "Waiting for your details on the page.");
    shell.set_net(net);
    shell.render(canvas);
    save("settings_setup");

    net.revision = 3;
    net.activity = pip::ui::NetActivity::Off;
    net.wifi_saved = true;
    net.key_set = true;
    std::snprintf(net.key_hint, sizeof(net.key_hint), "…wxyz");
    net.synced_at = kWallAtBoot;
    std::snprintf(net.result, sizeof(net.result), "Wi-Fi saved; clock synced.");
    shell.set_net(net);
    shell.render(canvas);
    save("settings_saved");

    pip::ui::AboutInfo about;
    about.firmware = "0.11.0";
    about.millivolts = 3951;
    about.card = true;
    shell.set_about(about);
    tap_id(pip::ui::kTargetNetworks, kSettingsAt + 10);
    shell.render(canvas);
    save("settings_networks_none");  // the Forget question is settings_networks_confirm
    tap_id(pip::ui::kTargetNetworksBack, kSettingsAt + 11);
    shell.render(canvas);
    tap_id(pip::ui::kTargetAboutPage, kSettingsAt + 12);
    shell.render(canvas);
    save("settings_about");
    tap_id(pip::ui::kTargetAboutBack, kSettingsAt + 13);
    shell.render(canvas);
    tap_id(pip::ui::kTargetNetworks, kSettingsAt + 14);
    shell.render(canvas);

    // Notes: empty, the phone page open, a full index, a list and a note.
    constexpr uint32_t kNotesAt = kSettingsAt + 100;
    pip::notes::Book book;
    shell.attach_notes(book);
    tap_id(pip::ui::kTargetNetworksBack, kNotesAt);  // Back from the networks
    shell.handle(tap(300, 440), kNotesAt + 1);  // Tools
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolNotes, kNotesAt + 2);  // the Notes tile
    shell.render(canvas);
    save("notes_empty");

    net.revision = 4;
    net.activity = pip::ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    book = sample_notes();
    shell.notes_updated();
    shell.render(canvas);
    save("notes_phone");

    net.revision = 5;
    net.activity = pip::ui::NetActivity::Off;
    net.address[0] = '\0';
    shell.set_net(net);
    shell.render(canvas);
    save("notes_index");

    shell.handle(tap(400, 144), kNotesAt + 3);  // the newest list
    shell.render(canvas);
    save("notes_list");

    shell.handle(tap(100, 26), kNotesAt + 4);  // ← Notes
    shell.render(canvas);
    shell.handle(tap(518, 84), kNotesAt + 5);  // page down
    shell.render(canvas);
    shell.handle(tap(400, 144), kNotesAt + 6);  // the note
    shell.render(canvas);
    save("notes_note");

    // Environment: no place yet, then the weather (Berlin, in Fahrenheit), then
    // the phone page open to change the place.
    constexpr uint32_t kEnvAt = kNotesAt + 100;
    net.revision = 6;
    net.wifi_saved = true;
    shell.set_net(net);
    shell.handle(tap(100, 26), kEnvAt);  // ← Notes
    shell.render(canvas);
    shell.handle(tap(100, 26), kEnvAt);  // ← Tools
    shell.render(canvas);
    save("tools_phase3");
    pip::env::Indoor indoor;
    indoor.valid = true;
    indoor.celsius = 21.4f;
    indoor.humidity = 48;
    shell.set_indoor(indoor);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolEnvironment, kEnvAt + 1);  // the Environment tile
    shell.render(canvas);
    save("env_no_place");

    net.revision = 7;
    net.fahrenheit = true;
    std::snprintf(net.place, sizeof(net.place), "Berlin, State of Berlin, Germany");
    shell.set_net(net);
    pip::env::Weather weather;
    pip::env::parse_forecast(kForecastBerlinF, pip::env::Units::Fahrenheit, kWallAtBoot - 3 * 3600, weather);
    shell.set_weather(weather);
    shell.render(canvas);
    save("env_weather");

    net.revision = 8;
    net.activity = pip::ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    shell.render(canvas);
    save("env_phone");

    // The past day, with the time zone set from the phone (New York, 12-hour
    // clock): empty, then a made-up day with a gap where no reading was taken.
    net.revision = 9;
    net.activity = pip::ui::NetActivity::Off;
    net.address[0] = '\0';
    std::snprintf(net.zone_name, sizeof(net.zone_name), "America/New_York");
    std::snprintf(net.zone_rule, sizeof(net.zone_rule), "STD+5DST+4,M3.2.0/2,M11.1.0/2");
    net.twelve_hour = true;
    shell.set_net(net);
    shell.handle(tap(316, 84), kEnvAt + 2);  // Past day
    shell.render(canvas);
    save("env_history_empty");
    const int64_t env_now = kWallAtBoot + (kEnvAt + 2) / 1000;
    for (int i = 47; i >= 0; --i) {
        if (i >= 30 && i <= 32) {
            continue;
        }
        const int64_t t = env_now - i * 1800;
        const double phase = static_cast<double>((t - 5 * 3600) % 86400) / 86400 * 2 * M_PI;  // local day
        indoor.celsius = static_cast<float>(20.6 - 1.4 * std::cos(phase - M_PI / 2));  // coolest at 6 am
        indoor.humidity = static_cast<float>(45 + 6 * std::cos(phase - M_PI / 2));
        pip::env::record(history, t, indoor);
    }
    shell.history_updated();
    shell.render(canvas);
    save("env_history");

    // Settings with the zone set, then opening the phone page from there.
    constexpr uint32_t kZoneAt = kEnvAt + 100;
    shell.handle(tap(700, 440), kZoneAt);  // the Settings tab
    shell.render(canvas);
    save("settings_zone");
    tap_id(pip::ui::kTargetClockPage, kZoneAt + 1);
    shell.render(canvas);
    save("settings_clock");
    tap_id(pip::ui::kTargetZoneChange, kZoneAt + 1);  // Change: the Phone page, joining
    shell.render(canvas);
    save("settings_phone_joining");
    net.revision = 10;
    net.activity = pip::ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    shell.render(canvas);
    save("settings_phone");
    net.revision = 12;
    net.update_percent = 45;
    std::snprintf(net.update_version, sizeof(net.update_version), "b2d9001");
    shell.set_net(net);
    shell.render(canvas);
    save("update_progress");
    net.revision = 13;
    net.update_percent = -1;
    net.activity = pip::ui::NetActivity::Off;
    std::snprintf(net.networks[0], sizeof(net.networks[0]), "Willow Lane");  // made-up names throughout
    std::snprintf(net.networks[2], sizeof(net.networks[2]), "Sam's phone");
    shell.set_net(net);
    shell.render(canvas);
    save("settings_phone_off");
    tap_id(pip::ui::kTargetPhoneBack, kZoneAt + 2);  // back to the Clock page
    shell.render(canvas);
    tap_id(pip::ui::kTargetClockBack, kZoneAt + 2);
    shell.render(canvas);
    save("settings_list");
    tap_id(pip::ui::kTargetNetworks, kZoneAt + 2);
    shell.render(canvas);
    save("settings_networks");
    tap_id(pip::ui::kTargetNetworkForget + 2, kZoneAt + 3);  // Forget the second
    shell.render(canvas);
    save("settings_networks_confirm");
    tap_id(pip::ui::kTargetForgetCancel, kZoneAt + 4);
    shell.render(canvas);
    tap_id(pip::ui::kTargetNetworksBack, kZoneAt + 5);
    shell.render(canvas);

    // The Wi-Fi tool: a scan with some networks new to Pip, then the connection check.
    shell.handle(tap(300, 440), kZoneAt + 6);  // Tools
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolWifi, kZoneAt + 7);  // the Wi-Fi tile
    shell.take_net_request();
    pip::net::Survey survey;
    survey.revision = 1;
    survey.ok = true;
    const char *names[] = {"Willow Lane", "Bluebird-5G", "", "Corner Cafe Guest", "HP-Print-3F-LaserJet", "neighbours",
                           "Sam's phone", "TPLINK_8F21"};
    const pip::net::Security kinds[] = {pip::net::Security::Wpa2Wpa3, pip::net::Security::Wpa2, pip::net::Security::Wpa2,
                                        pip::net::Security::Open,     pip::net::Security::Wpa2, pip::net::Security::Wpa3,
                                        pip::net::Security::Wpa2,     pip::net::Security::Wpa};
    bool fresh[pip::net::kSurveyMax] = {};
    survey.found = survey.count = 8;
    for (int i = 0; i < survey.count; ++i) {
        std::snprintf(survey.networks[i].ssid, sizeof(survey.networks[i].ssid), "%s", names[i]);
        survey.networks[i].channel = static_cast<uint8_t>(i * 5 % 11 + 1);
        survey.networks[i].rssi = static_cast<int8_t>(-42 - i * 6);
        survey.networks[i].security = kinds[i];
        fresh[i] = i == 3 || i == 4;
    }
    shell.set_survey(survey, fresh, 2, kWallAtBoot, kZoneAt + 8);
    shell.render(canvas);
    save("wifi_nearby");
    shell.handle(tap(260, 85), kZoneAt + 9);  // Connection
    pip::net::Diagnosis check;
    check.revision = 1;
    const pip::net::Outcome outcomes[] = {pip::net::Outcome::Passed, pip::net::Outcome::Passed, pip::net::Outcome::Passed,
                                          pip::net::Outcome::Warning, pip::net::Outcome::Passed, pip::net::Outcome::Passed};
    const char *details[] = {"Willow Lane in 2.3 s, channel 6, -54 dBm (excellent).",
                             "192.168.1.23, router 192.168.1.1, DNS 192.168.1.1.",
                             "Names resolve, in 38 ms.",
                             "The router doesn't answer pings. Some never do.",
                             "The internet (1.1.1.1) answers in 21 ms.",
                             "No sign-in page in the way."};
    for (int i = 0; i < pip::net::Diagnosis::kSteps; ++i) {
        check.outcomes[i] = outcomes[i];
        std::snprintf(check.details[i], sizeof(check.details[i]), "%s", details[i]);
    }
    for (int i = 0; i < 22; ++i) {
        check.signal[i] = static_cast<int8_t>(-52 - (i * 7) % 9);
    }
    check.signal_count = 22;
    check.running = true;
    net.revision = 14;
    net.activity = pip::ui::NetActivity::Checking;
    shell.set_net(net);
    shell.set_diagnosis(check);
    shell.render(canvas);
    save("wifi_connection");
    net.revision = 15;
    net.activity = pip::ui::NetActivity::Off;
    shell.set_net(net);
    shell.handle(tap(407, 85), kZoneAt + 9);  // Listen
    shell.render(canvas);
    save("wifi_listen_first");
    net.revision = 16;
    net.activity = pip::ui::NetActivity::Listening;
    shell.set_net(net);
    shell.set_listening(sample_listening(true, 6), kZoneAt + 9);
    shell.render(canvas);
    save("wifi_listen");
    pip::net::Listening capturing = sample_listening(true, 6);
    capturing.revision = 3;
    capturing.capturing = true;
    capturing.capture_filter = pip::net::CaptureFilter::Management;
    capturing.capture_channel = 6;
    capturing.capture_records = 4821;
    capturing.capture_bytes = 1536u * 1024;
    capturing.capture_files = 1;
    shell.set_listening(capturing, kZoneAt + 11);
    shell.render(canvas);
    save("wifi_listen_capturing");
    pip::net::Listening ended = sample_listening(false, 0);
    ended.revision = 2;
    shell.set_listening(ended, kZoneAt + 9);
    net.revision = 17;
    net.activity = pip::ui::NetActivity::Checking;
    shell.set_net(net);
    shell.render(canvas);
    save("wifi_listen_ended");  // another job on the radio: no Listen again
    shell.handle(tap(260, 85), kZoneAt + 9);  // back to Connection, as it was
    net.revision = 15;
    net.activity = pip::ui::NetActivity::Off;
    shell.set_net(net);
    shell.handle(tap(100, 26), kZoneAt + 10);  // ← Tools
    shell.render(canvas);

    // Nearby tool (Stage 1 companions, plan §4.2).
    static pip::social::Encounters nearby_met;
    nearby_met.clear();
    nearby_met.note(pip::social::PeerKind::Pip, 0x7ac9000000000000ULL, "", -52, kWallAtBoot - 180);
    nearby_met.note(pip::social::PeerKind::Pip, 0x11a2000000000000ULL, "", -73, kWallAtBoot - 5400);
    nearby_met.set_mutual(pip::social::PeerKind::Pip, 0x7ac9000000000000ULL, pip::social::Mutual::Yes);
    nearby_met.note(pip::social::PeerKind::Pwnagotchi, 0xC0FFEE0000000000ULL, "pwny<3", -64, kWallAtBoot - 900);
    shell.attach_social(nearby_met);
    shell.set_social(0x3f9a000000000000ULL, true, false, 0);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolNearby, kZoneAt + 20);  // the Nearby tile
    shell.render(canvas);
    save("nearby");
    tap_id(pip::ui::kTargetNearbyReset, kZoneAt + 20);
    shell.render(canvas);
    save("nearby_confirm");
    tap_id(pip::ui::kTargetNearbyResetNo, kZoneAt + 20);
    shell.render(canvas);
    shell.set_social(0x3f9a000000000000ULL, true, true, 1);  // looking around
    shell.render(canvas);
    save("nearby_looking");
    shell.handle(tap(100, 26), kZoneAt + 21);  // ← Tools
    shell.render(canvas);

    // Voice notes: holding OK on Companion, then the list in Notes.
    constexpr uint32_t kVoiceAt = kZoneAt + 100;
    shell.handle(tap(100, 440), kVoiceAt);  // Companion
    shell.render(canvas);
    pip::input::Event hold;
    hold.kind = pip::input::Kind::ButtonLong;
    hold.button = Button::Ok;
    shell.handle(hold, kVoiceAt + 1);
    shell.take_voice_request();
    shell.voice_started(kVoiceAt + 2);
    shell.render(canvas);
    save("voice_recording");
    pip::input::Event release = hold;
    release.kind = pip::input::Kind::ButtonUp;
    shell.handle(release, kVoiceAt + 3);
    shell.take_voice_request();
    shell.voice_stopped(true, "Saved a 12-second voice note.", kVoiceAt + 4);
    std::vector<pip::voice::Note> voices;
    const int64_t voice_now = kWallAtBoot + kVoiceAt / 1000;
    const char *texts[] = {"Add milk, eggs, and bread to the shopping list.",
                           "Call the dentist about moving Tuesday's appointment to the afternoon, and ask whether "
                           "they have anything before ten. Also check the insurance card is the new one.",
                           nullptr, nullptr};
    for (int i = 0; i < 4; ++i) {
        const int64_t at = voice_now - i * 5 * 3600;
        pip::voice::Note note;
        note.name = pip::voice::file_name(at, 0);
        note.created_at = at;
        note.duration_ms = 12000u + i * 17000u;
        note.has_text = texts[i] != nullptr;
        note.text = texts[i] != nullptr ? texts[i] : "";
        note.noted = i == 1;
        voices.push_back(note);
    }
    // A transcription bridge is set (a made-up address, as every value here).
    std::snprintf(net.voice_service, sizeof(net.voice_service), "192.168.1.10:8178");
    std::snprintf(net.key_hint, sizeof(net.key_hint), "…pqrs");
    net.key_set = true;
    ++net.revision;
    shell.set_net(net);
    shell.set_voice_notes(voices, true);
    shell.render(canvas);
    save("voice_saved");
    shell.handle(tap(300, 440), kVoiceAt + 5);  // Tools
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolNotes, kVoiceAt + 6);  // Notes
    shell.render(canvas);
    save("notes_with_voice");
    shell.handle(tap(250, 84), kVoiceAt + 7);  // Voice (4)
    shell.render(canvas);
    save("voice_notes");
    shell.handle(tap(200, 173), kVoiceAt + 8);  // read the first: it asks for items on Shopping
    shell.render(canvas);
    shell.handle(tap(168, 240), kVoiceAt + 8);  // untick eggs
    shell.render(canvas);
    save("voice_note_open");
    shell.handle(tap(134, 354), kVoiceAt + 8);  // Add 2 items
    shell.take_voice_request();
    // As main answers: the note says where its items went, with Undo.
    voices[0].added_to = "Shopping";
    shell.voice_added(true, "Added 2 items to Shopping.", true, kVoiceAt + 8);
    shell.set_voice_notes(voices, true);
    shell.render(canvas);
    save("voice_note_added");
    shell.handle(tap(100, 26), kVoiceAt + 9);  // ← Voice notes
    shell.render(canvas);
    shell.handle(tap(200, 219), kVoiceAt + 10);  // the second, saved in Notes already
    shell.render(canvas);
    save("voice_note_noted");
    shell.handle(tap(100, 26), kVoiceAt + 11);
    shell.render(canvas);
    shell.handle(tap(200, 265), kVoiceAt + 12);  // the third, waiting
    shell.render(canvas);
    save("voice_note_waiting");
    shell.handle(tap(100, 26), kVoiceAt + 13);
    shell.render(canvas);
    shell.handle(tap(716, 174), kVoiceAt + 14);  // Delete the first
    shell.render(canvas);
    save("voice_confirm");
    shell.handle(tap(340, 270), kVoiceAt + 15);  // Keep
    shell.handle(tap(100, 26), kVoiceAt + 16);  // ← Notes
    shell.render(canvas);
    shell.handle(tap(100, 26), kVoiceAt + 17);  // ← Tools
    shell.render(canvas);

    // The Journal's timeline over a few days.
    const int64_t day = 24 * 3600;
    const int64_t at = kWallAtBoot + kVoiceAt / 1000;
    pet.hatched_at = at - 3 * day;
    pip::state::add_event(journal, {at - 3 * day, pip::state::EventKind::Hatched, 0, 0});
    pip::state::add_event(journal, {at - 2 * day + 3600, pip::state::EventKind::NetworksMet, 4, 0});
    pip::state::add_event(journal, {at - day - 5 * 3600, pip::state::EventKind::FocusDone, 25, 0});
    pip::state::add_event(journal, {at - day - 4 * 3600, pip::state::EventKind::SudokuSolved, 0, 9});
    pip::state::add_event(journal, {at - 3 * 3600, pip::state::EventKind::FocusDone, 25, 0});
    pip::state::add_event(journal, {at - 2 * 3600, pip::state::EventKind::VoiceNote, 12, 0});
    pip::state::add_event(journal, {at - 1800, pip::state::EventKind::SudokuSolved, 1, 14});
    shell.journal_updated();
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolJournal, kVoiceAt + 12);  // the Journal tile
    shell.render(canvas);
    save("journal_timeline");

    // Sudoku: the levels, a medium board with a selection, pencil marks and a
    // wrong digit, asking before a new puzzle, then solved.
    constexpr uint32_t kSudokuAt = kZoneAt + 100;
    net.revision = 11;
    net.activity = pip::ui::NetActivity::Off;
    shell.set_net(net);
    shell.handle(tap(300, 440), kSudokuAt);  // Tools
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolSudoku, kSudokuAt + 1);  // the Sudoku tile
    shell.render(canvas);
    save("sudoku_levels");
    shell.handle(tap(560, 197), kSudokuAt + 2);  // Medium
    shell.render(canvas);
    int open[3] = {-1, -1, -1};
    for (int cell = 0, n = 0; cell < pip::sudoku::kCells && n < 3; ++cell) {
        if (sudoku.givens[cell] == 0) {
            open[n++] = cell;
        }
    }
    pip::sudoku::Move move;
    pip::sudoku::set_digit(sudoku, open[0], sudoku.solution[open[0]], move);
    pip::sudoku::toggle_mark(sudoku, open[1], 2, move);
    pip::sudoku::toggle_mark(sudoku, open[1], 5, move);
    pip::sudoku::toggle_mark(sudoku, open[1], 9, move);
    for (int cell = 0; cell < 9; ++cell) {  // a digit the first row already has, so it shows as a conflict
        if (sudoku.givens[cell] != 0 && open[2] / 9 == 0) {
            pip::sudoku::set_digit(sudoku, open[2], sudoku.givens[cell], move);
            break;
        }
    }
    shell.handle(tap(15 + open[0] % 9 * 50 + 25, 15 + open[0] / 9 * 50 + 25), kSudokuAt + 3);
    shell.render(canvas);
    save("sudoku_board");
    shell.handle(tap(535, 356), kSudokuAt + 4);  // Pencil
    shell.render(canvas);
    save("sudoku_pencil");
    shell.handle(tap(586, 424), kSudokuAt + 5);  // New puzzle
    shell.render(canvas);
    save("sudoku_confirm_new");
    shell.handle(tap(637, 326), kSudokuAt + 6);  // Keep playing
    sudoku.entries = {};
    sudoku.played_s = 11 * 60;
    int last = -1;
    for (int cell = 0; cell < pip::sudoku::kCells; ++cell) {
        if (sudoku.givens[cell] == 0) {
            if (last >= 0) {
                pip::sudoku::set_digit(sudoku, last, sudoku.solution[last], move);
            }
            last = cell;
        }
    }
    shell.render(canvas);
    shell.handle(tap(535, 356), kSudokuAt + 7);  // Pencil off
    shell.handle(tap(15 + last % 9 * 50 + 25, 15 + last / 9 * 50 + 25), kSudokuAt + 8);
    shell.handle(tap(488 + (sudoku.solution[last] - 1) % 3 * 102 + 47, 78 + (sudoku.solution[last] - 1) / 3 * 82 + 37),
                 kSudokuAt + 9);
    shell.render(canvas);
    save("sudoku_solved");
    shell.handle(tap(739, 436), kSudokuAt + 10);  // Back
    shell.render(canvas);

    // The life counter: the setup, then games for four, three and two, and the menu.
    constexpr uint32_t kLifeAt = kSudokuAt + 100;
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolLife, kLifeAt);  // the Life counter tile
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifePlayers + 2, kLifeAt + 1);  // 4 players
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeStart + 2, kLifeAt + 2);  // 40 life
    shell.render(canvas);
    save("life_setup");
    tap_id(pip::ui::kTargetLifeBegin, kLifeAt + 3);  // Start
    shell.render(canvas);
    for (int i = 0; i < 6; ++i) {
        shell.handle(tap(100, 400), kLifeAt + 10 + i);  // player 1 takes 6
    }
    pip::input::Event held;
    held.kind = pip::input::Kind::LongTouch;
    held.x = 100;  // player 4, upside down: our left is their +
    held.y = 100;
    shell.handle(held, kLifeAt + 20);
    shell.handle(tap(700, 100), kLifeAt + 21);  // player 3 loses 2
    shell.handle(tap(700, 100), kLifeAt + 22);
    shell.render(canvas);
    save("life_four");
    tap_id(pip::ui::kTargetLifeMenu, kLifeAt + 30);  // Menu
    shell.render(canvas);
    save("life_menu");
    tap_id(pip::ui::kTargetLifeNew, kLifeAt + 31);  // New game
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifePlayers + 1, kLifeAt + 32);  // 3 players
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeStart + 0, kLifeAt + 33);  // 20 life
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeBegin, kLifeAt + 34);  // Start a new game
    shell.render(canvas);
    shell.handle(tap(600, 100), kLifeAt + 35);  // the top player takes 1
    shell.handle(tap(300, 400), kLifeAt + 36);  // player 1 gains 1
    shell.render(canvas);
    save("life_three");
    tap_id(pip::ui::kTargetLifeMenu, kLifeAt + 40);  // Menu, New game, 2 players, Start
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeNew, kLifeAt + 41);
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifePlayers + 0, kLifeAt + 42);
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeBegin, kLifeAt + 43);
    shell.render(canvas);
    for (int i = 0; i < 3; ++i) {
        shell.handle(tap(100, 100), kLifeAt + 44 + i);  // the top player gains 3
    }
    shell.render(canvas);
    save("life_two");
    shell.tick(kLifeAt + 44 + pip::ui::LifeScreen::kRecentMs + 10);  // the running change fades
    shell.render(canvas);
    save("life_two_settled");
    tap_id(pip::ui::kTargetLifeMenu, kLifeAt + 5000);  // Menu, Leave
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeLeave, kLifeAt + 5001);
    shell.render(canvas);

    // The Reader: the library's states, Pip at work, then a book's page, menu
    // and chapters, which the panel shows turned a quarter.
    constexpr uint32_t kReaderAt = kLifeAt + 6000;
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolReader, kReaderAt);  // the Reader tile
    shell.take_reader_request();
    shell.render(canvas);
    save("reader_looking");
    pip::ui::ReaderScreen &reader = *shell.reader();
    reader.set_shelf(pip::ui::ReaderScreen::Shelf::NoCard, {});
    shell.reader_updated();
    shell.render(canvas);
    save("reader_no_card");
    reader.set_shelf(pip::ui::ReaderScreen::Shelf::Empty, {});
    shell.reader_updated();
    shell.render(canvas);
    save("reader_empty");
    reader.set_shelf(pip::ui::ReaderScreen::Shelf::Ready, sample_shelf(covers));
    shell.reader_updated();
    shell.render(canvas);
    save("reader_library");
    reader.set_busy("Getting ready...", "Turning \"Pride and Prejudice\" into pages I can read. This happens once "
                                        "for each book.");
    shell.reader_updated();
    shell.render(canvas);
    save("reader_busy");

    const std::string story = sample_book();
    pip::books::MemorySource story_source(story);
    pip::books::BookMeta story_meta;
    story_meta.title = "The Lighthouse Keeper's Visitor";
    story_meta.author = "A. Friend";
    story_meta.text_size = static_cast<uint32_t>(story.size());
    story_meta.chapters = {{"Chapter One The Lighthouse", 0, 0},
                           {"Chapter Two Letters", static_cast<uint32_t>(story.find("Chapter Two") - 1), 0}};
    pip::books::OpenBook story_book(story_source, story_meta, pip::ui::reader_spec(reader.text_size()));
    story_book.set_pages(pip::books::paginate(story_book.window(), story_book.layout()));
    reader.set_shelf(pip::ui::ReaderScreen::Shelf::Ready, {{"light.epub", "The Lighthouse Keeper's Visitor", "", 0, false}});
    reader.opened(&story_book);
    shell.reader_updated();
    shell.render(canvas);
    save("reader_page");
    shell.handle(click(Button::Down), kReaderAt + 10);  // the next page
    shell.render(canvas);
    save("reader_page_2");
    shell.handle(click(Button::Ok), kReaderAt + 20);  // the menu
    shell.render(canvas);
    save("reader_menu");
    shell.handle(tap(330 + 32, 479 - 240), kReaderAt + 30);  // Chapters
    shell.render(canvas);
    save("reader_chapters");
    shell.handle(click(Button::Up), kReaderAt + 40);  // the focus ring, for button users
    shell.render(canvas);
    save("reader_chapters_ring");
    pip::input::Event back;
    back.kind = Kind::ButtonLong;
    back.button = Button::Up;
    shell.handle(back, kReaderAt + 50);  // back to the menu
    shell.render(canvas);
    shell.handle(tap(490 + 32, 479 - 240), kReaderAt + 60);  // Turn the screen around
    shell.render(canvas);
    shell.handle(tap(799 - (250 + 32), 130), kReaderAt + 70);  // Back to book (the left half)
    shell.render(canvas);
    save("reader_page_turned");
    shell.handle(back, kReaderAt + 80);  // the library
    shell.render(canvas);
    save("reader_library_after");
    shell.take_reader_request();
    reader.closed();
    shell.handle(back, kReaderAt + 90);  // Tools
    shell.render(canvas);

    shell.render_sleep(canvas, 5000 + 25 * 60 * 1000 + 300);
    save("sleep", true);

    timer.finish();
    timer.start_work(kWallAtBoot + 2000);  // a session with 12 minutes left at the moment of sleep
    shell.render_sleep(canvas, (2000 + 13 * 60) * 1000);
    save("sleep_focusing", true);

    // Held upright (plan §3.16): the screens with portrait layouts, at 480×800.
    // A tap on a target's middle, as the landscape touch screen reports it
    // for the frame on screen. (The Reader was turned around above, so
    // portrait starts counter-clockwise to match.)
    constexpr uint32_t kPortraitAt = (2000 + 14 * 60) * 1000;
    timer.stop();
    shell.render(canvas);  // the Settings tab, where the screen is chosen
    tap_id(pip::ui::kTargetTabBase + 2, kPortraitAt);
    shell.render(canvas);
    tap_id(pip::ui::kTargetScreen, kPortraitAt + 1);
    shell.render(canvas);
    save("screen_landscape");
    tap_id(pip::ui::kTargetScreenPortrait, kPortraitAt + 2);
    shell.render(canvas);
    save("portrait_screen");
    tap_id(pip::ui::kTargetScreenBack, kPortraitAt + 3);
    shell.render(canvas);
    save("portrait_settings");
    tap_id(pip::ui::kTargetNetworks, kPortraitAt + 4);
    shell.render(canvas);
    save("portrait_networks");
    // The list's other pages, upright: Clock, the Phone page (off, then open)
    // and About.
    tap_id(pip::ui::kTargetNetworksBack, kPortraitAt + 4);
    shell.render(canvas);
    tap_id(pip::ui::kTargetClockPage, kPortraitAt + 4);
    shell.render(canvas);
    save("portrait_clock");
    tap_id(pip::ui::kTargetClockBack, kPortraitAt + 4);
    shell.render(canvas);
    tap_id(pip::ui::kTargetAboutPage, kPortraitAt + 4);
    shell.render(canvas);
    save("portrait_about");
    tap_id(pip::ui::kTargetAboutBack, kPortraitAt + 4);
    shell.render(canvas);
    tap_id(pip::ui::kTargetPhonePage, kPortraitAt + 4);
    shell.render(canvas);
    save("portrait_phone_off");
    {
        const pip::ui::NetView before = net;
        net.revision = 900;
        net.activity = pip::ui::NetActivity::Portal;
        std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
        std::snprintf(net.pin, sizeof(net.pin), "482916");
        shell.set_net(net);
        shell.render(canvas);
        save("portrait_phone");
        tap_id(pip::ui::kTargetTabBase + 0, kPortraitAt + 4);  // Companion, with the page's pill
        shell.render(canvas);
        save("portrait_companion_phone_pill");
        net = before;
        net.revision = 901;
        shell.set_net(net);
        shell.render(canvas);
        tap_id(pip::ui::kTargetTabBase + 2, kPortraitAt + 4);
        shell.render(canvas);
    }
    tap_id(pip::ui::kTargetTabBase + 0, kPortraitAt + 5);
    shell.render(canvas);
    save("portrait_companion");
    tap_id(pip::ui::kTargetTabBase + 1, kPortraitAt + 6);
    shell.render(canvas);
    save("portrait_tools");
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolJournal, kPortraitAt + 7);  // the Journal tile
    shell.render(canvas);
    save("portrait_journal");
    shell.render_message(canvas, pip::ui::Expression::Happy, "Updated!",
                         "Restarting into the new firmware. If it doesn't start properly, I'll come back as I am now.");
    save("portrait_message");
    shell.render_sleep(canvas, kPortraitAt + 8);
    save("portrait_sleep", true);
    timer.start_work(kWallAtBoot + kPortraitAt / 1000);
    shell.render_sleep(canvas, kPortraitAt + 9 * 60 * 1000);
    save("portrait_sleep_focusing", true);

    // The tools held upright (plan §3.16, part 2).
    constexpr uint32_t kToolsAt = kPortraitAt + 10 * 60 * 1000;
    timer.stop();
    shell.render(canvas);
    tap_id(pip::ui::kTargetTabBase + 1, kToolsAt);
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolFocus, kToolsAt + 1);
    shell.render(canvas);
    save("portrait_focus");
    tap_id(pip::ui::kTargetFocusStart, kToolsAt + 2);
    shell.tick(kToolsAt + 3 * 60 * 1000);
    shell.render(canvas);
    save("portrait_focus_running");
    tap_id(pip::ui::kTargetFocusStop, kToolsAt + 3 * 60 * 1000 + 1);
    shell.handle(hold_up(), kToolsAt + 3 * 60 * 1000 + 2);
    shell.render(canvas);
    constexpr uint32_t kNotesPortraitAt = kToolsAt + 4 * 60 * 1000;
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolNotes, kNotesPortraitAt);
    shell.render(canvas);
    save("portrait_notes");
    tap_id(pip::ui::kTargetNotesRowBase + 0, kNotesPortraitAt + 1);
    shell.render(canvas);
    save("portrait_notes_list");
    shell.handle(hold_up(), kNotesPortraitAt + 2);
    shell.render(canvas);
    tap_id(pip::ui::kTargetNotesRowBase + 5, kNotesPortraitAt + 3);  // the note, oldest of the six
    shell.render(canvas);
    save("portrait_notes_note");
    shell.handle(hold_up(), kNotesPortraitAt + 4);
    shell.render(canvas);
    tap_id(pip::ui::kTargetNotesVoice, kNotesPortraitAt + 5);
    shell.render(canvas);
    save("portrait_voice");
    tap_id(pip::ui::kTargetVoiceOpen + 0, kNotesPortraitAt + 6);
    shell.render(canvas);
    save("portrait_voice_open");
    shell.handle(hold_up(), kNotesPortraitAt + 7);  // the list
    shell.handle(hold_up(), kNotesPortraitAt + 8);  // Notes
    shell.handle(hold_up(), kNotesPortraitAt + 9);  // the grid
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolEnvironment, kNotesPortraitAt + 10);
    shell.render(canvas);
    save("portrait_environment");
    tap_id(pip::ui::kTargetEnvHistory, kNotesPortraitAt + 11);
    shell.render(canvas);
    save("portrait_environment_history");
    shell.handle(hold_up(), kNotesPortraitAt + 12);
    shell.handle(hold_up(), kNotesPortraitAt + 13);
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolWifi, kNotesPortraitAt + 14);
    shell.take_net_request();
    shell.render(canvas);
    tap_id(pip::ui::kTargetWifiNearby, kNotesPortraitAt + 14);  // it opens where it was left: the check
    shell.render(canvas);
    save("portrait_wifi");
    tap_id(pip::ui::kTargetWifiConnection, kNotesPortraitAt + 15);
    shell.render(canvas);
    save("portrait_wifi_check");
    tap_id(pip::ui::kTargetWifiListen, kNotesPortraitAt + 15);
    {
        pip::net::Listening heard = sample_listening(true, 6);
        heard.revision = 10;
        pip::ui::NetView listening_net = net;
        listening_net.revision = net.revision + 100;
        listening_net.activity = pip::ui::NetActivity::Listening;
        shell.set_net(listening_net);
        shell.set_listening(heard, kNotesPortraitAt + 15);
        shell.render(canvas);
        save("portrait_wifi_listen");
        pip::net::Listening cap = heard;
        cap.revision = 11;
        cap.capturing = true;
        cap.capture_filter = pip::net::CaptureFilter::OneNetwork;
        cap.capture_channel = 6;
        cap.capture_records = 12840;
        cap.capture_bytes = 3u * 1024 * 1024 + 400 * 1024;
        cap.capture_files = 2;
        shell.set_listening(cap, kNotesPortraitAt + 16);
        shell.render(canvas);
        save("portrait_wifi_listen_capturing");
        heard.revision = 12;
        heard.capture_failure = pip::net::CaptureFailure::Card;
        shell.set_listening(heard, kNotesPortraitAt + 17);
        shell.render(canvas);
        save("portrait_wifi_listen_no_capture");
        heard.revision = 14;
        heard.capture_failure = pip::net::CaptureFailure::Full;
        shell.set_listening(heard, kNotesPortraitAt + 17);
        shell.render(canvas);
        save("portrait_wifi_listen_capture_ended");
        heard.revision = 15;
        heard.capture_failure = pip::net::CaptureFailure::None;
        shell.set_listening(heard, kNotesPortraitAt + 17);
        shell.render(canvas);
        listening_net.revision += 1;
        listening_net.activity = pip::ui::NetActivity::Off;
        shell.set_net(listening_net);
        heard.revision += 1;
        heard.running = false;
        heard.capped = true;
        heard.seconds = pip::net::kListenMaxS;
        shell.set_listening(heard, kNotesPortraitAt + 15);
        shell.render(canvas);
        save("portrait_wifi_listen_ended");
    }
    tap_id(pip::ui::kTargetWifiConnection, kNotesPortraitAt + 15);
    net.revision = 40;
    net.activity = pip::ui::NetActivity::Setup;
    std::snprintf(net.hotspot, sizeof(net.hotspot), "Blip-ab3k");
    std::snprintf(net.passphrase, sizeof(net.passphrase), "abcd-efgh-jkmn");
    std::snprintf(net.pin, sizeof(net.pin), "123456");
    std::snprintf(net.setup_line, sizeof(net.setup_line), "Waiting for your details on the page.");
    shell.set_net(net);
    shell.render(canvas);
    tap_id(pip::ui::kTargetTabBase + 2, kNotesPortraitAt + 16);
    shell.render(canvas);
    save("portrait_setup");

    // Nearby tool (Stage 1 companions), upright.
    static pip::social::Encounters portrait_met;
    portrait_met.clear();
    portrait_met.note(pip::social::PeerKind::Pip, 0x7ac9000000000000ULL, "", -52, kWallAtBoot - 180);
    portrait_met.note(pip::social::PeerKind::Pip, 0x11a2000000000000ULL, "", -73, kWallAtBoot - 5400);
    portrait_met.set_mutual(pip::social::PeerKind::Pip, 0x7ac9000000000000ULL, pip::social::Mutual::Yes);
    portrait_met.note(pip::social::PeerKind::Pwnagotchi, 0xC0FFEE0000000000ULL, "pwny<3", -64, kWallAtBoot - 900);
    net.revision = 41;
    net.activity = pip::ui::NetActivity::Off;
    shell.set_net(net);
    shell.render(canvas);
    tap_id(pip::ui::kTargetTabBase + 1, kNotesPortraitAt + 20);  // Tools
    shell.render(canvas);
    shell.attach_social(portrait_met);
    shell.set_social(0x3f9a000000000000ULL, true, false, 0);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolNearby, kNotesPortraitAt + 21);
    shell.render(canvas);
    save("portrait_nearby");
    tap_id(pip::ui::kTargetNearbyReset, kNotesPortraitAt + 21);
    shell.render(canvas);
    save("portrait_nearby_confirm");
    tap_id(pip::ui::kTargetNearbyResetNo, kNotesPortraitAt + 21);
    shell.render(canvas);
    shell.set_social(0x3f9a000000000000ULL, true, true, 1);  // looking around
    shell.render(canvas);
    save("portrait_nearby_looking");
    shell.handle(hold_up(), kNotesPortraitAt + 22);  // back to the grid
    shell.render(canvas);

    // Part 3: Sudoku, the life counter and the Reader, upright.
    constexpr uint32_t kGamesAt = kNotesPortraitAt + 60 * 1000;
    net.revision = 41;
    net.activity = pip::ui::NetActivity::Off;
    shell.set_net(net);
    shell.render(canvas);
    tap_id(pip::ui::kTargetTabBase + 1, kGamesAt);
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolSudoku, kGamesAt + 1);
    shell.render(canvas);
    save("portrait_sudoku_levels");
    tap_id(pip::ui::kTargetSudokuLevel + 1, kGamesAt + 2);  // Medium
    shell.render(canvas);
    for (int cell = 0; cell < pip::sudoku::kCells; ++cell) {
        if (!pip::sudoku::is_given(sudoku, cell)) {
            tap_id(pip::ui::kTargetSudokuCell + cell, kGamesAt + 3);
            shell.render(canvas);
            tap_id(pip::ui::kTargetSudokuDigit + 4, kGamesAt + 4);
            shell.render(canvas);
            break;
        }
    }
    save("portrait_sudoku");
    tap_id(pip::ui::kTargetSudokuLeave, kGamesAt + 5);
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolLife, kGamesAt + 6);
    shell.render(canvas);
    save("portrait_life");
    tap_id(pip::ui::kTargetLifeMenu, kGamesAt + 7);
    shell.render(canvas);
    save("portrait_life_menu");
    tap_id(pip::ui::kTargetLifeNew, kGamesAt + 8);
    shell.render(canvas);
    save("portrait_life_setup");
    tap_id(pip::ui::kTargetLifeBack, kGamesAt + 9);  // back to the game
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeMenu, kGamesAt + 10);
    shell.render(canvas);
    tap_id(pip::ui::kTargetLifeLeave, kGamesAt + 11);
    shell.render(canvas);
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolReader, kGamesAt + 12);
    shell.take_reader_request();
    reader.set_shelf(pip::ui::ReaderScreen::Shelf::Ready, sample_shelf(covers));
    shell.reader_updated();
    shell.render(canvas);
    save("portrait_reader_library");
    story_book.set_spec(pip::ui::reader_spec(reader.text_size()));
    story_book.set_pages(pip::books::paginate(story_book.window(), story_book.layout()));
    story_book.go_to_page(0);
    reader.opened(&story_book);
    shell.reader_updated();
    shell.render(canvas);
    save("portrait_reader_page");
    shell.handle(click(Button::Ok), kGamesAt + 13);  // the menu
    shell.render(canvas);
    save("portrait_reader_menu");
    tap_id(pip::ui::kTargetReaderMark, kGamesAt + 14);  // Mark page: back to the page, with its ribbon
    shell.render(canvas);
    save("portrait_reader_page_marked");
    reader.take_marks_changed();
    std::vector<uint32_t> marks = reader.marks();  // and two more, as if marked earlier
    for (const int at : {2, 4}) {
        if (at < story_book.page_count()) {
            marks.push_back(story_book.pages()[static_cast<size_t>(at)].offset);
        }
    }
    reader.set_marks(marks, true);
    shell.handle(click(Button::Ok), kGamesAt + 15);  // the menu, now with Unmark page
    shell.render(canvas);
    save("portrait_reader_menu_marked");
    tap_id(pip::ui::kTargetReaderMarks, kGamesAt + 16);
    shell.render(canvas);
    save("portrait_reader_bookmarks");
    tap_id(pip::ui::kTargetMarkBack, kGamesAt + 17);  // back to the menu
    shell.render(canvas);

    // Pictures (plan §4.5): the Images tool and picture sleep screens, upright.
    constexpr uint32_t kPicturesAt = kGamesAt + 60 * 1000;
    shell.attach_images();
    shell.handle(hold_up(), kPicturesAt);  // the menu, then the library, then out
    shell.handle(hold_up(), kPicturesAt + 1);
    shell.handle(hold_up(), kPicturesAt + 2);
    shell.take_reader_request();
    reader.closed();
    shell.render(canvas);
    tap_id(pip::ui::kTargetTabBase + 1, kPicturesAt + 3);
    shell.render(canvas);
    save("portrait_tools_all");  // every tile ready, as with a card in
    tap_id(pip::ui::kTargetToolBase + pip::ui::kToolImages, kPicturesAt + 4);
    shell.take_images_request();
    pip::ui::ImagesScreen &images = *shell.images();
    images.set_shelf(pip::ui::ImagesScreen::Shelf::Ready,
                     {{"Beach walk.p2b", false}, {"Garden.p2b", true}, {"Holiday photo _3.p2b", true}});
    shell.images_updated();
    shell.render(canvas);
    save("portrait_images");
    net.revision = 50;
    net.activity = pip::ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    shell.render(canvas);
    save("portrait_images_phone");
    net.revision = 51;
    net.activity = pip::ui::NetActivity::Off;
    shell.set_net(net);
    const std::vector<uint8_t> garden = sample_picture(480, 800);
    tap_id(pip::ui::kTargetImagesRow + 1, kPicturesAt + 5);
    shell.take_images_request();
    images.shown(garden.data(), {480, 800});
    shell.render(canvas);
    save("portrait_image_shown", true);
    tap_id(pip::ui::kTargetImagesPicture, kPicturesAt + 6);
    shell.render(canvas);
    save("portrait_image_bar", true);
    tap_id(pip::ui::kTargetImagesSleepThis, kPicturesAt + 7);
    shell.render(canvas);
    shell.handle(hold_up(), kPicturesAt + 8);
    shell.render(canvas);
    tap_id(pip::ui::kTargetImagesSleepBoth, kPicturesAt + 9);
    shell.render(canvas);
    save("portrait_images_sleep_both");
    // The pictures taking turns: "A new picture every hour", upright and lying down.
    tap_id(pip::ui::kTargetImagesChange, kPicturesAt + 9);
    shell.render(canvas);
    tap_id(pip::ui::kTargetImagesChange, kPicturesAt + 9);
    shell.render(canvas);
    save("portrait_images_change_hourly");
    {
        pip::state::ScreenPrefs lying = shell.screen();
        lying.portrait = false;
        shell.set_screen(lying);
        shell.render(canvas);
        save("images_change_hourly");
        lying.portrait = true;
        shell.set_screen(lying);
        shell.render(canvas);
    }
    tap_id(pip::ui::kTargetImagesChange, kPicturesAt + 9);
    shell.render(canvas);
    tap_id(pip::ui::kTargetImagesChange, kPicturesAt + 9);  // round to the same picture again
    shell.render(canvas);
    shell.set_sleep_picture(garden.data(), {480, 800});
    shell.render_sleep(canvas, kPicturesAt + 10);
    save("portrait_sleep_picture_pip", true);
    const std::vector<uint8_t> beach = sample_picture(800, 480);
    shell.set_sleep_picture(beach.data(), {800, 480});
    shell.render_sleep(canvas, kPicturesAt + 11);
    save("sleep_picture_pip", true);

    // The book being read on the sleep screen: its cover, then a plain one.
    shell.render(canvas);  // the list again: the sleep screen left no targets
    tap_id(pip::ui::kTargetImagesSleepBook, kPicturesAt + 12);
    shell.render(canvas);
    save("portrait_images_sleep_book");
    const pip::gfx::GrayImage moby = sample_cover(480, 739, 1);
    pip::ui::BookSleep reading;
    reading.title = "Moby Dick; Or, The Whale";
    reading.author = "Herman Melville";
    reading.percent = 34;
    reading.cover = pip::gfx::view_of(moby);
    shell.set_sleep_book(&reading);
    shell.render_sleep(canvas, kPicturesAt + 13);
    save("portrait_sleep_book", true);
    reading.cover = {};
    shell.set_sleep_book(&reading);
    shell.render_sleep(canvas, kPicturesAt + 14);
    save("portrait_sleep_book_plain", true);
    pip::state::ScreenPrefs flat = shell.screen();
    flat.portrait = false;
    shell.set_screen(flat);
    reading.cover = pip::gfx::view_of(moby);
    shell.set_sleep_book(&reading);
    shell.render_sleep(canvas, kPicturesAt + 15);
    save("sleep_book", true);

    // A low battery (plan §3.6). Low: Pip says so once, and the status strip
    // shows "Low battery", or "Charge me first" just after radio work was
    // refused. Nearly empty: the sleep screen asks to be charged, even with a
    // book chosen for it.
    constexpr uint32_t kBatteryAt = kPicturesAt + 20 * 1000;
    shell.render(canvas);  // targets again after the sleep screen
    tap_id(pip::ui::kTargetTabBase, kBatteryAt);  // Companion
    shell.set_power(pip::state::BatteryLevel::Low, kBatteryAt + 1);
    shell.render(canvas);
    save("companion_low_battery");
    shell.radio_refused(kBatteryAt + 2);
    shell.render(canvas);
    save("companion_charge_me_first");
    shell.set_power(pip::state::BatteryLevel::Critical, kBatteryAt + 3);
    shell.render_sleep(canvas, kBatteryAt + 4);
    save("sleep_charge_me", true);
    pip::state::ScreenPrefs upright = shell.screen();
    upright.portrait = true;
    shell.set_screen(upright);
    shell.render_sleep(canvas, kBatteryAt + 5);
    save("portrait_sleep_charge_me", true);
    // Pip's memory doesn't open (review finding 26): drawn before the shell exists.
    pip::ui::draw_memory_screen(canvas);
    save("portrait_memory_question");
    shell.render(canvas);
    save("portrait_companion_low_battery");

    // Settings' Voice notes page (plan §4.1): this month's minutes and how long
    // used recordings are kept.
    shell.set_power(pip::state::BatteryLevel::Ok, kBatteryAt + 10);
    shell.tick(kBatteryAt + 10 + pip::ui::Shell::kNoticeMs);  // "Charge me first" has gone
    pip::voice::VoiceSettings voice_settings;
    voice_settings.keep_days = 30;
    pip::voice::add_usage(voice_settings, shell.month_at(kBatteryAt + 10), 23 * 60);
    shell.set_voice_settings(voice_settings);
    tap_id(pip::ui::kTargetTabBase + 2, kBatteryAt + 11);  // Settings
    shell.render(canvas);
    save("portrait_settings");
    tap_id(pip::ui::kTargetVoicePage, kBatteryAt + 12);
    shell.render(canvas);
    save("portrait_voice_settings");
    pip::state::ScreenPrefs sideways = shell.screen();
    sideways.portrait = false;
    shell.set_screen(sideways);
    shell.render(canvas);
    save("voice_settings");
    tap_id(pip::ui::kTargetVoicePageBack, kBatteryAt + 13);
    shell.render(canvas);
    save("settings_voice_line");

    // Holiday outfits and scenes (plan §3.11; more pizazz, 2026-11-20): each
    // occasion on its day, on the Companion page both ways up, and asleep in
    // grays on the snoozing-Pip sleep screen.
    {
        using pip::pet::Occasion;
        struct Day {
            Occasion occasion;
            const char *name;
            pip::state::CivilTime date;
        };
        pet.hatched_at = pip::state::to_epoch({2026, 5, 10, 12, 0, 0});
        net.birthday_month = 6;
        net.birthday_day = 15;
        ++net.revision;
        shell.set_net(net);
        const Day days[] = {
            {Occasion::NewYear, "new_year", {2027, 1, 1, 16, 0, 0}},
            {Occasion::Valentines, "valentines", {2027, 2, 14, 16, 0, 0}},
            {Occasion::StPatricks, "st_patricks", {2027, 3, 17, 16, 0, 0}},
            {Occasion::Easter, "easter", {2027, 3, 28, 16, 0, 0}},
            {Occasion::HatchDay, "hatch_day", {2027, 5, 10, 16, 0, 0}},
            {Occasion::Birthday, "birthday", {2027, 6, 15, 16, 0, 0}},
            {Occasion::IndependenceDay, "fourth", {2027, 7, 4, 16, 0, 0}},
            {Occasion::Halloween, "halloween", {2027, 10, 31, 16, 0, 0}},
            {Occasion::Thanksgiving, "thanksgiving", {2027, 11, 25, 16, 0, 0}},
            {Occasion::WinterHolidays, "winter", {2027, 12, 25, 16, 0, 0}},
        };
        pip::state::ScreenPrefs prefs = shell.screen();
        const pip::state::ScreenPrefs before = prefs;
        prefs.sleep = pip::state::SleepShow::Pip;
        uint32_t when = kBatteryAt + 60 * 1000;
        for (const Day &d : days) {
            shell.set_wall_clock(pip::state::to_epoch(d.date) - when / 1000, true);
            shell.tick(when);  // any reaction is over: the day's own words
            shell.take_chime();
            if (shell.occasion(when) != d.occasion) {
                std::fprintf(stderr, "holiday render: %s isn't its own occasion\n", d.name);
                ++failures;
            }
            for (bool portrait : {false, true}) {
                prefs.portrait = portrait;
                shell.set_screen(prefs);
                shell.render(canvas);
                tap_id(pip::ui::kTargetTabBase + 0, when);  // Companion
                shell.render(canvas);
                save(((portrait ? std::string("portrait_holiday_") : std::string("holiday_")) + d.name).c_str());
            }
            shell.render_sleep(canvas, when);
            save((std::string("sleep_holiday_") + d.name).c_str(), true);
            shell.render(canvas);
            when += 1000;
        }
        // A few days before Halloween: the countdown.
        shell.set_wall_clock(pip::state::to_epoch({2027, 10, 28, 16, 0, 0}) - when / 1000, true);
        shell.render(canvas);
        save("portrait_holiday_halloween_countdown");
        shell.set_screen(before);
        shell.render(canvas);
    }

    // The sleep screen with the date, the forecast and a pinned list or note
    // (plan §4.5), both ways up; then without a clock, a long list, and as a
    // timer wake draws it two days later.
    {
        namespace notes = pip::notes;
        namespace ui = pip::ui;
        const uint32_t at = kBatteryAt + 200 * 1000;
        shell.set_wall_clock(kWallAtBoot + 3600 - at / 1000, true);
        pip::state::ScreenPrefs prefs = shell.screen();
        prefs.sleep = pip::state::SleepShow::Pip;
        weather.days[0] = {2026, 11, 4, 2, 50.4f, 38.9f, 10};  // the sample's own days start on the 5th
        weather.days[1] = {2026, 11, 5, 61, 45.2f, 35.4f, 70};
        weather.days[2] = {2026, 11, 6, 3, 44.8f, 35.1f, 20};
        weather.day_count = 3;
        shell.set_weather(weather);
        const auto pin = [&](const char *title) {
            for (const notes::Entry &entry : book.entries) {
                if (entry.title == title) {
                    notes::Edit e;
                    e.op = notes::Op::Pin;
                    e.entry = entry.id;
                    notes::apply(book, e, kWallAtBoot);
                    break;
                }
            }
            shell.notes_updated();
        };
        const auto both_ways = [&](const char *name) {
            for (bool portrait : {false, true}) {
                prefs.portrait = portrait;
                shell.set_screen(prefs);
                shell.render_sleep(canvas, at);
                save(((portrait ? std::string("portrait_sleep_") : std::string("sleep_")) + name).c_str(), true);
            }
        };
        both_ways("today");
        pin("Shopping");
        both_ways("pinned");
        pin("Weekend");
        both_ways("pinned_note");
        pin("Books to read");
        both_ways("pinned_done");
        uint32_t long_list = 0;
        notes::Edit e;
        e.op = notes::Op::AddList;
        e.title = "Packing for the long weekend away";
        notes::apply(book, e, kWallAtBoot, &long_list);
        e.op = notes::Op::AddItems;
        e.entry = long_list;
        e.text = "Passport and the train tickets, printed twice\nRain jacket\nFlask\nSpare batteries\nMap\nSmall notebook\n"
                 "Head torch\nSocks\nToothbrush\nPhone charger\nSunglasses\nA good book\nSnacks\nFirst-aid kit";
        e.has_text = true;
        notes::apply(book, e, kWallAtBoot);
        pin("Packing for the long weekend away");
        both_ways("pinned_long");
        ui::SleepView later;
        const ui::Glance glance = shell.asleep_glance();
        char since[24];
        const int64_t slept_at = kWallAtBoot + 3600;
        later.now = slept_at + 24 * 3600;
        ui::glance_since(glance, slept_at, later.now, shell.asleep_since(), since, sizeof(since));
        later.since = since;
        later.battery_percent = 81;
        later.glance = &glance;
        ui::draw_sleep_screen(canvas, later);
        save("portrait_sleep_next_day", true);
        for (bool portrait : {false, true}) {  // the longest forecast there is
            ui::Glance storm = glance;
            for (ui::GlanceDay &day : storm.days) {
                day.code = 96;
                day.rain = 0;
                day.high = -10;
                day.low = -14;
            }
            later.glance = &storm;
            canvas.set_shape(portrait ? 480 : 800, portrait ? 800 : 480);
            ui::draw_sleep_screen(canvas, later);
            save(portrait ? "portrait_sleep_storm" : "sleep_storm", true);
        }
        shell.set_wall_clock(0, false);
        both_ways("pinned_no_clock");
        // The Pin button, on the list it's for.
        shell.set_wall_clock(kWallAtBoot + 3600 - at / 1000, true);
        for (bool portrait : {false, true}) {
            prefs.portrait = portrait;
            shell.set_screen(prefs);
            shell.render(canvas);
            tap_id(ui::kTargetTabBase + 1, at + 10);
            shell.render(canvas);
            tap_id(ui::kTargetToolBase + ui::kToolNotes, at + 11);
            shell.render(canvas);
            save(portrait ? "portrait_notes_pinned" : "notes_pinned");
            tap_id(ui::kTargetNotesRowBase + 0, at + 12);
            shell.render(canvas);
            save(portrait ? "portrait_notes_list_pinned" : "notes_list_pinned");
            tap_id(ui::kTargetNotesPin, at + 13);  // unpin...
            shell.render(canvas);
            tap_id(ui::kTargetNotesPin, at + 14);  // ...and pin again: the status strip says what it does
            shell.render(canvas);
            save(portrait ? "portrait_notes_just_pinned" : "notes_just_pinned");
            shell.tick(at + 15 + ui::Shell::kNoticeMs);
            shell.render(canvas);
        }
    }

    // The everyday screens (2026-12-22): Companion with the clock and a book to
    // go on with, on a plain day and a holiday, and Sound and sleep.
    {
        namespace ui = pip::ui;
        uint32_t at = kBatteryAt + 300 * 1000;
        const int64_t plain_day = pip::state::to_epoch({2026, 11, 11, 19, 5, 0});
        const int64_t holiday = pip::state::to_epoch({2026, 12, 25, 15, 26, 0});
        pip::state::ScreenPrefs prefs = shell.screen();
        for (bool portrait : {false, true}) {
            const std::string way = portrait ? "portrait_" : "";
            prefs.portrait = portrait;
            shell.set_screen(prefs);
            shell.set_last_book("Moby Dick; Or, The Whale", 34);
            at += portrait ? 60 * 1000 : 0;  // past what Pip said on the last screen
            for (bool festive : {false, true}) {
                shell.set_wall_clock((festive ? holiday : plain_day) - at / 1000, true);
                shell.tick(at);
                shell.tick(at + 20000);  // any reaction is over
                shell.render(canvas);
                tap_id(ui::kTargetTabBase + 0, at + 20001);
                shell.render(canvas);
                save((way + (festive ? "companion_book_holiday" : "companion_book")).c_str());
            }
            tap_id(ui::kTargetTabBase + 1, at + 20002);
            shell.render(canvas);
            save((way + "tools_status").c_str());
            shell.voice_noted(false, at + 20003);  // the longest thing Pip says
            tap_id(ui::kTargetTabBase + 0, at + 20004);
            shell.render(canvas);
            save((way + "companion_book_long").c_str());
            shell.set_last_book("", -1);
            shell.render(canvas);
            save((way + "companion_no_book").c_str());
            tap_id(ui::kTargetTabBase + 2, at + 20005);
            shell.render(canvas);
            save((way + "settings_sound_row").c_str());
            tap_id(ui::kTargetSoundPage, at + 20006);
            shell.render(canvas);
            save((way + "settings_sound").c_str());
            tap_id(ui::kTargetSound, at + 20007);
            shell.render(canvas);
            tap_id(ui::kTargetSleepAfter + 2, at + 20008);
            shell.render(canvas);
            save((way + "settings_sound_off").c_str());
            tap_id(ui::kTargetSound, at + 20009);
            shell.render(canvas);
            tap_id(ui::kTargetSleepAfter + 1, at + 20010);
            shell.render(canvas);
        }
    }

    // The welcome a new Pip gives (2026-12-22, plan §3.17), on a Pip of its own.
    for (bool portrait : {false, true}) {
        namespace ui = pip::ui;
        using Step = pip::state::WelcomeStep;
        const std::string way = portrait ? "portrait_" : "";
        pip::state::PetState hatchling;
        hatchling.welcome = Step::Name;
        pip::pet::Engine young(hatchling);
        young.wake(0, 7);
        pip::focus::Timer idle;
        static std::optional<ui::Shell> fresh;  // a big hit list: off the stack
        fresh.emplace(young, idle);
        pip::state::ScreenPrefs prefs = pip::state::fresh_screen();
        prefs.portrait = portrait;
        fresh->set_screen(prefs);
        fresh->set_battery(82);
        ui::NetView net;
        net.revision = 1;
        net.ready = true;
        net.twelve_hour = true;
        const auto shot = [&](const char *name) {
            fresh->set_net(net);
            ++net.revision;
            fresh->render(canvas);
            save((way + name).c_str());
        };
        shot("welcome_name");
        young.rename("Mochi");
        shot("welcome_name_mochi");
        young.set_welcome(Step::Hold);
        shot("welcome_hold");
        young.set_welcome(Step::Wifi);
        shot("welcome_wifi");
        net.activity = pip::net::Activity::Setup;
        std::snprintf(net.hotspot, sizeof(net.hotspot), "Blip-k4wd");
        std::snprintf(net.passphrase, sizeof(net.passphrase), "h7mq-2vxe-pw9c");
        std::snprintf(net.pin, sizeof(net.pin), "402817");
        std::snprintf(net.setup_line, sizeof(net.setup_line), "Waiting for your details on the page.");
        shot("welcome_wifi_setup");
        net.setup = pip::net::SetupState::Partly;
        net.wifi_saved = true;
        std::snprintf(net.networks[0], sizeof(net.networks[0]), "Willow Lane");
        std::snprintf(net.setup_line, sizeof(net.setup_line), "Online, but the town didn't work. See the page.");
        shot("welcome_wifi_no_town");
        net.activity = pip::net::Activity::Off;
        shot("welcome_online_bare");
        net.setup = pip::net::SetupState::Done;
        std::snprintf(net.zone_name, sizeof(net.zone_name), "America/New_York");
        std::snprintf(net.zone_rule, sizeof(net.zone_rule), "STD+5DST+4,M3.2.0/2,M11.1.0/2");
        std::snprintf(net.place, sizeof(net.place), "Springfield, Illinois, United States");
        pip::env::Weather weather;
        weather.valid = true;
        weather.temperature = 50;
        weather.units = pip::env::Units::Fahrenheit;
        fresh->set_weather(weather);
        fresh->set_wall_clock(pip::state::to_epoch({2026, 11, 11, 19, 5, 0}), true);
        shot("welcome_online");
        young.set_welcome(Step::Buttons);
        shot("welcome_buttons");
    }

    return failures == 0 ? 0 : 1;
}
