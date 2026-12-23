// Unit tests for the hardware-independent firmware code. Run: ctest --test-dir host/build
#include <algorithm>
#include <iterator>
#include <regex>
#include <fstream>
#include <filesystem>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "pip/backup/backup.h"
#include "pip/env/history.h"
#include "pip/env/weather.h"
#include "pip/gfx/canvas.h"
#include "pip/gfx/font.h"
#include "pip/gfx/fonts.h"
#include "pip/gfx/frame.h"
#include "pip/gfx/gray_image.h"
#include "pip/gfx/picture.h"
#include "pip/focus/timer.h"
#include "pip/input/trackers.h"
#include "pip/net/listen.h"
#include "pip/net/pcap.h"
#include "pip/net/survey.h"
#include "pip/net/wire.h"
#include "pip/notes/notes.h"
#include "pip/pet/engine.h"
#include "pip/pet/outfit.h"
#include "pip/social/encounters.h"
#include "pip/social/pwnagotchi.h"
#include "pip/social/stage1.h"
#include "pip/books/book.h"
#include "pip/ui/reader_fonts.h"
#include "pip/books/places.h"
#include "pip/state/battery.h"
#include "pip/state/clock.h"
#include "pip/state/journal.h"
#include "pip/state/life.h"
#include "pip/state/screen.h"
#include "pip/state/pet_state.h"
#include "pip/state/zone.h"
#include "pip/sudoku/game.h"
#include "pip/sudoku/sudoku.h"
#include "pip/ui/journal_screen.h"
#include "pip/ui/qr.h"
#include "pip/ui/screens.h"
#include "pip/ui/settings.h"
#include "pip/storage/record_file.h"
#include "pip/voice/extract.h"
#include "pip/voice/voice.h"
#include "pip/ui/shell.h"

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(condition)) {                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                         \
        }                                                                         \
    } while (0)

using pip::gfx::Canvas;
using pip::gfx::Gray;

struct Frame {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(pip::gfx::kGrayFrameBytes);
    Canvas canvas{pip::gfx::kScreenWidth, pip::gfx::kScreenHeight, bytes.data()};
};

void test_rotate_180()
{
    Frame f;
    f.canvas.clear(Gray::White);
    // An L in a 6x4 box at (10, 20), with a gray mark, and a pixel outside it.
    f.canvas.fill_rect({10, 20, 1, 4}, Gray::Black);
    f.canvas.fill_rect({10, 23, 6, 1}, Gray::Black);
    f.canvas.set_pixel(12, 21, Gray::Dark);
    f.canvas.set_pixel(9, 20, Gray::Black);
    f.canvas.rotate_180({10, 20, 6, 4});
    // (x, y) -> (25 - x, 43 - y): the L's stem is now on the right, its foot at the top.
    for (int y = 20; y < 24; ++y) {
        CHECK(f.canvas.pixel(15, y) == Gray::Black);
    }
    for (int x = 10; x < 16; ++x) {
        CHECK(f.canvas.pixel(x, 20) == Gray::Black);
    }
    CHECK(f.canvas.pixel(13, 22) == Gray::Dark && f.canvas.pixel(12, 21) == Gray::White);
    CHECK(f.canvas.pixel(10, 23) == Gray::White);
    CHECK(f.canvas.pixel(9, 20) == Gray::Black);  // outside the box: untouched
    // Twice is the original; an odd size keeps its middle; a box past the edge is clipped.
    f.canvas.rotate_180({10, 20, 6, 4});
    CHECK(f.canvas.pixel(10, 20) == Gray::Black && f.canvas.pixel(15, 20) == Gray::White);
    CHECK(f.canvas.pixel(12, 21) == Gray::Dark);
    f.canvas.set_pixel(101, 101, Gray::Light);
    f.canvas.rotate_180({100, 100, 3, 3});
    CHECK(f.canvas.pixel(101, 101) == Gray::Light);
    f.canvas.set_pixel(pip::gfx::kScreenWidth - 1, 0, Gray::Black);
    f.canvas.rotate_180({pip::gfx::kScreenWidth - 2, 0, 10, 1});  // clipped to 2x1
    CHECK(f.canvas.pixel(pip::gfx::kScreenWidth - 2, 0) == Gray::Black);
    CHECK(f.canvas.pixel(pip::gfx::kScreenWidth - 1, 0) == Gray::White);
}

void test_life_game()
{
    namespace st = pip::state;
    st::LifeGame game;
    CHECK(!game.active);
    st::new_life_game(game, 4, 40);
    CHECK(game.active && game.players == 4 && game.start == 40);
    for (int player = 0; player < 4; ++player) {
        CHECK(game.life[player] == 40);
    }
    CHECK(st::change_life(game, 0, -3) == -3 && game.life[0] == 37);
    CHECK(st::change_life(game, 3, 10) == 10 && game.life[3] == 50);
    CHECK(st::change_life(game, 4, 1) == 0 && st::change_life(game, -1, 1) == 0);
    // Below zero is allowed, within limits.
    CHECK(st::change_life(game, 1, -50) == -50 && game.life[1] == -10);
    CHECK(st::change_life(game, 1, -5000) == st::kLifeMin + 10 && game.life[1] == st::kLifeMin);
    CHECK(st::change_life(game, 2, 20000) == st::kLifeMax - 40 && game.life[2] == st::kLifeMax);
    st::reset_life(game);
    CHECK(game.life[0] == 40 && game.life[1] == 40 && game.life[2] == 40 && game.players == 4);
    // Out-of-range choices fall back to what's allowed.
    st::new_life_game(game, 7, 25);
    CHECK(game.players == 4 && game.start == 20 && game.life[3] == 20);
    st::new_life_game(game, 1, 30);
    CHECK(game.players == 2 && game.start == 30);

    // Saved and loaded.
    st::new_life_game(game, 3, 20);
    st::change_life(game, 0, -7);
    st::change_life(game, 2, 4);
    game.seq = 9;
    st::LifeGame back;
    CHECK(st::from_json(st::to_json(game), back));
    CHECK(back.seq == 9 && back.active && back.players == 3 && back.start == 20);
    CHECK(back.life[0] == 13 && back.life[1] == 20 && back.life[2] == 24 && back.life[3] == 20);
    CHECK(st::to_json(game) == "{\"v\":1,\"seq\":9,\"active\":true,\"players\":3,\"start\":20,\"life\":[13,20,24]}");
    for (const char *bad : {"", "{}", "[1]",
                            "{\"v\":2,\"seq\":1,\"active\":true,\"players\":2,\"start\":20,\"life\":[1,2]}",
                            "{\"v\":1,\"seq\":1,\"active\":true,\"players\":5,\"start\":20,\"life\":[1,2,3,4,5]}",
                            "{\"v\":1,\"seq\":1,\"active\":true,\"players\":2,\"start\":25,\"life\":[1,2]}",
                            "{\"v\":1,\"seq\":1,\"active\":true,\"players\":3,\"start\":20,\"life\":[1,2]}",
                            "{\"v\":1,\"seq\":1,\"active\":true,\"players\":2,\"start\":20,\"life\":[1,10000]}",
                            "{\"v\":1,\"seq\":1,\"active\":true,\"players\":2,\"start\":20,\"life\":[1,2.5]}",
                            "{\"v\":1,\"seq\":1,\"active\":1,\"players\":2,\"start\":20,\"life\":[1,2]}"}) {
        CHECK(!st::from_json(bad, back));
    }
    // The newest valid copy wins.
    st::LifeGame older = game;
    older.seq = 4;
    older.life[0] = 1;
    CHECK(st::load_newest({st::to_json(older), "{broken", st::to_json(game)}, back) == 2 && back.life[0] == 13);
    CHECK(st::load_newest({"", "{broken"}, back) == -1);
}

void test_pixels_and_clipping()
{
    Frame f;
    f.canvas.clear(Gray::White);
    f.canvas.set_pixel(0, 0, Gray::Black);
    f.canvas.set_pixel(5, 3, Gray::Dark);
    CHECK(f.canvas.pixel(0, 0) == Gray::Black);
    CHECK(f.canvas.pixel(5, 3) == Gray::Dark);
    CHECK(f.canvas.pixel(1, 0) == Gray::White);
    CHECK(f.bytes[0] == 0x3F);  // leftmost pixel lives in the top two bits

    f.canvas.set_pixel(-1, 0, Gray::Black);
    f.canvas.set_pixel(800, 479, Gray::Black);
    CHECK(f.canvas.pixel(-1, 0) == Gray::White);

    f.canvas.set_clip({10, 10, 5, 5});
    f.canvas.fill_rect({0, 0, 100, 100}, Gray::Black);
    f.canvas.clear_clip();
    CHECK(f.canvas.pixel(10, 10) == Gray::Black);
    CHECK(f.canvas.pixel(14, 14) == Gray::Black);
    CHECK(f.canvas.pixel(15, 15) == Gray::White);
    CHECK(f.canvas.pixel(9, 10) == Gray::White);
}

void test_shapes()
{
    Frame f;
    f.canvas.clear(Gray::White);
    f.canvas.stroke_round_rect({100, 100, 200, 100}, 20, 4, Gray::Black);
    CHECK(f.canvas.pixel(200, 150) == Gray::White);  // interior untouched
    CHECK(f.canvas.pixel(200, 101) == Gray::Black);  // top edge
    CHECK(f.canvas.pixel(100, 100) == Gray::White);  // rounded corner

    f.canvas.fill_circle(400, 300, 10, Gray::Black);
    CHECK(f.canvas.pixel(400, 300) == Gray::Black);
    CHECK(f.canvas.pixel(410, 300) == Gray::Black);
    CHECK(f.canvas.pixel(412, 300) == Gray::White);
}

void test_frame_conversion()
{
    Frame f;
    f.canvas.clear(Gray::White);
    f.canvas.set_pixel(0, 0, Gray::Black);  // top-left lands bottom-right on the panel
    f.canvas.set_pixel(1, 0, Gray::Dark);   // mono: black
    f.canvas.set_pixel(2, 0, Gray::Light);  // mono: white

    std::vector<uint8_t> mono(pip::gfx::kMonoFrameBytes);
    pip::gfx::rotate180_to_mono(f.bytes.data(), mono.data(), pip::gfx::kScreenWidth * pip::gfx::kScreenHeight);
    CHECK(mono.back() == 0xFC);  // last two pixels black, rest white
    CHECK(mono.front() == 0xFF);

    std::vector<uint8_t> once(pip::gfx::kGrayFrameBytes);
    std::vector<uint8_t> twice(pip::gfx::kGrayFrameBytes);
    pip::gfx::rotate180_2bpp(f.bytes.data(), once.data(), once.size());
    pip::gfx::rotate180_2bpp(once.data(), twice.data(), twice.size());
    CHECK(std::memcmp(twice.data(), f.bytes.data(), twice.size()) == 0);
    CHECK((once.back() & 0x03) == 0x00);  // black pixel now last
}

// The original per-pixel conversions, kept as references for the table-driven ones.
void reference_rotate180_to_mono(const uint8_t *src, uint8_t *dst, size_t pixel_count)
{
    for (size_t out = 0; out < pixel_count / 8; ++out) {
        uint8_t bits = 0;
        for (size_t b = 0; b < 8; ++b) {
            const size_t s = pixel_count - 1 - (out * 8 + b);
            if (((src[s / 4] >> ((3 - (s & 3)) * 2)) & 0x3U) >= 2) {
                bits |= static_cast<uint8_t>(0x80U >> b);
            }
        }
        dst[out] = bits;
    }
}

void reference_rotate180_2bpp(const uint8_t *src, uint8_t *dst, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i) {
        const uint8_t p = src[i];
        dst[bytes - 1 - i] =
            static_cast<uint8_t>(((p & 0x03U) << 6) | ((p & 0x0CU) << 2) | ((p & 0x30U) >> 2) | ((p & 0xC0U) >> 6));
    }
}

void test_conversion_matches_reference()
{
    std::vector<uint8_t> frame(pip::gfx::kGrayFrameBytes);
    uint32_t seed = 12345;
    for (uint8_t &byte : frame) {
        seed = seed * 1664525U + 1013904223U;
        byte = static_cast<uint8_t>(seed >> 24);
    }
    const size_t pixels = pip::gfx::kScreenWidth * pip::gfx::kScreenHeight;
    std::vector<uint8_t> fast(pip::gfx::kMonoFrameBytes);
    std::vector<uint8_t> slow(pip::gfx::kMonoFrameBytes);
    pip::gfx::rotate180_to_mono(frame.data(), fast.data(), pixels);
    reference_rotate180_to_mono(frame.data(), slow.data(), pixels);
    CHECK(fast == slow);

    std::vector<uint8_t> fast_gray(pip::gfx::kGrayFrameBytes);
    std::vector<uint8_t> slow_gray(pip::gfx::kGrayFrameBytes);
    pip::gfx::rotate180_2bpp(frame.data(), fast_gray.data(), frame.size());
    reference_rotate180_2bpp(frame.data(), slow_gray.data(), frame.size());
    CHECK(fast_gray == slow_gray);
}

// Each turned packing equals turning the frame onto a landscape canvas first
// (Canvas::draw_quarter_turned, or upside down) and packing that as Pip
// always has.
void test_turned_packing()
{
    using pip::gfx::Turn;
    std::vector<uint8_t> frame(pip::gfx::kGrayFrameBytes);
    uint32_t seed = 4242;
    for (uint8_t &byte : frame) {
        seed = seed * 1664525U + 1013904223U;
        byte = static_cast<uint8_t>(seed >> 24);
    }
    const size_t pixels = pip::gfx::kScreenWidth * pip::gfx::kScreenHeight;
    for (const Turn turn : {Turn::Landscape, Turn::LandscapeFlipped, Turn::PortraitClockwise, Turn::PortraitCounter}) {
        std::vector<uint8_t> landscape(pip::gfx::kGrayFrameBytes);
        pip::gfx::Canvas shown(pip::gfx::kScreenWidth, pip::gfx::kScreenHeight, landscape.data());
        if (pip::gfx::is_portrait(turn)) {
            std::vector<uint8_t> copy = frame;
            const pip::gfx::Canvas portrait(pip::gfx::kScreenHeight, pip::gfx::kScreenWidth, copy.data());
            shown.draw_quarter_turned(portrait, turn == Turn::PortraitClockwise);
        } else if (turn == Turn::LandscapeFlipped) {
            pip::gfx::rotate180_2bpp(frame.data(), landscape.data(), landscape.size());
        } else {
            landscape = frame;
        }
        std::vector<uint8_t> expect_mono(pip::gfx::kMonoFrameBytes);
        std::vector<uint8_t> expect_gray(pip::gfx::kGrayFrameBytes);
        pip::gfx::rotate180_to_mono(landscape.data(), expect_mono.data(), pixels);
        pip::gfx::rotate180_2bpp(landscape.data(), expect_gray.data(), landscape.size());
        std::vector<uint8_t> mono(pip::gfx::kMonoFrameBytes);
        std::vector<uint8_t> gray(pip::gfx::kGrayFrameBytes);
        pip::gfx::pack_mono(frame.data(), turn, mono.data());
        pip::gfx::pack_gray(frame.data(), turn, gray.data());
        CHECK(mono == expect_mono);
        CHECK(gray == expect_gray);

        // A touch on the landscape screen finds the frame pixel shown there.
        const pip::gfx::Canvas source(pip::gfx::is_portrait(turn) ? pip::gfx::kScreenHeight : pip::gfx::kScreenWidth,
                                      pip::gfx::is_portrait(turn) ? pip::gfx::kScreenWidth : pip::gfx::kScreenHeight,
                                      frame.data());
        bool points = true;
        for (int i = 0; i < 2000 && points; ++i) {
            seed = seed * 1664525U + 1013904223U;
            const int x = static_cast<int>((seed >> 8) % pip::gfx::kScreenWidth);
            const int y = static_cast<int>((seed >> 20) % pip::gfx::kScreenHeight);
            const pip::gfx::Point at = pip::gfx::frame_point(turn, x, y);
            points = at.x >= 0 && at.y >= 0 && at.x < source.width() && at.y < source.height() &&
                     source.pixel(at.x, at.y) == shown.pixel(x, y);
        }
        CHECK(points);
    }
    // A canvas changes shape over the same buffer.
    std::vector<uint8_t> buffer(pip::gfx::kGrayFrameBytes);
    pip::gfx::Canvas canvas(pip::gfx::kScreenWidth, pip::gfx::kScreenHeight, buffer.data());
    CHECK(canvas.set_shape(480, 800) && canvas.width() == 480 && canvas.stride() == 120);
    CHECK(!canvas.set_shape(500, 800) && canvas.width() == 480);
    CHECK(canvas.set_shape(800, 480) && canvas.stride() == 200);
}

void test_refresh_policy()
{
    using pip::ui::PanelMode;
    using pip::ui::RefreshHint;
    pip::ui::RefreshPolicy policy;  // budget 8, page cost 4, hard cap 16
    CHECK(policy.choose(RefreshHint::Small) == PanelMode::MonoFull);  // first frame clears the panel
    for (int i = 0; i < 7; ++i) {
        CHECK(policy.choose(RefreshHint::Small) == PanelMode::MonoPartial);
    }
    CHECK(!policy.cleanup_due());
    CHECK(policy.choose(RefreshHint::Small) == PanelMode::MonoPartial);  // budget spent: stays partial...
    CHECK(policy.cleanup_due());                                         // ...and asks for a quiet-time cleanup
    policy.cleanup_done();
    CHECK(!policy.cleanup_due() && policy.spent() == 0);

    // Without a quiet moment, partials continue up to the hard cap, then one is forced full.
    CHECK(policy.choose(RefreshHint::Page) == PanelMode::MonoPartial);  // 4
    CHECK(policy.choose(RefreshHint::Page) == PanelMode::MonoPartial);  // 8
    CHECK(policy.choose(RefreshHint::Page) == PanelMode::MonoPartial);  // 12
    CHECK(policy.choose(RefreshHint::Page) == PanelMode::MonoFull);     // 16
    CHECK(policy.spent() == 0);

    CHECK(policy.choose(RefreshHint::Small) == PanelMode::MonoPartial);
    CHECK(policy.choose(RefreshHint::Picture) == PanelMode::Gray4);
    CHECK(policy.spent() == 0);
    policy.force_full();
    CHECK(policy.choose(RefreshHint::Small) == PanelMode::MonoFull);
    CHECK(policy.choose(RefreshHint::None) == PanelMode::MonoPartial);  // treated as small
}

void test_utf8_and_fonts()
{
    const char *text = "A\xC3\xA9\xE2\x82\xAC\xFF";  // A, é, €, invalid byte
    CHECK(pip::gfx::next_codepoint(text) == 'A');
    CHECK(pip::gfx::next_codepoint(text) == 0xE9);
    CHECK(pip::gfx::next_codepoint(text) == 0x20AC);
    CHECK(pip::gfx::next_codepoint(text) == 0xFFFD);
    CHECK(*text == '\0');

    const auto &font = pip::gfx::fonts::ui_sans_26;
    const pip::gfx::Glyph *a = pip::gfx::find_glyph(font, 'A');
    CHECK(a != nullptr && a->codepoint == 'A');
    const pip::gfx::Glyph *missing = pip::gfx::find_glyph(font, 0x4E00);
    CHECK(missing != nullptr && missing->codepoint == '?');
    CHECK(a != nullptr && pip::gfx::text_width(font, "AA") == 2 * a->advance);
    for (uint16_t i = 1; i < font.glyph_count; ++i) {
        CHECK(font.glyphs[i - 1].codepoint < font.glyphs[i].codepoint);  // binary search needs order
    }
}

void test_wrapping()
{
    Frame f;
    f.canvas.clear(Gray::White);
    const auto &font = pip::gfx::fonts::ui_sans_26;
    CHECK(f.canvas.draw_wrapped(0, 30, 800, 3, "short line", font, Gray::Black) == 1);
    const int lines = f.canvas.draw_wrapped(0, 30, 200, 10, "one two three four five six seven eight", font,
                                            Gray::Black);
    CHECK(lines >= 3);
    CHECK(f.canvas.draw_wrapped(0, 30, 200, 2, "one two three four five six seven eight", font, Gray::Black) == 2);
}

// The sleep screen is a picture: grays in the art on the left, the text
// column on the right still pure black and white.
bool is_sleep_picture(const Canvas &canvas)
{
    bool grays = false;
    for (int y = 0; y < canvas.height(); ++y) {
        for (int x = 0; x < canvas.width(); ++x) {
            const Gray g = canvas.pixel(x, y);
            const bool gray = g == Gray::Light || g == Gray::Dark;
            if (gray && x >= 400) {
                return false;
            }
            grays = grays || gray;
        }
    }
    return grays;
}

bool is_mono(const Canvas &canvas)
{
    for (int y = 0; y < canvas.height(); ++y) {
        for (int x = 0; x < canvas.width(); ++x) {
            const Gray g = canvas.pixel(x, y);
            if (g != Gray::Black && g != Gray::White) {
                return false;
            }
        }
    }
    return true;
}

using pip::input::Button;
using pip::input::Event;
using pip::input::Kind;

void test_button_tracker()
{
    pip::input::ButtonTracker ok(Button::Ok, 2000, 20);
    CHECK(!ok.update(false, 0));
    CHECK(!ok.update(true, 100));               // bounce candidate
    CHECK(!ok.update(false, 105));              // bounced back before debounce
    CHECK(!ok.update(false, 200));
    CHECK(!ok.update(true, 300));
    auto down = ok.update(true, 320);           // stable after 20 ms
    CHECK(down && down->kind == Kind::ButtonDown && down->button == Button::Ok);
    CHECK(!ok.update(true, 1000));
    CHECK(!ok.update(false, 1100));
    auto click = ok.update(false, 1120);
    CHECK(click && click->kind == Kind::ButtonClick);

    CHECK(!ok.update(true, 5000));
    CHECK(ok.update(true, 5020));               // ButtonDown
    CHECK(!ok.update(true, 7000));
    auto long_press = ok.update(true, 7020);    // 2000 ms after the debounced press
    CHECK(long_press && long_press->kind == Kind::ButtonLong);
    CHECK(!ok.update(true, 9000));              // fires once
    CHECK(!ok.update(false, 9100));
    auto up = ok.update(false, 9120);
    CHECK(up && up->kind == Kind::ButtonUp);

    // A press already under way is spent: no long press, and letting go is no click.
    pip::input::ButtonTracker woke(Button::Ok, 500, 20);
    woke.ignore_press(0);
    CHECK(woke.held());
    CHECK(!woke.update(true, 5000));
    CHECK(!woke.update(false, 5100));
    auto spent = woke.update(false, 5120);
    CHECK(spent && spent->kind == Kind::ButtonUp);
    CHECK(!woke.held());
}

// Seeed's layout (2026-11-20): hold OK to talk, hold Up and Down together to sleep.
void test_button_pad()
{
    using Pad = pip::input::ButtonPad;
    Event out[Pad::kMaxEvents];
    std::vector<Event> got;
    const auto feed = [&](Pad &pad, bool up, bool down, bool ok, uint32_t from, uint32_t to) {
        got.clear();
        for (uint32_t now = from; now <= to; now += 10) {
            const int count = pad.update(up, down, ok, now, out);
            CHECK(count >= 0 && count <= Pad::kMaxEvents);
            got.insert(got.end(), out, out + count);
        }
    };
    const auto has = [&](Kind kind, Button button) {
        for (const Event &event : got) {
            if (event.kind == kind && (kind == Kind::ButtonsBoth || event.button == button)) {
                return true;
            }
        }
        return false;
    };

    // OK: a click, then a hold at 500 ms, then its release.
    Pad pad;
    feed(pad, false, false, false, 0, 100);
    CHECK(got.empty());
    feed(pad, false, false, true, 110, 300);
    CHECK(has(Kind::ButtonDown, Button::Ok) && !has(Kind::ButtonLong, Button::Ok));
    feed(pad, false, false, false, 310, 400);
    CHECK(has(Kind::ButtonClick, Button::Ok));
    feed(pad, false, false, true, 1000, 1600);
    CHECK(has(Kind::ButtonLong, Button::Ok));
    feed(pad, false, false, false, 1610, 1700);
    CHECK(has(Kind::ButtonUp, Button::Ok) && !has(Kind::ButtonClick, Button::Ok));

    // Up alone: a click, and a long press (back) at 800 ms.
    feed(pad, true, false, false, 2000, 2100);
    feed(pad, false, false, false, 2110, 2200);
    CHECK(has(Kind::ButtonClick, Button::Up));
    feed(pad, true, false, false, 3000, 3900);
    CHECK(has(Kind::ButtonLong, Button::Up));
    feed(pad, false, false, false, 3910, 4000);

    // Up and Down together: one ButtonsBoth after 2 s, and nothing of their own.
    feed(pad, true, false, false, 5000, 5050);  // Up first...
    feed(pad, true, true, false, 5060, 6900);   // ...then Down: not yet 2 s together
    CHECK(!has(Kind::ButtonsBoth, Button::Up) && !has(Kind::ButtonLong, Button::Up) &&
          !has(Kind::ButtonLong, Button::Down));
    feed(pad, true, true, false, 6910, 9000);
    int both = 0;
    for (const Event &event : got) {
        both += event.kind == Kind::ButtonsBoth;
        CHECK(event.kind == Kind::ButtonsBoth);
    }
    CHECK(both == 1);
    feed(pad, false, true, false, 9010, 9500);  // Up let go first, Down held on
    feed(pad, false, false, false, 9510, 9600);
    for (const Event &event : got) {
        CHECK(event.kind != Kind::ButtonClick && event.kind != Kind::ButtonUp && event.kind != Kind::ButtonLong);
    }
    // A short squeeze of both: no clicks (no page turns), no sleep.
    feed(pad, true, true, false, 10000, 10300);
    feed(pad, false, false, false, 10310, 10400);
    CHECK(!has(Kind::ButtonClick, Button::Up) && !has(Kind::ButtonClick, Button::Down) &&
          !has(Kind::ButtonsBoth, Button::Up));
    // Afterwards each works alone again.
    feed(pad, false, true, false, 11000, 11100);
    feed(pad, false, false, false, 11110, 11200);
    CHECK(has(Kind::ButtonClick, Button::Down));

    // The press that woke Pip, still held at the first poll, is spent.
    Pad woke;
    feed(woke, false, false, true, 0, 3000);
    CHECK(!has(Kind::ButtonLong, Button::Ok) && !has(Kind::ButtonDown, Button::Ok));
    feed(woke, false, false, false, 3010, 3100);
    CHECK(has(Kind::ButtonUp, Button::Ok) && !has(Kind::ButtonClick, Button::Ok));
    feed(woke, false, false, true, 4000, 4600);
    CHECK(has(Kind::ButtonLong, Button::Ok));  // the next hold talks
}

void test_touch_tracker()
{
    pip::input::TouchTracker touch;
    CHECK(!touch.update(true, 100, 100, 0));
    CHECK(!touch.update(true, 105, 98, 100));
    auto tap = touch.update(false, 0, 0, 150);
    CHECK(tap && tap->kind == Kind::Tap && tap->x == 100 && tap->y == 100);

    CHECK(!touch.update(true, 600, 200, 1000));
    CHECK(!touch.update(true, 450, 210, 1100));
    auto swipe = touch.update(false, 0, 0, 1150);
    CHECK(swipe && swipe->kind == Kind::SwipeLeft);

    // A long touch takes a whole second (2026-12-15); 0.9 s is still a tap.
    CHECK(!touch.update(true, 300, 300, 2000));
    CHECK(!touch.update(true, 302, 301, 2900));
    auto hold = touch.update(true, 302, 301, 3000);
    CHECK(hold && hold->kind == Kind::LongTouch);
    CHECK(touch.take_hold_ms() == 0);           // still down
    CHECK(!touch.update(false, 0, 0, 3050));    // no tap after a long touch
    CHECK(touch.take_hold_ms() == 1050 && touch.take_hold_ms() == 0);
    CHECK(!touch.update(true, 300, 300, 1000));
    auto slow = touch.update(false, 0, 0, 1900);  // a slow, deliberate tap
    CHECK(slow && slow->kind == Kind::Tap && slow->held_ms == 900);

    // 50 px: past the slop (no long touch), short of a swipe: a tap where it began.
    CHECK(!touch.update(true, 300, 300, 3000));
    CHECK(!touch.update(true, 350, 300, 3100));
    CHECK(!touch.update(true, 352, 302, 3900));  // held past the long-touch time, but it moved
    auto slid = touch.update(false, 0, 0, 3950);
    CHECK(slid && slid->kind == Kind::Tap && slid->x == 300 && slid->y == 300);
    CHECK(slid->travel == 52 && slid->held_ms == 950);
    CHECK(tap->travel == 5 && tap->held_ms == 150 && swipe->travel == 150);
}

// Two fingers at once (2026-12-15): each is its own touch, followed by the
// controller's track ID, as two players tap the life counter together.
void test_multi_touch()
{
    using pip::input::Contact;
    using pip::input::MultiTouch;
    MultiTouch touch;
    Event out[MultiTouch::kMaxEvents];
    const auto feed = [&](std::initializer_list<Contact> fingers, uint32_t now) {
        const std::vector<Contact> list(fingers);
        return touch.update(list.data(), static_cast<int>(list.size()), now, out);
    };

    // One finger: a tap, as before.
    CHECK(feed({{0, 100, 350}}, 0) == 0);
    CHECK(feed({}, 80) == 1 && out[0].kind == Kind::Tap && out[0].x == 100 && out[0].y == 350);

    // Two players' taps overlapping: player 1 down, player 2 down, 1 up, 2 up.
    // Read as one finger this was a 417 px "swipe" and a lost tap.
    CHECK(feed({{0, 330, 350}}, 1000) == 0);
    CHECK(feed({{0, 330, 350}, {1, 750, 360}}, 1060) == 0);
    CHECK(touch.down() == 2);
    CHECK(feed({{1, 750, 360}}, 1120) == 1 && out[0].kind == Kind::Tap && out[0].x == 330);
    CHECK(feed({}, 1180) == 1 && out[0].kind == Kind::Tap && out[0].x == 750 && out[0].held_ms == 120);
    CHECK(touch.down() == 0);

    // Alternating taps that keep some finger down the whole time: each is a
    // tap, never one long touch (that was a ±10).
    int taps = 0;
    int longs = 0;
    uint8_t before = 1;
    for (uint32_t t = 2000; t < 4000; t += 100) {
        // A finger lands at t; the one before lifts 50 ms later.
        const uint8_t now_id = static_cast<uint8_t>((before + 1) % 10);
        const int x = (now_id % 2) != 0 ? 50 : 480;
        int made = feed({{before, 530 - x, 350}, {now_id, x, 350}}, t);
        made += feed({{now_id, x, 350}}, t + 50);
        for (int i = 0; i < made; ++i) {
            taps += out[i].kind == Kind::Tap ? 1 : 0;
            longs += out[i].kind == Kind::LongTouch ? 1 : 0;
        }
        before = now_id;
    }
    CHECK(longs == 0 && taps == 20);
    CHECK(feed({}, 4100) == 1 && out[0].kind == Kind::Tap);

    // A held finger is a long touch at a second, while another taps beside it.
    CHECK(feed({{3, 200, 100}}, 5000) == 0);
    CHECK(feed({{3, 200, 100}, {4, 600, 100}}, 5200) == 0);
    CHECK(feed({{3, 200, 100}}, 5300) == 1 && out[0].kind == Kind::Tap && out[0].x == 600);
    CHECK(feed({{3, 201, 101}}, 6000) == 1 && out[0].kind == Kind::LongTouch && out[0].x == 200);
    CHECK(feed({}, 6400) == 0 && touch.take_hold_ms() == 1400 && touch.take_hold_ms() == 0);

    // Five fingers fit; a sixth is ignored; a finger's ID may come back later.
    CHECK(feed({{0, 10, 10}, {1, 20, 10}, {2, 30, 10}, {3, 40, 10}, {4, 50, 10}, {5, 60, 10}}, 7000) == 0);
    CHECK(touch.down() == MultiTouch::kMaxFingers);
    CHECK(feed({}, 7100) == MultiTouch::kMaxFingers);
    CHECK(feed({{0, 70, 70}}, 7200) == 0 && feed({}, 7250) == 1 && out[0].x == 70);
}

void test_touch_mapping()
{
    using pip::input::map_touch;
    // Portrait 480 x 800 sensor (as this unit reports once started correctly),
    // axes swapped and both inverted onto the landscape canvas.
    const auto top_left = map_touch(480, 800, 480, 800);
    CHECK(top_left.x == 0 && top_left.y == 0);
    const auto bottom_right = map_touch(0, 0, 480, 800);
    CHECK(bottom_right.x == 799 && bottom_right.y == 479);
    const auto top_right = map_touch(480, 0, 480, 800);
    CHECK(top_right.x == 799 && top_right.y == 0);
    const auto clamped = map_touch(4000, 4000, 480, 800);
    CHECK(clamped.x == 0 && clamped.y == 0);
    const auto middle = map_touch(240, 400, 480, 800);
    CHECK(middle.x == 399 && middle.y == 239);
}

Event click(Button button)
{
    Event event;
    event.kind = Kind::ButtonClick;
    event.button = button;
    return event;
}

Event hold(Button button)
{
    Event event = click(button);
    event.kind = Kind::ButtonLong;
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

// The landscape touch that lands on a target's middle (defined further down).
Event tap_target(const pip::ui::Shell &shell, int id, pip::gfx::Turn turn);

void test_shell()
{
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::Page);  // first frame
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));  // Companion must survive a mono partial refresh unchanged
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::None);
    CHECK(shell.targets().size() == 6);  // Pip, two buttons, three tabs

    // Buttons: Down focuses the first target, OK on a tab switches to it.
    CHECK(shell.handle(click(Button::Down), 100));
    CHECK(shell.focused_target() == pip::ui::kTargetPip);
    shell.render(f.canvas);
    for (int i = 0; i < 4; ++i) {
        shell.handle(click(Button::Down), 200);
    }
    CHECK(shell.focused_target() == pip::ui::kTargetTabBase + 1);  // Tools tab
    shell.handle(click(Button::Ok), 300);
    CHECK(shell.tab() == pip::ui::Tab::Tools);
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::Page);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));

    // Long Up returns to Companion and drops the focus ring.
    Event back;
    back.kind = Kind::ButtonLong;
    back.button = Button::Up;
    shell.handle(back, 400);
    CHECK(shell.tab() == pip::ui::Tab::Companion);
    CHECK(shell.focused_target() == -1);
    shell.render(f.canvas);

    // Swipes move between tabs, wrapping around.
    Event swipe;
    swipe.kind = Kind::SwipeRight;
    shell.handle(swipe, 500);
    CHECK(shell.tab() == pip::ui::Tab::Settings);
    swipe.kind = Kind::SwipeLeft;
    shell.handle(swipe, 600);
    CHECK(shell.tab() == pip::ui::Tab::Companion);
    shell.render(f.canvas);

    // Tab targets cover the whole cell: taps at the bottom edge still count.
    shell.handle(tap(300, 476), 650);
    CHECK(shell.tab() == pip::ui::Tab::Tools);
    shell.render(f.canvas);
    shell.handle(tap(100, 410), 660);
    CHECK(shell.tab() == pip::ui::Tab::Companion);
    shell.render(f.canvas);
    // Buttons have a little slack, split between neighbours.
    CHECK(shell.targets().find(590, 330) == pip::ui::kTargetPrimary);
    CHECK(shell.targets().find(594, 330) == pip::ui::kTargetSecondary);
    CHECK(shell.targets().find(500, 290) == pip::ui::kTargetPrimary);

    // Tapping Pip starts a reaction that tick() ends on time.
    shell.handle(tap(190, 230), 1000);
    CHECK(shell.face() == pip::ui::Expression::Happy);
    shell.render(f.canvas);
    CHECK(shell.ms_until_next_tick(1000) == 3000);
    CHECK(!shell.tick(3999));
    CHECK(shell.tick(4000));
    CHECK(shell.face() == pip::ui::Expression::Neutral);
    shell.render(f.canvas);

    // Idle blink: closes after the interval, reopens after the blink length.
    const uint32_t blink_at = 4000 + pip::ui::Shell::kBlinkIntervalMs;
    CHECK(shell.ms_until_next_tick(4000) == pip::ui::Shell::kBlinkIntervalMs);
    CHECK(shell.tick(blink_at));
    CHECK(shell.face() == pip::ui::Expression::Blink);
    shell.render(f.canvas);
    CHECK(shell.tick(blink_at + pip::ui::Shell::kBlinkLengthMs));
    CHECK(shell.face() == pip::ui::Expression::Neutral);

    // Hold to talk: holding OK asks to record; Pip listens until it's let go, which asks to stop.
    // Holding Down does nothing now (Seeed's layout, 2026-11-20).
    using Voice = pip::ui::Shell::VoiceRequest;
    Event hold_down;
    hold_down.kind = Kind::ButtonLong;
    hold_down.button = Button::Down;
    shell.handle(hold_down, 49000);
    CHECK(shell.take_voice_request() == Voice::None && !shell.take_sleep_request());
    Event hold;
    hold.kind = Kind::ButtonLong;
    hold.button = Button::Ok;
    shell.handle(hold, 50000);
    CHECK(shell.take_voice_request() == Voice::Start);
    shell.voice_started(50100);
    CHECK(shell.recording() && shell.face() == pip::ui::Expression::Curious);
    CHECK(!shell.tick(90000) || shell.face() == pip::ui::Expression::Curious);  // listening doesn't time out
    Event release;
    release.kind = Kind::ButtonUp;
    release.button = Button::Ok;
    shell.handle(release, 91000);
    CHECK(shell.take_voice_request() == Voice::Stop);
    shell.voice_stopped(true, "Saved a 41-second voice note.", 91500);
    CHECK(!shell.recording() && shell.face() == pip::ui::Expression::Happy);
    // Let go before recording began: the start is taken back.
    shell.handle(hold, 95000);
    shell.handle(release, 95100);
    CHECK(shell.take_voice_request() == Voice::Stop);
}

void test_pet_state_json()
{
    using pip::state::PetState;
    PetState pet;
    pet.seq = 41;
    pet.name = "Blip";
    pet.boots = 7;
    pet.tickles = 123;
    const std::string json = pip::state::to_json(pet);
    PetState back;
    CHECK(pip::state::from_json(json, back));
    CHECK(back.seq == 41 && back.name == "Blip" && back.boots == 7 && back.tickles == 123);
    // The default name was "Pip" until 0.10.0: a pet saved under it keeps it.
    CHECK(PetState().name == "Blip");
    PetState named_pip = pet;
    named_pip.name = "Pip";
    PetState still_pip;
    CHECK(pip::state::from_json(pip::state::to_json(named_pip), still_pip) && still_pip.name == "Pip");
    // The holiday tune's day (2026-11-20) is optional: written only once set.
    CHECK(json.find("tune_day") == std::string::npos && back.tune_day == 0);
    PetState tuned = pet;
    tuned.tune_day = 20261031;
    PetState tuned_back;
    CHECK(pip::state::from_json(pip::state::to_json(tuned), tuned_back) && tuned_back.tune_day == 20261031);
    std::string bad_tune = pip::state::to_json(tuned);
    bad_tune.replace(bad_tune.find("20261031"), 8, "\"soon\"");
    CHECK(!pip::state::from_json(bad_tune, tuned_back));

    PetState untouched;
    untouched.boots = 99;
    CHECK(!pip::state::from_json("", untouched));
    CHECK(!pip::state::from_json(json.substr(0, json.size() - 1), untouched));  // truncated
    CHECK(!pip::state::from_json("{\"v\":2,\"seq\":1,\"name\":\"Blip\",\"boots\":1,\"tickles\":0}", untouched));
    CHECK(!pip::state::from_json("{\"v\":1,\"seq\":-1,\"name\":\"Blip\",\"boots\":1,\"tickles\":0}", untouched));
    CHECK(!pip::state::from_json("{\"v\":1,\"seq\":1,\"name\":\"\",\"boots\":1,\"tickles\":0}", untouched));
    CHECK(!pip::state::from_json("{\"v\":1,\"seq\":1,\"name\":\"Blip\",\"boots\":1.5,\"tickles\":0}", untouched));
    CHECK(!pip::state::from_json("[1,2,3]", untouched));
    CHECK(untouched.boots == 99);  // failed parses leave the target alone
    CHECK(pip::state::from_json("{\"v\":1,\"seq\":1,\"name\":\"Blip\",\"boots\":1,\"tickles\":0,\"new\":true}",
                                untouched));  // unknown fields are ignored

    // Newest valid copy wins; damaged and empty copies are skipped.
    PetState older = pet;
    older.seq = 40;
    PetState newer = pet;
    newer.seq = 42;
    PetState loaded;
    CHECK(pip::state::load_newest({pip::state::to_json(older), "", pip::state::to_json(newer)}, loaded) == 2);
    CHECK(loaded.seq == 42);
    const std::string damaged = pip::state::to_json(newer).substr(0, 10);
    CHECK(pip::state::load_newest({damaged, pip::state::to_json(older)}, loaded) == 1);
    CHECK(loaded.seq == 40);
    CHECK(pip::state::load_newest({"", "garbage", damaged}, loaded) == -1);
    CHECK(loaded.seq == 40);
}

void test_shell_counts_tickles()
{
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.render(f.canvas);
    CHECK(!engine.take_changed());

    shell.handle(tap(190, 230), 100);
    CHECK(pet.tickles == 1);
    CHECK(shell.face() == pip::ui::Expression::Happy);
    CHECK(engine.take_changed());
    CHECK(!engine.take_changed());
    shell.render(f.canvas);
    shell.tick(5000);  // reaction over: back to the resting line
    CHECK(std::strcmp(shell.speech(), engine.line()) == 0);
}

void test_clock()
{
    using pip::state::CivilTime;
    CHECK(pip::state::to_epoch({1970, 1, 1, 0, 0, 0}) == 0);
    CHECK(pip::state::to_epoch({2000, 3, 1, 0, 0, 0}) == 951868800);
    CHECK(pip::state::to_epoch({2026, 11, 4, 17, 1, 49}) == 1793811709);
    CHECK(pip::state::to_epoch({2099, 12, 31, 23, 59, 59}) == 4102444799LL);
    const CivilTime back = pip::state::from_epoch(1793811709);
    CHECK(back.year == 2026 && back.month == 11 && back.day == 4 && back.hour == 17 && back.minute == 1 &&
          back.second == 49);
    for (int64_t t = 0; t < 4102444800LL; t += 7777777) {  // round trips across leap years and centuries
        CHECK(pip::state::to_epoch(pip::state::from_epoch(t)) == t);
    }
}

void test_pet_state_migration()
{
    // A version 1 copy (what increment 4 saved) upgrades with defaults.
    pip::state::PetState pet;
    CHECK(pip::state::from_json("{\"v\":1,\"seq\":4,\"name\":\"Blip\",\"boots\":3,\"tickles\":3}", pet));
    CHECK(pet.seq == 4 && pet.boots == 3 && pet.tickles == 3);
    CHECK(pet.seed == 0 && pet.hatched_at == 0 && pet.cheer == 70 && pet.energy == 70 && pet.focus_sessions == 0);

    // Version 2 round trip, and range checks on the new fields.
    pet.seed = 12345;
    pet.hatched_at = 1793811709;
    pet.last_seen = 1793815000;
    pet.cheer = 88;
    pet.energy = 12;
    pet.focus_sessions = 2;
    pet.focus_minutes = 50;
    pip::state::PetState back;
    CHECK(pip::state::from_json(pip::state::to_json(pet), back));
    CHECK(back.seed == 12345 && back.hatched_at == 1793811709 && back.last_seen == 1793815000 && back.cheer == 88 &&
          back.energy == 12 && back.focus_sessions == 2 && back.focus_minutes == 50);
    std::string bad = pip::state::to_json(pet);
    bad.replace(bad.find("\"cheer\":88"), 10, "\"cheer\":101");
    CHECK(!pip::state::from_json(bad, back));
}

void test_pet_engine()
{
    using pip::pet::Engine;
    using pip::pet::Expression;
    const int64_t now = 1793811709;

    // First wake ever: seed and hatch date assigned, a hello.
    pip::state::PetState fresh;
    Engine hello(fresh);
    hello.wake(now, 3);  // seed 3 -> curious (3 % 3 == 0)
    CHECK(fresh.seed == 3 && fresh.hatched_at == now && fresh.boots == 1);
    CHECK(hello.trait() == pip::pet::Trait::Curious);
    CHECK(std::strstr(hello.line(), "Nice to meet you") != nullptr);
    CHECK(hello.take_changed());

    // Three days away: a warm welcome and a cheer boost, never a penalty.
    pip::state::PetState away;
    away.seed = 3;
    away.boots = 5;
    away.cheer = 40;
    away.last_seen = now - 3 * 86400;
    Engine welcome(away);
    welcome.wake(now, 99);
    CHECK(away.seed == 3);  // an existing seed is kept
    CHECK(std::strstr(welcome.line(), "missed you") != nullptr && std::strstr(welcome.line(), "3 days") != nullptr);
    CHECK(away.cheer > 40);

    // Mood drifts halfway home in one half-life.
    pip::state::PetState moody;
    moody.seed = 3;
    moody.boots = 2;
    moody.cheer = 100;
    moody.last_seen = now;
    Engine drift(moody);
    drift.wake(now, 1);
    CHECK(drift.resting_expression() == Expression::Happy);
    drift.advance(now + Engine::kMoodHalfLifeS);
    CHECK(moody.cheer == 85);
    CHECK(drift.resting_expression() == Expression::Happy);  // 85 is still "great"

    // Unknown clock: nothing time-based happens, nothing breaks.
    pip::state::PetState clockless;
    Engine blind(clockless);
    blind.wake(0, 7);
    CHECK(clockless.hatched_at == 0 && clockless.boots == 1);
    blind.advance(0);
    CHECK(clockless.cheer == 70);

    // Focus rewards; stopping early costs nothing.
    const int cheer_before = moody.cheer;
    CHECK(drift.on_focus_stopped(now).face == Expression::Neutral);
    CHECK(moody.cheer == cheer_before);
    const pip::pet::Reaction done = drift.on_focus_finished(25, now);
    CHECK(done.face == Expression::Proud && std::strstr(done.line, "25 minutes") != nullptr);
    CHECK(moody.focus_sessions == 1 && moody.focus_minutes == 25);
    CHECK(std::strstr(drift.on_focus_finished(1, now).line, "1 minute of") != nullptr);

    // Low energy shows as sleepy.
    pip::state::PetState tired;
    tired.energy = 20;
    CHECK(Engine(tired).resting_expression() == Expression::Sleepy);
}

// After a flat battery Pip boots without a clock: the saves that follow must
// still number on from the last one, or the old record wins at the next wake
// and the session is lost (review finding 8, 2026-12-22).
void test_focus_after_flat_battery()
{
    using pip::focus::Phase;
    std::string saved;  // focus.json, and its .bak, as write_atomic() leaves them
    std::string backup;
    const auto write = [&](const std::string &json) {
        backup = saved;
        saved = json;
    };
    const auto copies = [&] { return std::vector<std::string>{saved, "", backup}; };
    pip::focus::Timer idle;
    write(idle.to_json(39));
    write(idle.to_json(40));

    CHECK(pip::focus::newest_seq(copies()) == 40);
    CHECK(pip::focus::newest_seq({"", "", ""}) == 0);
    CHECK(pip::focus::newest_seq({"not a record", "", idle.to_json(7)}) == 7);

    // Booted with no clock, then the clock came back and a session started.
    uint32_t seq = pip::focus::newest_seq(copies());
    pip::focus::Timer timer;
    timer.start_work(1793974340);
    write(timer.to_json(++seq));
    pip::focus::Timer woke;
    uint32_t loaded = 0;
    CHECK(pip::focus::load_newest(copies(), woke, loaded) == 0 && loaded == 41);
    CHECK(woke.phase() == Phase::Work);
}

// The setup hotspot's time: every try starts it again, so a second one isn't
// cut off by the first one's minute (review finding 12, 2026-12-22).
void test_setup_window()
{
    using pip::net::SetupWindow;
    using End = SetupWindow::End;
    constexpr int64_t kSecond = 1000000;
    constexpr int64_t kMinute = 60 * kSecond;
    const int64_t opened = 5000 * kSecond;
    SetupWindow window;
    window.open(opened);
    CHECK(window.check(opened + 10 * kMinute) == End::None && !window.worked());
    CHECK(window.check(opened + 10 * kMinute + 1) == End::TimedOut);

    // A wrong password in the ninth minute gets ten more, not one.
    window.tried(opened + 9 * kMinute, false);
    CHECK(window.check(opened + 18 * kMinute) == End::None && !window.worked());
    CHECK(window.check(opened + 20 * kMinute) == End::TimedOut);

    // One that works leaves a minute for its result.
    const int64_t done = opened + 12 * kMinute;
    window.tried(done, true);
    CHECK(window.check(done + kMinute) == End::None && window.worked());
    CHECK(window.check(done + kMinute + 1) == End::Done);

    // A second network 40 s later, with a wrong password: time to try again.
    const int64_t second = done + 40 * kSecond;
    window.tried(second, false);
    CHECK(window.check(done + kMinute + 1) == End::None);
    CHECK(window.check(second + 9 * kMinute) == End::None && window.worked());
    CHECK(window.check(second + 10 * kMinute + 1) == End::Done);  // something was saved: not "timed out"
    window.tried(second + kMinute, true);
    CHECK(window.check(second + 2 * kMinute + 1) == End::Done);

    window.open(opened);  // the next hotspot
    CHECK(!window.worked() && window.check(opened + 10 * kMinute + 1) == End::TimedOut);
}

// °C and °F on the setup page: a change counts without a town, and what the
// page showed already doesn't (review finding 11, 2026-12-22).
void test_setup_units()
{
    bool fahrenheit = false;
    CHECK(pip::net::units_changed("ssid=&units=f&had=c&place=", fahrenheit) && fahrenheit);
    CHECK(pip::net::units_changed("units=c&had=f", fahrenheit) && !fahrenheit);
    CHECK(!pip::net::units_changed("units=f&had=f", fahrenheit) && fahrenheit);
    CHECK(!pip::net::units_changed("units=c&had=c", fahrenheit) && !fahrenheit);
    // Without either one, nothing was chosen.
    CHECK(!pip::net::units_changed("units=f", fahrenheit) && fahrenheit);
    CHECK(!pip::net::units_changed("had=f", fahrenheit) && !fahrenheit);
    CHECK(!pip::net::units_changed("units=&had=c", fahrenheit) && !fahrenheit);
    CHECK(!pip::net::units_changed("", fahrenheit) && !fahrenheit);
}

// The PIN on Pip's screen: five wrong ones use it up at once, three used up lock the page.
void test_pin_guard()
{
    using pip::net::PinGuard;
    using Answer = PinGuard::Answer;
    PinGuard guard;
    CHECK(guard.check("") == Answer::UsedUp && guard.check("123456") == Answer::UsedUp);  // no page open
    CHECK(!guard.take_used_up() && !guard.locked());

    guard.open("123456");
    CHECK(guard.check("123456") == Answer::Right);
    for (const char *wrong : {"", "12345", "1234567", "123457"}) {
        CHECK(guard.check(wrong) == Answer::Wrong);
    }
    CHECK(guard.check("123456") == Answer::Right);  // starts the five again
    for (int i = 0; i < 4; ++i) {
        CHECK(guard.check("000000") == Answer::Wrong);
    }
    CHECK(!guard.take_used_up());
    CHECK(guard.check("000000") == Answer::UsedUp);
    CHECK(guard.check("123456") == Answer::UsedUp);  // the old PIN is no good, before a new one shows
    CHECK(guard.take_used_up() && !guard.take_used_up() && !guard.locked());

    guard.renew("654321");
    CHECK(guard.check("654321") == Answer::Right && guard.check("123456") == Answer::Wrong);
    // Signing in doesn't forget the PINs already used up.
    guard.renew("222222");
    for (int i = 0; i < 5; ++i) {
        guard.check("000000");
    }
    CHECK(guard.take_used_up() && !guard.locked());
    guard.renew("333333");
    int tries = 0;
    while (!guard.locked() && tries < 100) {
        guard.check("000000");
        ++tries;
    }
    CHECK(tries == 5 && guard.check("333333") == Answer::UsedUp);
    guard.open("444444");  // the page opened again on Pip
    CHECK(!guard.locked() && guard.check("444444") == Answer::Right);
    guard.close();
    CHECK(guard.check("444444") == Answer::UsedUp && !guard.take_used_up());
}

// A notes book at every limit still loads after a save, and fits in a backup
// (review finding 1, 2026-12-22: past 64 KB it loaded as an empty book, and
// the second edit after that deleted the last good copy).
void test_large_notes()
{
    namespace notes = pip::notes;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("pip-notes-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    const std::string path = (dir / "notes.json").string();
    const auto put = [](const std::string &file, const std::string &contents) {
        std::ofstream(file, std::ios::binary) << contents;
    };

    // The most a book can hold, in the text that takes the most room in JSON
    // (every character escaped), and in ordinary text.
    for (const std::string fill : {"\"", "a"}) {
        const auto text = [&](size_t bytes) {
            std::string out;
            while (out.size() < bytes) {
                out += fill;
            }
            return out;
        };
        notes::Book book;
        book.seq = 41;
        uint32_t id = 1;
        const size_t lists = notes::kMaxTotalItems / notes::kMaxItems;
        for (size_t i = 0; i < notes::kMaxEntries; ++i) {
            notes::Entry entry;
            entry.id = id++;
            entry.title = text(notes::kMaxTitleBytes);
            entry.updated_at = 1797972677;
            if (i < lists) {
                for (size_t n = 0; n < notes::kMaxItems; ++n) {
                    entry.items.push_back({id++, text(notes::kMaxItemBytes), n % 2 == 0});
                }
            } else {
                entry.kind = notes::Kind::Note;
                entry.body = text(notes::kMaxBodyBytes);
            }
            book.entries.push_back(entry);
        }
        book.next_id = id;
        const std::string json = notes::to_json(book);
        CHECK(json.size() > 64 * 1024 && json.size() <= pip::storage::kMaxRecordBytes);
        put(path, json);
        const std::string read = pip::storage::read_file(path);
        CHECK(read == json);
        notes::Book loaded;
        CHECK(notes::load_newest({read, "", ""}, loaded) == 0 && loaded.seq == 41);
        CHECK(loaded.entries.size() == notes::kMaxEntries && notes::to_json(loaded) == json);

        pip::backup::Bundle bundle;
        bundle.records.emplace_back("notes.json", json);
        const std::string backup = pip::backup::to_json(bundle);
        CHECK(backup.size() + 200 * 1024 <= pip::net::kMaxBackupBytes);  // room for the other records
        pip::backup::Bundle restored;
        std::string problem;
        CHECK(pip::backup::from_json(backup, restored, problem));
        CHECK(restored.records.size() == 1 && restored.records[0].second == json);
    }

    // A file no record can be isn't read in part.
    put(path, std::string(pip::storage::kMaxRecordBytes + 1, 'x'));
    CHECK(pip::storage::read_file(path).empty());
    CHECK(pip::storage::read_file((dir / "missing.json").string()).empty());

    // One that doesn't load is kept aside, so saves can't delete it.
    put(path, "{\"v\":1,\"seq\":9,\"entr");
    put(path + ".bak", "older");
    CHECK(pip::storage::set_aside(path) == 2);
    CHECK(!fs::exists(path) && !fs::exists(path + ".bak"));
    CHECK(pip::storage::read_file(path + ".bad") == "{\"v\":1,\"seq\":9,\"entr");
    CHECK(pip::storage::read_file(path + ".bak.bad") == "older");
    CHECK(pip::storage::set_aside(path) == 0);  // nothing left; what's kept stays
    CHECK(fs::exists(path + ".bad"));

    // The transcript beside a voice note: replaced so that a power cut at any
    // point leaves one that loads.
    {
        namespace vc = pip::voice;
        const std::string note = (dir / "v123.json").string();
        const std::string tmp = (dir / "v123.tmp").string();
        const std::string bak = (dir / "v123.bak").string();
        vc::Transcript first;
        first.text = "milk and \"eggs\"";
        vc::Transcript second = first;
        second.noted = true;
        vc::Transcript out;
        CHECK(!vc::load_transcript(note, out));
        CHECK(vc::save_transcript(note, first) && vc::load_transcript(note, out) && out.text == first.text && !out.noted);
        CHECK(vc::save_transcript(note, second) && vc::load_transcript(note, out) && out.noted);
        CHECK(!fs::exists(tmp) && !fs::exists(bak));
        // Cut while writing the new copy.
        put(tmp, vc::to_json(first).substr(0, 12));
        CHECK(vc::load_transcript(note, out) && out.noted);
        // Cut between the renames: the new copy waits as .tmp, the old is .bak.
        fs::rename(note, bak);
        put(tmp, vc::to_json(second));
        CHECK(vc::load_transcript(note, out) && out.noted);
        // The next save works from there too, and clears up.
        CHECK(vc::save_transcript(note, first) && vc::load_transcript(note, out) && !out.noted);
        CHECK(fs::exists(note) && !fs::exists(tmp) && !fs::exists(bak));
        // Only the old copy left.
        fs::rename(note, bak);
        put(tmp, "{\"v\":1,");
        CHECK(vc::load_transcript(note, out) && out.text == first.text);
        vc::delete_transcript(note);
        CHECK(!fs::exists(note) && !fs::exists(tmp) && !fs::exists(bak));
        // The longest text loads, with every byte escaped.
        vc::Transcript longest;
        longest.text = std::string(vc::kMaxTextBytes, '\x01');
        CHECK(vc::save_transcript(note, longest) && vc::load_transcript(note, out) && out.text == longest.text);
        vc::delete_transcript(note);
        CHECK(!vc::save_transcript((dir / "no such folder" / "v1.json").string(), first));
    }
    fs::remove_all(dir);

    // A flash block that starts like LittleFS's superblock has held Pip's files.
    uint8_t block[4096];
    std::memset(block, 0xFF, sizeof(block));
    CHECK(!pip::storage::looks_like_littlefs(block, sizeof(block)));  // erased
    std::memcpy(block + 8, "littlefs", 8);
    CHECK(pip::storage::looks_like_littlefs(block, sizeof(block)) && !pip::storage::looks_like_littlefs(block, 12));
    std::memset(block, 0, sizeof(block));
    std::memcpy(block + 200, "littlefs", 8);  // in some other file's contents
    CHECK(!pip::storage::looks_like_littlefs(block, sizeof(block)));
}

void test_focus_timer()
{
    using pip::focus::Event;
    using pip::focus::Phase;
    pip::focus::Timer timer;
    CHECK(timer.phase() == Phase::Idle && timer.work_minutes() == 25);
    timer.adjust_minutes(+1);
    CHECK(timer.work_minutes() == 30);
    for (int i = 0; i < 20; ++i) {
        timer.adjust_minutes(-1);
    }
    CHECK(timer.work_minutes() == 1);
    for (int i = 0; i < 20; ++i) {
        timer.adjust_minutes(+1);
    }
    CHECK(timer.work_minutes() == 90);
    for (int i = 0; i < 7; ++i) {
        timer.adjust_minutes(-1);
    }
    CHECK(timer.work_minutes() == 25);

    const int64_t t0 = 1000;
    timer.start_work(t0);
    CHECK(timer.counting() && timer.minutes_shown(t0) == 25);
    CHECK(timer.next_change(t0) == t0 + 60);
    CHECK(timer.minutes_shown(t0 + 59) == 25 && timer.minutes_shown(t0 + 60) == 24);
    CHECK(timer.next_change(t0 + 70) == t0 + 120);
    timer.adjust_minutes(+1);  // ignored while running
    CHECK(timer.work_minutes() == 25);

    timer.pause(t0 + 600);  // 15 minutes left
    CHECK(timer.paused() && timer.remaining_s(t0 + 5000) == 900 && timer.next_change(t0 + 5000) == 0);
    CHECK(timer.update(t0 + 999999) == Event::None);  // paused time doesn't run out
    timer.resume(t0 + 5000);
    CHECK(timer.remaining_s(t0 + 5000) == 900);
    CHECK(timer.update(t0 + 5899) == Event::None);
    CHECK(timer.update(t0 + 5900) == Event::WorkFinished);
    CHECK(timer.phase() == Phase::Done && timer.completed_minutes() == 25);
    CHECK(timer.update(t0 + 6000) == Event::None);

    timer.start_break(t0 + 6000);
    CHECK(timer.phase() == Phase::Break && timer.minutes_shown(t0 + 6000) == pip::focus::Timer::kBreakMinutes);
    CHECK(timer.update(t0 + 6300) == Event::BreakFinished);
    CHECK(timer.phase() == Phase::Idle);

    // Durable form: round trip, newest copy wins, junk is rejected.
    timer.start_work(t0);
    const std::string saved = timer.to_json(7);
    pip::focus::Timer loaded;
    uint32_t seq = 0;
    CHECK(loaded.from_json(saved, seq) && seq == 7);
    CHECK(loaded.phase() == Phase::Work && loaded.remaining_s(t0 + 60) == 24 * 60);
    CHECK(pip::focus::load_newest({timer.to_json(3), "junk", saved}, loaded, seq) == 2 && seq == 7);
    CHECK(pip::focus::load_newest({"", "{}"}, loaded, seq) == -1);
}

void test_shell_focus_flow()
{
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793811709, true);
    shell.render(f.canvas);

    // "Start focus" opens the Focus tool.
    shell.handle(tap(494, 330), 1000);
    CHECK(shell.tab() == pip::ui::Tab::Tools && shell.tool() == pip::ui::Shell::Tool::Focus);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetBack) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetFocusStart) >= 0);

    // Shorten to one minute and start.
    for (int i = 0; i < 5; ++i) {
        shell.handle(tap(440, 330), 1100);
        shell.render(f.canvas);
    }
    CHECK(timer.work_minutes() == 1);
    CHECK(shell.take_focus_changed());
    shell.handle(tap(674, 330), 2000);
    CHECK(timer.phase() == pip::focus::Phase::Work);
    CHECK(shell.face() == pip::ui::Expression::Focused);
    CHECK(shell.take_focus_changed());
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetFocusPause) >= 0);
    CHECK(shell.ms_until_next_tick(2000) <= 60000);

    // Back on Companion the session keeps running, and Pip stays focused.
    shell.handle(tap(100, 440), 3000);
    CHECK(shell.tab() == pip::ui::Tab::Companion && timer.phase() == pip::focus::Phase::Work);
    shell.tick(6000);  // past the "let's focus" line
    CHECK(shell.face() == pip::ui::Expression::Focused);
    shell.render(f.canvas);

    // Regression (device watchdog): while Pip can't blink, the next deadline
    // must still be in the future, or the main loop spins. Walk 50 s of idle
    // focusing the way the main loop does and check every wait is positive.
    for (uint32_t t = 6000; t < 56000;) {
        const uint32_t wait = shell.ms_until_next_tick(t);
        CHECK(wait > 0);
        t += wait > 0 ? wait : 1000;
        shell.tick(t);
        if (shell.pending_hint() != pip::ui::RefreshHint::None) {
            shell.render(f.canvas);
        }
    }

    // Time's up: chime, pride, and the session is counted.
    shell.tick(62000);
    CHECK(shell.take_chime() == pip::ui::Shell::Chime::WorkDone);
    CHECK(shell.take_chime() == pip::ui::Shell::Chime::None);
    CHECK(shell.face() == pip::ui::Expression::Proud);
    CHECK(pet.focus_sessions == 1 && pet.focus_minutes == 1);
    CHECK(engine.take_changed() && shell.take_focus_changed());
    shell.render(f.canvas);

    // Take the break from the Focus screen; it ends with its own chime.
    shell.handle(tap(494, 330), 63000);  // the home button now reopens Focus
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetFocusBreak) >= 0);
    shell.handle(tap(500, 330), 64000);
    CHECK(timer.phase() == pip::focus::Phase::Break);
    shell.render(f.canvas);
    CHECK(shell.tick(64000 + 5 * 60 * 1000));
    CHECK(shell.take_chime() == pip::ui::Shell::Chime::BreakDone);
    CHECK(timer.phase() == pip::focus::Phase::Idle);

    // The status title goes back from a tool.
    shell.render(f.canvas);
    shell.handle(tap(60, 26), 400000);
    CHECK(shell.tool() == pip::ui::Shell::Tool::None && shell.tab() == pip::ui::Tab::Tools);
    shell.render(f.canvas);  // taps hit-test against the last frame drawn

    // Holding Up and Down together asks to sleep, once; the sleep screen is mono and has no targets.
    Event both;
    both.kind = Kind::ButtonsBoth;
    CHECK(!shell.take_sleep_request());
    shell.handle(both, 401000);
    CHECK(shell.take_sleep_request());
    CHECK(!shell.take_sleep_request());
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolFocus, pip::gfx::Turn::Landscape), 402000);  // the Focus tile (we're on the Tools grid); start another session...
    shell.render(f.canvas);
    shell.handle(tap(674, 330), 403000);
    CHECK(timer.counting());
    shell.render_sleep(f.canvas, 404000);  // ...and fall asleep during it
    CHECK(is_sleep_picture(f.canvas));
    CHECK(shell.targets().size() == 0);
}

namespace pwn = pip::social::pwn;

constexpr char kPwnIdentity[] = "0f1e2d3c4b5a69788796a5b4c3d2e1f00f1e2d3c4b5a69788796a5b4c3d2e1f0";
constexpr uint8_t kPwnSession[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};

// Laid out by hand from pwngrid's wifi/pack.go and gopacket's Dot11 and beacon
// layers, not with pwn::build().
constexpr uint8_t kPwnHeader[] = {
    0x80, 0x00, 0x00, 0x00,              // beacon, no flags, duration 0
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff,  // to: broadcast
    0xde, 0xad, 0xbe, 0xef, 0xde, 0xad,  // from: pwngrid's signature address
    0x02, 0x11, 0x22, 0x33, 0x44, 0x55,  // BSSID: the session ID
    0x00, 0x00,                          // sequence
    0, 0, 0, 0, 0, 0, 0, 0,              // timestamp
    0x64, 0x00,                          // interval 100
    0x11, 0x04,                          // capability 1041
};

std::vector<uint8_t> pwn_frame(std::initializer_list<std::pair<uint8_t, std::string>> elements)
{
    std::vector<uint8_t> frame(kPwnHeader, kPwnHeader + sizeof(kPwnHeader));
    for (const auto &[id, data] : elements) {
        frame.push_back(id);
        frame.push_back(static_cast<uint8_t>(data.size()));
        frame.insert(frame.end(), data.begin(), data.end());
    }
    return frame;
}

std::string pwn_json(const std::string &fields)
{
    return std::string("{\"identity\":\"") + kPwnIdentity + "\"" + (fields.empty() ? "" : "," + fields) + "}";
}

std::vector<uint8_t> pwn_built(const std::string &json)
{
    std::vector<uint8_t> frame(2048);
    frame.resize(pwn::build(kPwnSession, json.data(), json.size(), frame.data(), frame.size()));
    return frame;
}

pwn::Result pwn_decode(const std::vector<uint8_t> &frame, pwn::Advert &advert)
{
    return pwn::decode(frame.data(), frame.size(), advert);
}

void test_pwnagotchi_reference_frame()
{
    const std::string json = pwn_json("\"name\":\"pip-test\"");
    const std::vector<uint8_t> reference = pwn_frame({{222, json}});
    CHECK(pwn_built(json) == reference);
    CHECK(pwn::is_candidate(reference.data(), reference.size()));

    pwn::Advert advert;
    CHECK(pwn_decode(reference, advert) == pwn::Result::Ok);
    CHECK(std::strcmp(advert.identity, kPwnIdentity) == 0);
    CHECK(std::strcmp(advert.name, "pip-test") == 0);
    CHECK(std::memcmp(advert.session_id, kPwnSession, 6) == 0);
    CHECK(advert.chunks == 1);
    CHECK(advert.payload_bytes == json.size());
    CHECK(advert.face[0] == '\0');
    CHECK(advert.pwnd_run == -1 && advert.timestamp == -1);
}

void test_pwnagotchi_stock_advert()
{
    // A stock Pwnagotchi's fields as pwngrid sends them: Go's json.Marshal sorts
    // the keys and writes < as <. Synthetic values.
    const std::string json = pwn_json(
        "\"epoch\":42,\"face\":\"(♥‿‿♥)\",\"grid_version\":\"1.10.3\",\"name\":\"pwny\\u003c3\","
        "\"policy\":{\"advertise\":true,\"ap_ttl\":120,\"associate\":true,\"bond_encounters_factor\":20000,"
        "\"bored_num_epochs\":15,\"channels\":[],\"deauth\":true,\"excited_num_epochs\":10,\"hop_recon_time\":10,"
        "\"max_inactive_scale\":2,\"max_interactions\":3,\"max_misses_for_recon\":5,\"min_recon_time\":5,"
        "\"min_rssi\":-200,\"recon_inactive_multiplier\":2,\"recon_time\":30,\"sad_num_epochs\":25,"
        "\"sta_ttl\":300,\"throttle_a\":0.4,\"throttle_d\":0.9},\"pwnd_run\":3,\"pwnd_tot\":117,"
        "\"session_id\":\"02:11:22:33:44:55\",\"timestamp\":1793000000,\"uptime\":5025,\"version\":\"2.9.2\"");
    CHECK(json.size() > 510 && json.size() < 765);  // three elements
    const std::vector<uint8_t> frame = pwn_built(json);
    CHECK(frame.size() == sizeof(kPwnHeader) + 3 * 2 + json.size());

    pwn::Advert advert;
    CHECK(pwn_decode(frame, advert) == pwn::Result::Ok);
    CHECK(advert.chunks == 3);
    CHECK(std::strcmp(advert.name, "pwny<3") == 0);
    CHECK(std::strcmp(advert.face, "(♥‿‿♥)") == 0);
    CHECK(std::strcmp(advert.version, "2.9.2") == 0);
    CHECK(std::strcmp(advert.grid_version, "1.10.3") == 0);
    CHECK(advert.pwnd_run == 3);
    CHECK(advert.pwnd_tot == 117);
    CHECK(advert.uptime_s == 5025);
    CHECK(advert.epoch == 42);
    CHECK(advert.timestamp == 1793000000);

    // Every shorter frame fails: cut inside an element it's malformed, and cut
    // between elements the JSON is incomplete.
    int ok = 0;
    for (size_t length = 0; length < frame.size(); ++length) {
        ok += pwn::decode(frame.data(), length, advert) == pwn::Result::Ok ? 1 : 0;
    }
    CHECK(ok == 0);

    // Random damage never reads out of bounds (run under -fsanitize=address
    // to check); a damaged frame rarely still passes.
    std::mt19937 random(12345);
    for (int i = 0; i < 20000; ++i) {
        std::vector<uint8_t> damaged = frame;
        const int flips = 1 + static_cast<int>(random() % 4);
        for (int f = 0; f < flips; ++f) {
            damaged[random() % damaged.size()] = static_cast<uint8_t>(random());
        }
        damaged.resize(damaged.size() - random() % 8);
        pwn::decode(damaged.data(), damaged.size(), advert);
    }
}

void test_pwnagotchi_chunks_and_text()
{
    // A UTF-8 character split across two elements comes back whole.
    std::string json = std::string("{\"identity\":\"") + kPwnIdentity + "\",\"pad\":\"";
    while (json.size() + std::strlen("\",\"name\":\"") < 254) {
        json += 'x';
    }
    json += "\",\"name\":\"";
    CHECK(json.size() == 254);
    json += "♥pip\"}";
    pwn::Advert advert;
    CHECK(pwn_decode(pwn_built(json), advert) == pwn::Result::Ok);
    CHECK(advert.chunks == 2);
    CHECK(std::strcmp(advert.name, "♥pip") == 0);

    // Other elements between the chunks are skipped; the chunks join in order.
    const std::string whole = pwn_json("\"name\":\"split\"");
    CHECK(pwn_decode(pwn_frame({{0, ""}, {222, whole.substr(0, 40)}, {3, "\x06"}, {222, whole.substr(40)}}), advert) ==
          pwn::Result::Ok);
    CHECK(std::strcmp(advert.name, "split") == 0);
    CHECK(advert.chunks == 2);

    // Long text is cut at a character boundary; control characters become '?'.
    CHECK(pwn_decode(pwn_built(pwn_json("\"name\":\"abcdefghijklmnopqrstuvwxyz01♥♥\",\"face\":\"a\\tb\"")),
                     advert) == pwn::Result::Ok);
    CHECK(std::strcmp(advert.name, "abcdefghijklmnopqrstuvwxyz01♥") == 0);
    CHECK(std::strcmp(advert.face, "a?b") == 0);

    // Counters must be whole, non-negative numbers.
    CHECK(pwn_decode(pwn_built(pwn_json("\"uptime\":12.5,\"pwnd_run\":-1,\"pwnd_tot\":\"7\",\"name\":5")), advert) ==
          pwn::Result::Ok);
    CHECK(advert.uptime_s == -1 && advert.pwnd_run == -1 && advert.pwnd_tot == -1 && advert.epoch == -1);
    CHECK(advert.name[0] == '\0');

    // Upper-case fingerprints are stored in lower case.
    std::string upper = kPwnIdentity;
    for (char &c : upper) {
        c = static_cast<char>(c >= 'a' && c <= 'f' ? c - 'a' + 'A' : c);
    }
    CHECK(pwn_decode(pwn_built("{\"identity\":\"" + upper + "\"}"), advert) == pwn::Result::Ok);
    CHECK(std::strcmp(advert.identity, kPwnIdentity) == 0);
}

// Made by pwngrid's own wifi.Pack (commit 52d5685f2cea; jayofelony's v1.11.6
// makes the same bytes) from synthetic values, with the empty radiotap header
// dropped. work/pwngrid-check/ holds the Go program; docs/PHASE2_LOG.md F3.
constexpr char kPwngridFrameHex[] =
    "80000000ffffffffffffdeadbeefdead0211223344660000000000000000000064001104deff7b2265706f6368223a34"
    "322c2266616365223a2228e299a5e280bfe280bfe299a529222c22677269645f76657273696f6e223a22312e31302e33"
    "222c226964656e74697479223a2230663165326433633462356136393738383739366135623463336432653166303066"
    "316532643363346235613639373838373936613562346333643265316630222c226e616d65223a2270776e795c753030"
    "336333222c22706f6c696379223a7b22616476657274697365223a747275652c2261705f74746c223a3132302c226173"
    "736f6369617465223a747275652c22626f6e645f656e636f756e746572735f666163746f72223a32303030302c22626f"
    "7265645f6edeff756d5f65706f636873223a31352c226368616e6e656c73223a5b5d2c22646561757468223a74727565"
    "2c22657863697465645f6e756d5f65706f636873223a31302c22686f705f7265636f6e5f74696d65223a31302c226d61"
    "785f696e6163746976655f7363616c65223a322c226d61785f696e746572616374696f6e73223a332c226d61785f6d69"
    "737365735f666f725f7265636f6e223a352c226d696e5f7265636f6e5f74696d65223a352c226d696e5f72737369223a"
    "2d3230302c227265636f6e5f696e6163746976655f6d756c7469706c696572223a322c227265636f6e5f74696d65223a"
    "33302c227361645f6e756d5f65706f636873223a3235dea62c227374615f74746c223a3330302c227468726f74746c65"
    "5f61223a302e342c227468726f74746c655f64223a302e397d2c2270776e645f72756e223a332c2270776e645f746f74"
    "223a3131372c2273657373696f6e5f6964223a2230323a31313a32323a33333a34343a3636222c2274696d657374616d"
    "70223a313739333030303030302c22757074696d65223a353032352c2276657273696f6e223a22322e392e32227d";

void test_pwnagotchi_pwngrid_frame()
{
    std::vector<uint8_t> frame;
    for (size_t i = 0; kPwngridFrameHex[i] != '\0'; i += 2) {
        frame.push_back(static_cast<uint8_t>(std::stoi(std::string(kPwngridFrameHex + i, 2), nullptr, 16)));
    }
    CHECK(frame.size() == 718);
    pwn::Advert advert;
    CHECK(pwn_decode(frame, advert) == pwn::Result::Ok);
    CHECK(advert.chunks == 3);
    CHECK(advert.payload_bytes == 676);
    CHECK(std::strcmp(advert.identity, kPwnIdentity) == 0);
    CHECK(std::strcmp(advert.name, "pwny<3") == 0);
    CHECK(std::strcmp(advert.face, "(♥‿‿♥)") == 0);
    CHECK(std::strcmp(advert.version, "2.9.2") == 0);
    CHECK(advert.pwnd_tot == 117 && advert.uptime_s == 5025 && advert.timestamp == 1793000000);
    const uint8_t session[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x66};
    CHECK(std::memcmp(advert.session_id, session, 6) == 0);

    // build() makes the same bytes from the same JSON.
    std::string json;
    for (size_t at = sizeof(kPwnHeader); at + 2 <= frame.size(); at += 2 + frame[at + 1]) {
        if (frame[at] == 222) {
            json.append(reinterpret_cast<const char *>(frame.data() + at + 2), frame[at + 1]);
        }
    }
    CHECK(json.size() == 676);
    std::vector<uint8_t> built(1024);
    built.resize(pwn::build(session, json.data(), json.size(), built.data(), built.size()));
    CHECK(built == frame);
}

void test_pwnagotchi_rejects()
{
    pwn::Advert advert;
    const std::string json = pwn_json("");
    std::vector<uint8_t> frame = pwn_frame({{222, json}});

    // Not an advertisement: another frame type, sender or receiver, or too short.
    for (const auto &[offset, value] : std::initializer_list<std::pair<size_t, uint8_t>>{
             {0, 0x50}, {0, 0x08}, {0, 0x81}, {4, 0x02}, {15, 0xac}}) {
        std::vector<uint8_t> other = frame;
        other[offset] = value;
        CHECK(!pwn::is_candidate(other.data(), other.size()));
        CHECK(pwn_decode(other, advert) == pwn::Result::NotAdvert);
    }
    CHECK(!pwn::is_candidate(frame.data(), 23));
    CHECK(pwn::decode(frame.data(), 30, advert) == pwn::Result::Malformed);

    // Elements that run past the end.
    std::vector<uint8_t> cut = pwn_frame({{222, "{\"a\":1}"}});
    cut.pop_back();
    CHECK(pwn_decode(cut, advert) == pwn::Result::Malformed);
    std::vector<uint8_t> lone = pwn_frame({});
    lone.push_back(222);
    CHECK(pwn_decode(lone, advert) == pwn::Result::Malformed);

    CHECK(pwn_decode(pwn_frame({}), advert) == pwn::Result::NoPayload);
    CHECK(pwn_decode(pwn_frame({{0, ""}, {221, "abc"}}), advert) == pwn::Result::NoPayload);
    CHECK(pwn_decode(pwn_frame({{223, "\x01"}, {222, json}}), advert) == pwn::Result::Compressed);
    CHECK(pwn_decode(pwn_frame({{226, std::string(24, '\0')}, {222, json}}), advert) == pwn::Result::Stream);

    std::vector<uint8_t> huge = pwn_frame({});
    for (int i = 0; i < 7; ++i) {  // 1785 bytes
        huge.push_back(222);
        huge.push_back(255);
        huge.insert(huge.end(), 255, ' ');
    }
    CHECK(pwn_decode(huge, advert) == pwn::Result::TooLarge);

    CHECK(pwn_decode(pwn_frame({{222, "[1,2]"}}), advert) == pwn::Result::BadJson);
    CHECK(pwn_decode(pwn_frame({{222, "{\"identity\":"}}), advert) == pwn::Result::BadJson);
    CHECK(pwn_decode(pwn_frame({{222, "{\"name\":\"no id\"}"}}), advert) == pwn::Result::NoIdentity);
    CHECK(pwn_decode(pwn_frame({{222, "{\"identity\":42}"}}), advert) == pwn::Result::NoIdentity);
    std::string short_id = std::string("{\"identity\":\"") + std::string(kPwnIdentity).substr(1) + "\"}";
    CHECK(pwn_decode(pwn_frame({{222, short_id}}), advert) == pwn::Result::NoIdentity);
    std::string bad_digit = std::string("{\"identity\":\"g") + std::string(kPwnIdentity).substr(1) + "\"}";
    CHECK(pwn_decode(pwn_frame({{222, bad_digit}}), advert) == pwn::Result::NoIdentity);

    // build() refuses what pwngrid couldn't send or what doesn't fit.
    uint8_t out[64];
    CHECK(pwn::build(kPwnSession, "", 0, out, sizeof(out)) == 0);
    CHECK(pwn::build(kPwnSession, json.data(), json.size(), out, sizeof(out)) == 0);
    const std::string too_long(pwn::kMaxPayload + 1, ' ');
    std::vector<uint8_t> big(4096);
    CHECK(pwn::build(kPwnSession, too_long.data(), too_long.size(), big.data(), big.size()) == 0);
    CHECK(pwn::result_name(pwn::Result::NoIdentity)[0] != '?');
}

// The 64-bit journal key derived from a Pwnagotchi's 64-hex identity (Stage 2):
// stable, distinct per identity, and the same whatever case decode() saw.
void test_pwn_identity_id()
{
    const uint64_t id = pwn::identity_id(kPwnIdentity);
    CHECK(id != 0);
    CHECK(pwn::identity_id(kPwnIdentity) == id);  // deterministic

    // A different identity keys differently.
    std::string other = kPwnIdentity;
    other[0] = other[0] == 'a' ? 'b' : 'a';
    CHECK(pwn::identity_id(other.c_str()) != id);

    // decode() lower-cases, so an upper-case fingerprint keys the same peer.
    std::string upper = kPwnIdentity;
    for (char &c : upper) {
        c = static_cast<char>(c >= 'a' && c <= 'f' ? c - 'a' + 'A' : c);
    }
    pwn::Advert advert;
    CHECK(pwn_decode(pwn_built("{\"identity\":\"" + upper + "\"}"), advert) == pwn::Result::Ok);
    CHECK(pwn::identity_id(advert.identity) == id);
}

// --- Setup hotspot: captive DNS and the setup form (pip_net/wire.cpp) ---------

// A DNS query for `name` (dotted) with the given type, recursion desired, and
// an EDNS OPT record in the additional section, as phones send them.
std::vector<uint8_t> dns_query(const char *name, uint16_t type, bool edns = true)
{
    std::vector<uint8_t> q = {0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, static_cast<uint8_t>(edns ? 1 : 0)};
    const char *label = name;
    while (*label != '\0') {
        const char *dot = std::strchr(label, '.');
        const size_t length = dot != nullptr ? static_cast<size_t>(dot - label) : std::strlen(label);
        q.push_back(static_cast<uint8_t>(length));
        q.insert(q.end(), label, label + length);
        label += length + (dot != nullptr ? 1 : 0);
    }
    q.push_back(0);
    q.push_back(static_cast<uint8_t>(type >> 8));
    q.push_back(static_cast<uint8_t>(type));
    q.push_back(0);
    q.push_back(1);  // class IN
    if (edns) {
        const uint8_t opt[] = {0, 0, 41, 0x05, 0xC0, 0, 0, 0, 0, 0, 0};  // root, OPT, 1472-byte UDP, no options
        q.insert(q.end(), opt, opt + sizeof(opt));
    }
    return q;
}

void test_dns_reply()
{
    const uint8_t ip[4] = {192, 168, 4, 1};
    uint8_t out[512];

    // An A question: one answer pointing at the question's name.
    std::vector<uint8_t> q = dns_query("connectivitycheck.gstatic.com", 1);
    const size_t question_end = q.size() - 11;  // without the OPT record
    size_t n = pip::net::dns_reply(q.data(), q.size(), ip, out, sizeof(out));
    CHECK(n == question_end + 16);
    CHECK(out[0] == 0x12 && out[1] == 0x34);           // same ID
    CHECK(out[2] == 0x85 && out[3] == 0x00);           // response, authoritative, RD echoed, no error
    CHECK(out[5] == 1 && out[7] == 1);                 // one question, one answer
    CHECK(out[9] == 0 && out[11] == 0);                // OPT record dropped
    CHECK(std::memcmp(out + 12, q.data() + 12, question_end - 12) == 0);
    CHECK(out[question_end] == 0xC0 && out[question_end + 1] == 12);
    CHECK(out[question_end + 3] == 1 && out[question_end + 5] == 1);  // type A, class IN
    CHECK(out[question_end + 11] == 4);
    CHECK(std::memcmp(out + question_end + 12, ip, 4) == 0);

    // AAAA (and anything else): no records, so the phone falls back to A.
    q = dns_query("captive.apple.com", 28, false);
    n = pip::net::dns_reply(q.data(), q.size(), ip, out, sizeof(out));
    CHECK(n == q.size());
    CHECK(out[7] == 0);

    // Not answered.
    q = dns_query("example.com", 1);
    CHECK(pip::net::dns_reply(q.data(), 11, ip, out, sizeof(out)) == 0);              // shorter than a header
    CHECK(pip::net::dns_reply(q.data(), q.size(), ip, out, q.size() - 1) == 0);       // reply doesn't fit
    std::vector<uint8_t> bad = q;
    bad[2] |= 0x80;  // a response
    CHECK(pip::net::dns_reply(bad.data(), bad.size(), ip, out, sizeof(out)) == 0);
    bad = q;
    bad[2] |= 0x10;  // opcode 2 (status)
    CHECK(pip::net::dns_reply(bad.data(), bad.size(), ip, out, sizeof(out)) == 0);
    bad = q;
    bad[5] = 2;  // two questions
    CHECK(pip::net::dns_reply(bad.data(), bad.size(), ip, out, sizeof(out)) == 0);
    bad = q;
    bad[12] = 0xC0;  // a compression pointer in the question
    CHECK(pip::net::dns_reply(bad.data(), bad.size(), ip, out, sizeof(out)) == 0);
    bad = q;
    bad[12] = 64;  // label longer than 63
    CHECK(pip::net::dns_reply(bad.data(), bad.size(), ip, out, sizeof(out)) == 0);
    for (size_t cut = 12; cut < q.size() - 11; ++cut) {  // every truncation of the question
        CHECK(pip::net::dns_reply(q.data(), cut, ip, out, sizeof(out)) == 0);
    }
    std::string long_name;
    for (int i = 0; i < 5; ++i) {
        long_name += std::string(60, 'a') + ".";
    }
    long_name += "com";
    q = dns_query(long_name.c_str(), 1);
    CHECK(pip::net::dns_reply(q.data(), q.size(), ip, out, sizeof(out)) == 0);  // name over 255 bytes

    // Random bytes: never more than the capacity, never out of bounds (ASan).
    std::mt19937 rng(7);
    int answered = 0;
    for (int i = 0; i < 20000; ++i) {
        std::vector<uint8_t> junk = dns_query("a.b", 1, i % 2 == 0);
        const size_t flips = 1 + rng() % 4;
        for (size_t k = 0; k < flips; ++k) {
            junk[rng() % junk.size()] = static_cast<uint8_t>(rng());
        }
        junk.resize(rng() % (junk.size() + 1));
        const size_t capacity = rng() % 64;
        const size_t length = pip::net::dns_reply(junk.data(), junk.size(), ip, out, capacity);
        CHECK(length <= capacity);
        answered += length > 0;
    }
    CHECK(answered > 0);
}

void test_setup_form()
{
    char out[33];
    const char *body = "ssidx=1&ssid=My+Home%21&pass=p%40ss%26word+1&key=&pin=123456";
    CHECK(pip::net::form_value(body, "ssid", out, sizeof(out)) && std::strcmp(out, "My Home!") == 0);
    CHECK(pip::net::form_value(body, "pass", out, sizeof(out)) && std::strcmp(out, "p@ss&word 1") == 0);
    CHECK(pip::net::form_value(body, "key", out, sizeof(out)) && out[0] == '\0');
    CHECK(pip::net::form_value(body, "pin", out, sizeof(out)) && std::strcmp(out, "123456") == 0);
    CHECK(!pip::net::form_value(body, "missing", out, sizeof(out)));
    CHECK(pip::net::form_value("a=%4", "a", out, sizeof(out)) && std::strcmp(out, "%4") == 0);  // not an escape
    CHECK(!pip::net::form_value("a=x%00y", "a", out, sizeof(out)) && out[0] == '\0');           // NUL
    char small[4];
    CHECK(!pip::net::form_value("a=abcd", "a", small, sizeof(small)));
    CHECK(small[0] == '\0' && small[3] == '\0');  // wiped

    CHECK(pip::net::check_wifi("Home", "") == nullptr);  // an open network
    CHECK(pip::net::check_wifi("Home", "12345678") == nullptr);
    CHECK(pip::net::check_wifi("", "12345678") != nullptr);
    CHECK(pip::net::check_wifi("Home", "1234567") != nullptr);
    CHECK(pip::net::check_wifi("Home", std::string(64, 'x').c_str()) != nullptr);
    CHECK(pip::net::check_wifi(std::string(33, 'x').c_str(), "12345678") != nullptr);

    CHECK(pip::net::check_key("", true) == nullptr);
    CHECK(pip::net::check_key("sk-proj-test_only-xy", true) == nullptr);  // 20 characters: the shortest accepted
    CHECK(pip::net::check_key("sk-proj-test_only", true) != nullptr);
    CHECK(pip::net::check_key("sk-short", true) != nullptr);
    CHECK(pip::net::check_key("pk-abcdefghijklmnopqrstuvwxyz", true) != nullptr);
    CHECK(pip::net::check_key("sk-abcdefghijklmnop qrstuvwxyz", true) != nullptr);
    // A bridge token: the bridge's own shape, or anything plain enough.
    CHECK(pip::net::check_key("", false) == nullptr);
    CHECK(pip::net::check_key("abcd-efgh-jkmn-pqrs", false) == nullptr);
    CHECK(pip::net::check_key("ABCDefgh", false) == nullptr);
    CHECK(pip::net::check_key("abc-def", false) != nullptr);  // too short
    CHECK(pip::net::check_key("abcd efgh", false) != nullptr);
    CHECK(pip::net::check_key("abcd/efgh+jkmn", false) != nullptr);
    char typed[40] = " abcd efgh-jkmn\tpqrs \n";
    pip::net::tidy_key(typed);
    CHECK(std::strcmp(typed, "abcdefgh-jkmnpqrs") == 0);

    char hint[12];
    pip::net::key_hint("sk-test-hint-wxyz", hint, sizeof(hint));
    CHECK(std::strcmp(hint, "…wxyz") == 0);
}

void test_shell_settings()
{
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    using Request = pip::ui::Shell::NetRequest;
    pip::ui::NetView net;
    net.revision = 1;
    net.ready = true;
    shell.set_net(net);
    shell.render(f.canvas);
    namespace ui = pip::ui;
    using pip::gfx::Turn;
    const auto tap_id = [&](int id, uint32_t at) {
        CHECK(shell.targets().index_of(id) >= 0);
        shell.handle(tap_target(shell, id, Turn::Landscape), at);
        shell.render(f.canvas);
    };
    shell.handle(tap(700, 440), 100);  // the Settings tab
    CHECK(shell.tab() == ui::Tab::Settings);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    // The list (the user's choice, 2026-11-23): a row per section.
    CHECK(shell.settings_page() == ui::SettingsPage::List);
    for (int id : {ui::kTargetNetworks, ui::kTargetClockPage, ui::kTargetScreen, ui::kTargetVoicePage,
                   ui::kTargetPhonePage, ui::kTargetAboutPage}) {
        CHECK(shell.targets().index_of(id) >= 0);
    }
    CHECK(shell.targets().index_of(ui::kTargetWifiSetup) < 0);  // on the Wi-Fi page now
    CHECK(shell.take_net_request() == Request::None);

    // The Wi-Fi page: nothing saved, so Add Wi-Fi and Back only; the status
    // strip's title goes back to the list.
    tap_id(ui::kTargetNetworks, 150);
    CHECK(shell.settings_page() == ui::SettingsPage::Wifi);
    CHECK(shell.status().title_is_back && std::strcmp(shell.status().title, "← Settings") == 0);
    CHECK(shell.targets().index_of(ui::kTargetWifiForget) < 0);

    // Set up: a request, then the hotspot's screen once the service reports it.
    tap_id(ui::kTargetWifiSetup, 200);
    CHECK(shell.take_net_request() == Request::StartSetup);
    CHECK(shell.take_net_request() == Request::None);
    net.revision = 2;
    net.activity = ui::NetActivity::Setup;
    std::snprintf(net.hotspot, sizeof(net.hotspot), "Blip-ab3k");
    std::snprintf(net.passphrase, sizeof(net.passphrase), "abcd-efgh-jkmn");
    std::snprintf(net.pin, sizeof(net.pin), "123456");
    std::snprintf(net.setup_line, sizeof(net.setup_line), "Waiting for your details on the page.");
    shell.set_net(net);
    CHECK(shell.pending_hint() == ui::RefreshHint::Page);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(ui::kTargetSetupCancel) >= 0);
    shell.set_net(net);  // same revision: nothing to redraw
    CHECK(shell.pending_hint() == ui::RefreshHint::None);

    // Elsewhere, setup shows as a pill (not one that opens anything); Cancel stops it.
    shell.handle(tap(100, 440), 300);
    CHECK(shell.tab() == ui::Tab::Companion);
    shell.render(f.canvas);
    CHECK(shell.status().job != nullptr && !shell.status().job_is_target);
    CHECK(shell.targets().index_of(ui::kTargetStatusPill) < 0);
    shell.handle(tap(700, 440), 400);
    shell.render(f.canvas);
    shell.handle(tap(690, 348), 500);
    CHECK(shell.take_net_request() == Request::StopSetup);

    // Saved (two networks, names made up).
    net.revision = 3;
    net.activity = ui::NetActivity::Off;
    net.wifi_saved = true;
    std::snprintf(net.networks[0], sizeof(net.networks[0]), "HomeNet");
    std::snprintf(net.networks[2], sizeof(net.networks[2]), "PhoneSpot");
    net.synced_at = 1793811709;
    shell.set_net(net);
    shell.render(f.canvas);
    // Leaving the tab (for Companion, above) left the Wi-Fi page: back to the list.
    CHECK(shell.settings_page() == ui::SettingsPage::List);
    // Tapping the Settings tab again on a page returns to the list too.
    tap_id(ui::kTargetScreen, 520);
    CHECK(shell.settings_page() == ui::SettingsPage::Screen);
    shell.handle(tap(700, 440), 550);
    CHECK(shell.settings_page() == ui::SettingsPage::List);
    shell.render(f.canvas);

    // The Clock page: Sync clock, and the time zone's Change.
    tap_id(ui::kTargetClockPage, 600);
    CHECK(shell.settings_page() == ui::SettingsPage::Clock);
    tap_id(ui::kTargetClockSync, 610);
    CHECK(shell.take_net_request() == Request::SyncClock);
    CHECK(shell.targets().index_of(ui::kTargetZoneChange) >= 0);
    tap_id(ui::kTargetClockBack, 620);
    CHECK(shell.settings_page() == ui::SettingsPage::List);

    // The Wi-Fi page: one Forget per saved network, each asking first, and Forget all.
    tap_id(ui::kTargetNetworks, 700);
    CHECK(shell.take_net_request() == Request::None);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(ui::kTargetNetworkForget + 0) >= 0);
    CHECK(shell.targets().index_of(ui::kTargetNetworkForget + 1) < 0);
    CHECK(shell.targets().index_of(ui::kTargetNetworkForget + 2) >= 0);
    CHECK(shell.targets().index_of(ui::kTargetClockSync) < 0);
    tap_id(ui::kTargetNetworkForget + 2, 800);  // Forget, on the second row (slot 2)
    CHECK(shell.take_net_request() == Request::None);
    tap_id(ui::kTargetForgetCancel, 900);
    CHECK(shell.take_net_request() == Request::None);
    tap_id(ui::kTargetNetworkForget + 2, 1000);
    tap_id(ui::kTargetForgetConfirm, 1100);
    CHECK(shell.take_net_request() == Request::ForgetNetwork && shell.forget_slot() == 2);
    tap_id(ui::kTargetWifiForget, 1200);  // Forget all
    tap_id(ui::kTargetForgetConfirm, 1300);
    CHECK(shell.take_net_request() == Request::Forget);
    tap_id(ui::kTargetNetworksBack, 1400);
    CHECK(shell.settings_page() == ui::SettingsPage::List);

    // Syncing: no Sync target on the Clock page while it runs.
    net.revision = 4;
    net.activity = ui::NetActivity::Syncing;
    shell.set_net(net);
    shell.render(f.canvas);
    tap_id(ui::kTargetClockPage, 1500);
    CHECK(shell.targets().index_of(ui::kTargetClockSync) < 0);
    shell.handle(hold(Button::Up), 1600);  // holding Up goes back
    CHECK(shell.settings_page() == ui::SettingsPage::List);
    shell.render(f.canvas);

    // About: what main says, and Back.
    ui::AboutInfo about;
    about.firmware = "test-1.0";
    about.millivolts = 3950;
    about.usb = true;
    about.card = true;
    shell.set_about(about);
    tap_id(ui::kTargetAboutPage, 1700);
    CHECK(shell.settings_page() == ui::SettingsPage::About);
    CHECK(is_mono(f.canvas));
    tap_id(ui::kTargetAboutBack, 1800);
    CHECK(shell.settings_page() == ui::SettingsPage::List);

    // Storage unavailable: the list stays, but its pages have nothing to start.
    net = ui::NetView();
    net.revision = 5;
    shell.set_net(net);
    shell.render(f.canvas);
    tap_id(ui::kTargetNetworks, 1900);
    CHECK(shell.targets().index_of(ui::kTargetWifiSetup) < 0);
    shell.handle(hold(Button::Up), 2000);
    shell.render(f.canvas);
    tap_id(ui::kTargetPhonePage, 2100);
    CHECK(shell.targets().index_of(ui::kTargetPhoneOpen) < 0);
    CHECK(shell.targets().index_of(ui::kTargetWifiSetup) < 0);
    CHECK(shell.targets().index_of(ui::kTargetPhoneBack) >= 0);
}

// --- Notes and lists (pip_notes) and the Notes tool ---------------------------

namespace notes = pip::notes;

notes::Edit make_edit(notes::Op op, uint32_t entry = 0, uint32_t item = 0, const char *text = nullptr,
                      int done = -1, const char *title = "")
{
    notes::Edit edit;
    edit.op = op;
    edit.entry = entry;
    edit.item = item;
    edit.title = title;
    if (text != nullptr) {
        edit.text = text;
        edit.has_text = true;
    }
    edit.done = done;
    return edit;
}

void test_notes_text()
{
    CHECK(notes::clean("  milk \t and\neggs  ", 60, false) == "milk   and eggs");
    CHECK(notes::clean("line one\r\nline two\n\n", 60, true) == "line one\nline two");
    CHECK(notes::clean("a\x01" "b\x7f" "c", 60, false) == "abc");
    CHECK(notes::clean("caf\xc3\xa9", 60, false) == "caf\xc3\xa9");          // é kept
    CHECK(notes::clean("bad\xff" "byte", 60, false) == "bad?byte");
    CHECK(notes::clean("over\xc0\xaflong", 60, false) == "over??long");      // an overlong '/'
    CHECK(notes::clean("c1\xc2\x85" "x", 60, false) == "c1?" "?x");           // C1 control (NEL)
    CHECK(notes::clean("\xed\xa0\x80", 60, false) == "???");                 // a surrogate
    CHECK(notes::clean("abcd\xc3\xa9", 5, false) == "abcd");                 // not cut inside é
    CHECK(notes::clean("abc  defg", 5, false) == "abc");                     // and trimmed after the cut
    CHECK(notes::clean(" \n ", 60, true).empty());
}

void test_notes_edits()
{
    notes::Book book;
    uint32_t list = 0;
    CHECK(notes::apply(book, make_edit(notes::Op::AddList, 0, 0, nullptr, -1, " Shopping "), 100, &list));
    CHECK(list == 1 && book.entries.size() == 1 && book.entries[0].title == "Shopping");
    CHECK(book.seq == 1);
    CHECK(notes::apply(book, make_edit(notes::Op::AddItems, list, 0, "milk\n\n  eggs \nrice"), 101));
    const notes::Entry *shopping = notes::find(book, list);
    CHECK(shopping != nullptr && shopping->items.size() == 3);
    CHECK(shopping->items[1].text == "eggs" && shopping->updated_at == 101);
    const uint32_t eggs = shopping->items[1].id;
    CHECK(notes::apply(book, make_edit(notes::Op::SetItem, list, eggs, nullptr, 1), 102));
    CHECK(notes::open_items(*notes::find(book, list)) == 2);
    CHECK(notes::apply(book, make_edit(notes::Op::SetItem, list, eggs, "free-range eggs"), 103));
    CHECK(notes::find(book, list)->items[1].text == "free-range eggs" && notes::find(book, list)->items[1].done);

    uint32_t note = 0;
    CHECK(notes::apply(book, make_edit(notes::Op::AddNote, 0, 0, "Water the plants.\nCall back.", -1, ""), 104,
                       &note));
    CHECK(notes::find(book, note)->title == "New note");
    CHECK(notes::find(book, note)->body == "Water the plants.\nCall back.");

    // Refused, changing nothing.
    const uint32_t seq = book.seq;
    CHECK(!notes::apply(book, make_edit(notes::Op::AddItems, note, 0, "x"), 105));      // a note isn't a list
    CHECK(!notes::apply(book, make_edit(notes::Op::SetBody, list, 0, "x"), 105));       // a list isn't a note
    CHECK(!notes::apply(book, make_edit(notes::Op::AddItems, list, 0, " \n "), 105));   // nothing to add
    CHECK(!notes::apply(book, make_edit(notes::Op::SetItem, list, 999, nullptr, 1), 105));
    CHECK(!notes::apply(book, make_edit(notes::Op::SetItem, list, eggs, "  "), 105));   // empty text
    CHECK(!notes::apply(book, make_edit(notes::Op::Rename, 999, 0, nullptr, -1, "x"), 105));
    CHECK(!notes::apply(book, make_edit(notes::Op::Rename, list, 0, nullptr, -1, " "), 105));
    CHECK(!notes::apply(book, make_edit(notes::Op::RemoveItem, list, 999), 105));
    CHECK(book.seq == seq);

    CHECK(notes::apply(book, make_edit(notes::Op::ClearDone, list), 106));
    CHECK(notes::find(book, list)->items.size() == 2);
    CHECK(!notes::apply(book, make_edit(notes::Op::ClearDone, list), 107));  // nothing ticked
    CHECK(notes::apply(book, make_edit(notes::Op::RemoveEntry, note), 108));
    CHECK(notes::find(book, note) == nullptr && book.entries.size() == 1);

    // Limits.
    notes::Book full;
    for (size_t i = 0; i < notes::kMaxEntries; ++i) {
        CHECK(notes::apply(full, make_edit(notes::Op::AddList), 1));
    }
    CHECK(!notes::apply(full, make_edit(notes::Op::AddNote), 1));
    std::string many;
    for (int i = 0; i < 250; ++i) {
        many += "item " + std::to_string(i) + "\n";
    }
    CHECK(notes::apply(full, make_edit(notes::Op::AddItems, 1, 0, many.c_str()), 1));
    CHECK(notes::find(full, 1)->items.size() == notes::kMaxItems);
    CHECK(!notes::apply(full, make_edit(notes::Op::AddItems, 1, 0, "one more"), 1));
    CHECK(notes::apply(full, make_edit(notes::Op::Rename, 1, 0, nullptr, -1, std::string(100, 'x').c_str()), 1));
    for (uint32_t list = 2; list <= 6; ++list) {
        notes::apply(full, make_edit(notes::Op::AddItems, list, 0, many.c_str()), 1);
    }
    size_t total = 0;
    for (const notes::Entry &entry : full.entries) {
        total += entry.items.size();
    }
    CHECK(total == notes::kMaxTotalItems);
    CHECK(!notes::apply(full, make_edit(notes::Op::AddItems, 7, 0, "one more"), 1));
    CHECK(notes::find(full, 1)->title.size() == notes::kMaxTitleBytes);
}

void test_notes_json()
{
    notes::Book book;
    uint32_t list = 0;
    notes::apply(book, make_edit(notes::Op::AddList, 0, 0, nullptr, -1, "Shopping \"weekly\""), 100, &list);
    notes::apply(book, make_edit(notes::Op::AddItems, list, 0, "milk\neggs"), 101);
    notes::apply(book, make_edit(notes::Op::SetItem, list, notes::find(book, list)->items[0].id, nullptr, 1), 102);
    notes::apply(book, make_edit(notes::Op::AddNote, 0, 0, "Line 1\nLine 2 é", -1, "Ideas"), 103);

    const std::string json = notes::to_json(book);
    notes::Book back;
    CHECK(notes::from_json(json, back));
    CHECK(back.seq == book.seq && back.next_id == book.next_id && back.entries.size() == 2);
    CHECK(back.entries[0].title == "Shopping \"weekly\"" && back.entries[0].items.size() == 2);
    CHECK(back.entries[0].items[0].done && !back.entries[0].items[1].done);
    CHECK(back.entries[1].kind == notes::Kind::Note && back.entries[1].body == "Line 1\nLine 2 é");
    CHECK(notes::to_json(back) == json);

    CHECK(!notes::from_json("", back));
    CHECK(!notes::from_json("{\"v\":2,\"seq\":1,\"entries\":[]}", back));  // unknown version
    CHECK(!notes::from_json("{\"v\":1,\"entries\":[]}", back));             // no seq
    CHECK(!notes::from_json(json.substr(0, json.size() / 2), back));       // truncated

    // Repairs: duplicate and zero ids, unknown kinds and empty items are dropped;
    // next_id moves past every id; the largest id leaves nothing to allocate.
    CHECK(notes::from_json("{\"v\":1,\"seq\":4,\"next_id\":2,\"entries\":["
                           "{\"id\":7,\"kind\":\"list\",\"title\":\"A\",\"items\":["
                           "{\"id\":8,\"text\":\"x\"},{\"id\":8,\"text\":\"dup\"},{\"id\":9,\"text\":\"  \"}]},"
                           "{\"id\":7,\"kind\":\"note\",\"title\":\"dup\"},"
                           "{\"id\":0,\"kind\":\"note\"},{\"id\":10,\"kind\":\"poem\"},"
                           "{\"id\":11,\"kind\":\"note\",\"title\":\"\",\"body\":3}]}",
                           back));
    CHECK(back.entries.size() == 2 && back.entries[0].items.size() == 1);
    CHECK(back.entries[1].title == "New note" && back.entries[1].body.empty());
    CHECK(back.next_id == 12);
    CHECK(notes::from_json("{\"v\":1,\"seq\":1,\"entries\":[{\"id\":4294967295,\"kind\":\"list\"}]}", back));
    CHECK(back.next_id == 0 && !notes::apply(back, make_edit(notes::Op::AddList), 1));

    // The newest valid copy wins.
    notes::Book older = book;
    older.seq = 1;
    notes::Book loaded;
    CHECK(notes::load_newest({notes::to_json(older), "", json, "{broken"}, loaded) == 2);
    CHECK(loaded.seq == book.seq);
    CHECK(notes::load_newest({"", "{broken"}, loaded) == -1 && loaded.seq == book.seq);

    // Random damage: never a crash, and whatever loads keeps to the limits.
    std::mt19937 rng(11);
    for (int i = 0; i < 3000; ++i) {
        std::string damaged = json;
        for (int k = 0; k < 3; ++k) {
            damaged[rng() % damaged.size()] = static_cast<char>(rng());
        }
        notes::Book parsed;
        if (notes::from_json(damaged, parsed)) {
            CHECK(parsed.entries.size() <= notes::kMaxEntries);
            for (const notes::Entry &entry : parsed.entries) {
                CHECK(entry.id != 0 && !entry.title.empty() && entry.title.size() <= notes::kMaxTitleBytes);
            }
            notes::Book again;
            CHECK(notes::from_json(notes::to_json(parsed), again));
        }
    }
}

void test_notes_parse_edit()
{
    notes::Edit edit;
    CHECK(notes::parse_edit("{\"op\":\"add_items\",\"entry\":3,\"text\":\"milk\\neggs\"}", edit));
    CHECK(edit.op == notes::Op::AddItems && edit.entry == 3 && edit.text == "milk\neggs");
    CHECK(notes::parse_edit("{\"op\":\"set_item\",\"entry\":3,\"item\":7,\"done\":true}", edit));
    CHECK(edit.op == notes::Op::SetItem && edit.item == 7 && edit.done == 1 && !edit.has_text);
    CHECK(notes::parse_edit("{\"op\":\"add_note\",\"title\":\"T\",\"text\":\"B\"}", edit));
    CHECK(edit.op == notes::Op::AddNote && edit.title == "T" && edit.text == "B");
    CHECK(notes::parse_edit("{\"op\":\"remove_entry\",\"entry\":1}", edit));
    CHECK(!notes::parse_edit("{\"op\":\"explode\"}", edit));
    CHECK(!notes::parse_edit("{\"op\":\"rename\",\"title\":\"x\"}", edit));                   // no entry
    CHECK(!notes::parse_edit("{\"op\":\"remove_entry\",\"entry\":1.5}", edit));
    CHECK(!notes::parse_edit("{\"op\":\"remove_entry\",\"entry\":-1}", edit));
    CHECK(!notes::parse_edit("{\"op\":\"set_item\",\"entry\":1,\"item\":2}", edit));          // nothing to change
    CHECK(!notes::parse_edit("{\"op\":\"set_item\",\"entry\":1,\"item\":2,\"done\":1}", edit));  // not a bool
    CHECK(!notes::parse_edit("{\"op\":\"add_items\",\"entry\":1}", edit));                     // no text
    CHECK(!notes::parse_edit("[\"op\"]", edit));
    CHECK(!notes::parse_edit("{\"op\":\"add_list\"", edit));
}

notes::Book sample_book()
{
    notes::Book book;
    uint32_t id = 0;
    notes::apply(book, make_edit(notes::Op::AddNote, 0, 0,
                                 "Ideas for the weekend: walk along the river, try the new bakery, and finally fix "
                                 "the bike's back brake.\nCall the library about the hold.\n\nTo pack: rain jacket, "
                                 "flask, the small notebook, spare batteries for the head torch, a map.",
                                 -1, "Weekend"),
                 1);
    for (const char *title : {"Hardware store", "Birthday", "Garden", "Books to read"}) {
        notes::apply(book, make_edit(notes::Op::AddList, 0, 0, nullptr, -1, title), 2, &id);
        notes::apply(book, make_edit(notes::Op::AddItems, id, 0, "one\ntwo"), 2);
    }
    notes::apply(book, make_edit(notes::Op::AddList, 0, 0, nullptr, -1, "Shopping"), 3, &id);
    notes::apply(book,
                 make_edit(notes::Op::AddItems, id, 0,
                           "Milk\nEggs (a dozen)\nRice\nOat biscuits\nCoffee beans, medium roast\nLemons\nBin bags"),
                 3);
    const notes::Entry *shopping = notes::find(book, id);
    notes::apply(book, make_edit(notes::Op::SetItem, id, shopping->items[1].id, nullptr, 1), 4);
    notes::apply(book, make_edit(notes::Op::SetItem, id, shopping->items[3].id, nullptr, 1), 4);
    return book;
}

void test_shell_notes()
{
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    using Request = pip::ui::Shell::NetRequest;
    shell.render(f.canvas);
    shell.handle(tap(300, 440), 100);  // Tools
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetToolBase + pip::ui::kToolNotes) < 0);  // not attached yet

    notes::Book book;
    shell.attach_notes(book);
    shell.handle(tap(300, 440), 200);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolNotes, pip::gfx::Turn::Landscape), 300);  // the Notes tile
    CHECK(shell.tool() == pip::ui::Shell::Tool::Notes);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesPhone) >= 0);
    shell.handle(tap(670, 84), 400);  // Edit on phone
    CHECK(shell.take_net_request() == Request::OpenPortal);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesPhoneStop) >= 0);  // joining: Stop instead
    pip::ui::NetView net;
    net.revision = 1;
    net.activity = pip::ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "123456");
    shell.set_net(net);
    shell.render(f.canvas);
    shell.handle(tap(716, 147), 500);  // Stop
    CHECK(shell.take_net_request() == Request::ClosePortal);
    net.revision = 2;
    net.activity = pip::ui::NetActivity::Off;
    net.address[0] = '\0';
    shell.set_net(net);

    // Edits arrive from the phone: six entries, so the index has two pages.
    book = sample_book();
    shell.notes_updated();
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesRowBase + 4) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesDown) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesUp) < 0);
    shell.handle(tap(518, 84), 600);  // page down: the oldest entry, the note
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesRowBase + 1) < 0);
    shell.handle(tap(400, 144), 700);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesDown) < 0);  // the note fits on one page
    shell.handle(tap(100, 26), 800);  // ← Notes
    CHECK(shell.tool() == pip::ui::Shell::Tool::Notes);
    shell.render(f.canvas);
    shell.handle(tap(446, 84), 900);  // page up
    shell.render(f.canvas);

    // The newest list: tick an item, clear ticked items after confirming.
    shell.handle(tap(400, 144), 1000);
    shell.render(f.canvas);
    const notes::Entry &shopping = book.entries.back();
    CHECK(shopping.title == "Shopping");
    CHECK(!shopping.items[0].done);
    shell.handle(tap(400, 144), 1100);
    CHECK(shopping.items[0].done);
    CHECK(shell.take_notes_changed());
    CHECK(!shell.take_notes_changed());
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::Small);
    shell.render(f.canvas);
    shell.handle(tap(680, 84), 1200);  // Clear ticked
    shell.render(f.canvas);
    shell.handle(tap(550, 84), 1300);  // Cancel
    CHECK(book.entries.back().items.size() == 7);
    shell.render(f.canvas);
    shell.handle(tap(680, 84), 1400);
    shell.render(f.canvas);
    shell.handle(tap(706, 84), 1500);  // Clear
    CHECK(book.entries.back().items.size() == 4);
    CHECK(shell.take_notes_changed());

    // The phone deletes the open list: back to the index.
    notes::apply(book, make_edit(notes::Op::RemoveEntry, book.entries.back().id), 5);
    shell.notes_updated();
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::Page);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesPhone) >= 0);
}

// --- Environment (pip_env) and its screen --------------------------------------------

// Real Open-Meteo replies for Berlin (the example place in Open-Meteo's own
// documentation), fetched 2026-11-05.
const char kForecastBerlin[] = R"JSON({"latitude":52.512604,"longitude":13.419517,"generationtime_ms":0.4227161407470703,"utc_offset_seconds":3600,"timezone":"Europe/Berlin","timezone_abbreviation":"GMT+1","elevation":38.0,"current_units":{"time":"iso8601","interval":"seconds","temperature_2m":"°C","relative_humidity_2m":"%","weather_code":"wmo code","wind_speed_10m":"km/h"},"current":{"time":"2026-11-05T22:45","interval":900,"temperature_2m":4.3,"relative_humidity_2m":90,"weather_code":0,"wind_speed_10m":5.1},"daily_units":{"time":"iso8601","weather_code":"wmo code","temperature_2m_max":"°C","temperature_2m_min":"°C","precipitation_probability_max":"%"},"daily":{"time":["2026-11-05","2026-11-06","2026-11-07"],"weather_code":[2,45,3],"temperature_2m_max":[10.2,7.2,7.2],"temperature_2m_min":[3.9,1.4,1.5],"precipitation_probability_max":[0,0,0]}})JSON";
const char kPlaceBerlin[] = R"JSON({"results":[{"id":2950159,"name":"Berlin","latitude":52.52437,"longitude":13.41053,"elevation":74.0,"feature_code":"PPLC","country_code":"DE","admin1_id":2950157,"admin3_id":6547383,"admin4_id":6547539,"timezone":"Europe/Berlin","population":3426354,"postcodes":["10967","13347"],"country_id":2921044,"country":"Germany","admin1":"State of Berlin","admin3":"Berlin, Stadt","admin4":"Berlin"}],"generationtime_ms":0.12552738})JSON";

void test_weather()
{
    namespace env = pip::env;
    env::Weather weather;
    CHECK(env::parse_forecast(kForecastBerlin, env::Units::Celsius, 1793913000, weather));
    CHECK(weather.valid && weather.as_of == 1793913000 && weather.utc_offset_s == 3600);
    CHECK(std::fabs(weather.temperature - 4.3f) < 0.01f && weather.humidity == 90 && weather.code == 0);
    CHECK(std::fabs(weather.wind - 5.1f) < 0.01f);
    CHECK(weather.day_count == 3);
    CHECK(weather.days[0].year == 2026 && weather.days[0].month == 11 && weather.days[0].day == 5);
    CHECK(weather.days[0].code == 2 && weather.days[1].code == 45 && weather.days[0].rain_chance == 0);
    CHECK(std::fabs(weather.days[0].max - 10.2f) < 0.01f && std::fabs(weather.days[1].min - 1.4f) < 0.01f);

    // The cache keeps everything, units included.
    env::Weather cached;
    weather.units = env::Units::Fahrenheit;
    CHECK(env::from_json(env::to_json(weather), cached));
    CHECK(cached.valid && cached.as_of == weather.as_of && cached.units == env::Units::Fahrenheit);
    CHECK(cached.day_count == 3 && cached.days[2].day == 7 && cached.utc_offset_s == 3600);
    CHECK(std::fabs(cached.temperature - weather.temperature) < 0.01f);
    CHECK(!env::from_json(kForecastBerlin, cached));  // not a cache: no version or time

    // Refused or trimmed.
    CHECK(!env::parse_forecast("", env::Units::Celsius, 1, weather));
    CHECK(!env::parse_forecast("{\"current\":{\"temperature_2m\":\"warm\"},\"daily\":{}}", env::Units::Celsius, 1,
                               weather));
    CHECK(!env::parse_forecast("{\"current\":{\"temperature_2m\":4}}", env::Units::Celsius, 1, weather));
    CHECK(!env::parse_forecast("{\"current\":{\"temperature_2m\":900},\"daily\":{}}", env::Units::Celsius, 1,
                               weather));
    CHECK(env::parse_forecast("{\"current\":{\"temperature_2m\":4,\"weather_code\":1000},\"daily\":{\"time\":"
                              "[\"2026-11-05\",\"bad\"],\"temperature_2m_max\":[5,6],\"temperature_2m_min\":[1,2]}}",
                              env::Units::Celsius, 1, weather));
    CHECK(weather.day_count == 1 && weather.code == -1 && weather.humidity == -1 && weather.days[0].code == -1);
    std::mt19937 rng(5);
    const std::string original = kForecastBerlin;
    for (int i = 0; i < 3000; ++i) {
        std::string damaged = original;
        for (int k = 0; k < 3; ++k) {
            damaged[rng() % damaged.size()] = static_cast<char>(rng());
        }
        env::Weather parsed;
        if (env::parse_forecast(damaged, env::Units::Celsius, 1, parsed)) {
            CHECK(parsed.day_count >= 0 && parsed.day_count <= env::kDays);
        }
    }

    env::Place place;
    CHECK(env::parse_place(kPlaceBerlin, place));
    CHECK(place.label == "Berlin, State of Berlin, Germany");
    CHECK(std::fabs(place.latitude - 52.52437) < 1e-6 && std::fabs(place.longitude - 13.41053) < 1e-6);
    CHECK(!env::parse_place("{\"generationtime_ms\":0.1}", place));  // no match
    CHECK(!env::parse_place("{\"results\":[{\"name\":\"X\",\"latitude\":95,\"longitude\":0}]}", place));

    CHECK(env::forecast_url(52.52, 13.41, env::Units::Celsius).find("latitude=52.5200&longitude=13.4100") !=
          std::string::npos);
    CHECK(env::forecast_url(1, 2, env::Units::Celsius).find("fahrenheit") == std::string::npos);
    CHECK(env::forecast_url(1, 2, env::Units::Fahrenheit).find("temperature_unit=fahrenheit&wind_speed_unit=mph") !=
          std::string::npos);
    const std::string search = env::place_search_url("S\xc3\xa3o Paulo & co");
    CHECK(search.find("name=S%C3%A3o%20Paulo%20%26%20co") != std::string::npos);

    CHECK(std::strcmp(env::describe(45), "Fog") == 0 && env::describe(4)[0] == '\0');
    env::Indoor indoor;
    CHECK(env::comfort(indoor)[0] == '\0');
    indoor.valid = true;
    indoor.celsius = 21.5f;
    indoor.humidity = 45;
    CHECK(std::strcmp(env::comfort(indoor), "Comfortable") == 0);
    indoor.humidity = 25;
    CHECK(std::strcmp(env::comfort(indoor), "A bit dry") == 0);
    indoor.celsius = 15;
    CHECK(std::strcmp(env::comfort(indoor), "Chilly") == 0);
    CHECK(std::fabs(env::to_units(21.5f, env::Units::Fahrenheit) - 70.7f) < 0.01f);
}

void test_shell_environment()
{
    namespace env = pip::env;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    using Request = pip::ui::Shell::NetRequest;
    shell.set_wall_clock(1793913000, true);
    pip::ui::NetView net;
    net.revision = 1;
    net.ready = true;
    shell.set_net(net);
    shell.render(f.canvas);
    shell.handle(tap(300, 440), 100);  // Tools
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolEnvironment, pip::gfx::Turn::Landscape), 200);  // the Environment tile
    CHECK(shell.environment_open());
    CHECK(shell.take_net_request() == Request::None);  // no Wi-Fi or place: nothing to fetch
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetEnvPlace) < 0);  // no Wi-Fi: set it up first

    // A place but stale weather: opening the tool asks for a sync.
    net.revision = 2;
    net.wifi_saved = true;
    std::snprintf(net.place, sizeof(net.place), "Berlin, State of Berlin, Germany");
    shell.set_net(net);
    shell.handle(click(Button::Up), 300);
    shell.handle(tap(100, 26), 400);  // ← Tools
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolEnvironment, pip::gfx::Turn::Landscape), 500);  // the Environment tile
    CHECK(shell.take_net_request() == Request::SyncClock);

    // Fresh weather: no new fetch on opening; Refresh and Change place still work.
    env::Weather weather;
    CHECK(env::parse_forecast(kForecastBerlin, env::Units::Celsius, 1793913000, weather));
    shell.set_weather(weather);
    env::Indoor indoor;
    indoor.valid = true;
    indoor.celsius = 21.4f;
    indoor.humidity = 48;
    shell.set_indoor(indoor);
    CHECK(shell.pending_hint() != pip::ui::RefreshHint::None);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    shell.set_indoor(indoor);  // the same reading: nothing to redraw
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::None);
    shell.handle(tap(100, 26), 600);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolEnvironment, pip::gfx::Turn::Landscape), 700);  // the Environment tile
    CHECK(shell.take_net_request() == Request::None);
    shell.render(f.canvas);
    shell.handle(tap(108, 362), 800);  // Refresh
    CHECK(shell.take_net_request() == Request::SyncClock);
    shell.handle(tap(304, 362), 900);  // Change place
    CHECK(shell.take_net_request() == Request::OpenPortal);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetEnvPhoneStop) >= 0);  // joining: Stop
    shell.handle(tap(716, 362), 1000);
    CHECK(shell.take_net_request() == Request::ClosePortal);
}


void test_shell_local_time()
{
    namespace env = pip::env;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    using Request = pip::ui::Shell::NetRequest;
    shell.set_wall_clock(1793974340, true);
    env::History history;
    env::clear(history);
    shell.attach_history(history);
    pip::ui::NetView net;
    net.revision = 1;
    net.ready = true;
    shell.set_net(net);

    // Settings' Clock page: no Wi-Fi, so no way to set the zone from here.
    namespace ui = pip::ui;
    shell.render(f.canvas);
    shell.handle(tap(700, 440), 100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetClockPage, pip::gfx::Turn::Landscape), 110);
    shell.render(f.canvas);
    CHECK(shell.settings_page() == ui::SettingsPage::Clock);
    CHECK(shell.targets().index_of(ui::kTargetZoneChange) < 0);
    net.revision = 2;
    net.wifi_saved = true;
    shell.set_net(net);
    CHECK(shell.pending_hint() != ui::RefreshHint::None);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetZoneChange) >= 0);
    // Set opens the Phone page and starts it; Back returns to the Clock page.
    shell.handle(tap_target(shell, ui::kTargetZoneChange, pip::gfx::Turn::Landscape), 200);
    CHECK(shell.take_net_request() == Request::OpenPortal);
    CHECK(shell.settings_page() == ui::SettingsPage::Phone);
    shell.render(f.canvas);
    CHECK(std::strcmp(shell.status().title, "← Clock") == 0);
    CHECK(shell.targets().index_of(ui::kTargetPhoneOpen) < 0);  // joining: Stop instead
    CHECK(shell.targets().index_of(ui::kTargetPhoneStop) >= 0);
    CHECK(shell.targets().index_of(ui::kTargetWifiSetup) < 0);
    net.revision = 3;
    net.activity = ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(ui::kTargetPhoneStop) >= 0);
    shell.handle(tap_target(shell, ui::kTargetPhoneStop, pip::gfx::Turn::Landscape), 300);
    CHECK(shell.take_net_request() == Request::ClosePortal);

    // A firmware upload from the page takes over the screen, with no targets, until it's done.
    net.revision = 31;
    net.update_percent = 0;
    std::snprintf(net.update_version, sizeof(net.update_version), "inc6-web");
    shell.set_net(net);
    CHECK(shell.pending_hint() == ui::RefreshHint::Page);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas) && shell.targets().size() == 0);
    net.revision = 32;
    net.update_percent = 45;
    shell.set_net(net);
    CHECK(shell.pending_hint() == ui::RefreshHint::Small);
    shell.render(f.canvas);
    net.revision = 33;
    net.update_percent = -1;  // stopped: back to Settings, the page still open
    net.update_version[0] = '\0';
    shell.set_net(net);
    CHECK(shell.pending_hint() == ui::RefreshHint::Page);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetPhoneStop) >= 0);

    // The zone arrives from the page; a rule Pip can't use is ignored.
    net.revision = 4;
    net.activity = ui::NetActivity::Off;
    std::snprintf(net.zone_name, sizeof(net.zone_name), "America/New_York");
    std::snprintf(net.zone_rule, sizeof(net.zone_rule), "STD+5DST+4,M3.2.0/2,M11.1.0/2");
    net.twelve_hour = true;
    shell.set_net(net);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetPhoneOpen) >= 0);
    shell.handle(tap_target(shell, ui::kTargetPhoneBack, pip::gfx::Turn::Landscape), 350);
    CHECK(shell.settings_page() == ui::SettingsPage::Clock);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetZoneChange) >= 0);
    net.revision = 5;
    std::snprintf(net.zone_rule, sizeof(net.zone_rule), "nonsense");
    shell.set_net(net);
    shell.render(f.canvas);  // falls back without crashing

    // Environment: Past day opens the chart; back returns to the readings.
    shell.handle(tap(300, 440), 400);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolEnvironment, pip::gfx::Turn::Landscape), 500);  // the Environment tile
    CHECK(shell.environment_open());
    shell.take_net_request();
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetEnvHistory) >= 0);
    shell.handle(tap(316, 84), 600);
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::Page);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetEnvHistory) < 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetBack) >= 0);
    env::Indoor reading;
    reading.valid = true;
    reading.celsius = 21;
    reading.humidity = 40;
    CHECK(env::record(history, 1793974340, reading));
    shell.history_updated();
    CHECK(shell.pending_hint() != pip::ui::RefreshHint::None);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    shell.handle(tap(100, 26), 700);  // ← Environment
    CHECK(shell.environment_open());
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetEnvHistory) >= 0);
    shell.handle(tap(316, 84), 800);
    shell.render(f.canvas);
    shell.handle(hold(Button::Up), 900);  // Up held: back to the readings
    CHECK(shell.environment_open());
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetEnvHistory) >= 0);
    shell.history_updated();  // not charted now: nothing to redraw
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::None);

    // The chart with the clock unknown, and the sleep screen, draw without the zone too.
    shell.set_wall_clock(0, false);
    shell.handle(tap(316, 84), 1000);
    shell.render(f.canvas);
    shell.render_sleep(f.canvas, 1100);
    CHECK(is_sleep_picture(f.canvas));
}


// Centre of Sudoku cell (row, col), and of keypad digit d, on the full-screen board.
Event cell_tap(int row, int col)
{
    return tap(15 + col * 50 + 25, 15 + row * 50 + 25);
}

Event key_tap(int digit)
{
    return tap(488 + (digit - 1) % 3 * 102 + 47, 78 + (digit - 1) / 3 * 82 + 37);
}

void test_shell_sudoku()
{
    namespace sd = pip::sudoku;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    sd::Game game;
    shell.attach_sudoku(game);
    shell.render(f.canvas);
    shell.handle(tap(300, 440), 100);  // Tools
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetToolBase + pip::ui::kToolSudoku) >= 0);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolSudoku, pip::gfx::Turn::Landscape), 200);  // the Sudoku tile
    CHECK(shell.tool() == pip::ui::Shell::Tool::Sudoku);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetTabBase) < 0);  // the whole screen: no tab bar
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuContinue) < 0);
    shell.handle(tap(560, 123), 300);  // Easy
    CHECK(game.active && game.level == sd::Level::Easy);
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::Page);
    CHECK(shell.take_sudoku_changed() && !shell.take_sudoku_changed());
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuCell + 80) >= 0);

    // Pick the first empty cell; a digit goes in, and the same digit takes it back out.
    int empty = 0;
    while (game.givens[empty] != 0) {
        ++empty;
    }
    const int row = empty / 9;
    const int col = empty % 9;
    const int answer = game.solution[empty];
    shell.handle(cell_tap(row, col), 400);
    shell.render(f.canvas);
    shell.handle(key_tap(answer), 500);
    CHECK(game.entries[empty] == answer && shell.take_sudoku_changed());
    shell.render(f.canvas);
    shell.handle(key_tap(answer), 600);
    CHECK(game.entries[empty] == 0);
    shell.handle(tap(739, 356), 700);  // Undo: the digit is back
    CHECK(game.entries[empty] == answer);
    shell.handle(tap(637, 356), 800);  // Erase
    CHECK(game.entries[empty] == 0);
    shell.handle(tap(535, 356), 900);  // Pencil on
    shell.handle(key_tap(4), 1000);
    shell.handle(key_tap(7), 1100);
    CHECK(game.marks[empty] == ((1 << 4) | (1 << 7)));
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    shell.handle(tap(535, 356), 1200);  // Pencil off
    // A tap on a given selects it but changes nothing.
    int given = 0;
    while (game.givens[given] == 0) {
        ++given;
    }
    shell.handle(cell_tap(given / 9, given % 9), 1300);
    shell.take_sudoku_changed();
    shell.handle(key_tap(game.givens[given] % 9 + 1), 1400);
    CHECK(!shell.take_sudoku_changed() && sd::digit_at(game, given) == game.givens[given]);

    // A swipe doesn't leave the board; holding Up does, and the board comes back.
    Event swipe;
    swipe.kind = Kind::SwipeLeft;
    shell.handle(swipe, 1500);
    CHECK(shell.tool() == pip::ui::Shell::Tool::Sudoku && shell.tab() == pip::ui::Tab::Tools);
    shell.handle(hold(Button::Up), 1600);
    CHECK(shell.tool() == pip::ui::Shell::Tool::None && shell.tab() == pip::ui::Tab::Tools);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolSudoku, pip::gfx::Turn::Landscape), 1700);  // the Sudoku tile
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuCell) >= 0);  // straight back to the board

    // New puzzle asks first; Keep playing keeps it.
    shell.handle(tap(586, 424), 1800);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuNewYes) >= 0);
    shell.handle(tap(637, 326), 1900);  // Keep playing
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuCell) >= 0 && game.active);

    // Solve it: every cell but one directly, then the last by tapping. Play time counted the gaps.
    int last = -1;
    sd::Move move;
    for (int cell = 0; cell < sd::kCells; ++cell) {
        if (!sd::is_given(game, cell)) {
            if (last >= 0) {
                sd::set_digit(game, last, game.solution[last], move);
            }
            last = cell;
        }
    }
    CHECK(game.played_s > 0);
    shell.handle(cell_tap(last / 9, last % 9), 2000);
    shell.handle(key_tap(game.solution[last]), 2100);
    CHECK(game.solved && game.wins[0] == 1);
    CHECK(shell.face() == pip::ui::Expression::Proud);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuDigit + 1) < 0);  // the keypad gives way to Pip
    shell.handle(tap(586, 436), 2200);  // New puzzle: the levels
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuLevel + 2) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetSudokuContinue) < 0);
    shell.handle(tap(560, 271), 2300);  // Hard
    CHECK(game.level == sd::Level::Hard && !game.solved && game.played_s == 0);
    shell.render(f.canvas);
    shell.handle(tap(739, 424), 2400);  // Back
    CHECK(shell.tool() == pip::ui::Shell::Tool::None);
}


void test_survey_helpers()
{
    namespace net = pip::net;
    CHECK(net::signal_bars(-40) == 4 && net::signal_bars(-55) == 4 && net::signal_bars(-56) == 3);
    CHECK(net::signal_bars(-75) == 2 && net::signal_bars(-85) == 1 && net::signal_bars(-90) == 0);
    CHECK(std::strcmp(net::signal_word(-50), "excellent") == 0 && std::strcmp(net::signal_word(-95), "very weak") == 0);
    CHECK(std::strcmp(net::security_name(net::Security::Wpa2Wpa3), "WPA2/3") == 0);
    CHECK(std::strcmp(net::security_name(net::Security::Open), "open") == 0);
    CHECK(std::strcmp(net::step_name(net::Step::SignIn), "Sign-in") == 0);

    // Meeting networks: new once, then known; nothing but salted hashes is kept.
    const uint8_t a[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const uint8_t b[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x56};
    net::Seen seen(12345);
    CHECK(seen.meet(a) && !seen.meet(a) && seen.known(a) && !seen.known(b));
    CHECK(seen.meet(b) && seen.total() == 2);
    const std::string json = seen.to_json();
    CHECK(json.find("\"salt\":12345") != std::string::npos);
    net::Seen back;
    CHECK(back.from_json(json) && back.known(a) && back.known(b) && back.total() == 2 && back.salt() == 12345);
    net::Seen other_salt(999);
    CHECK(other_salt.meet(a));  // another unit's salt: unrelated hashes
    // Past kMax the oldest are forgotten; the total keeps counting.
    net::Seen full(7);
    uint8_t bssid[6] = {0x02, 0, 0, 0, 0, 0};
    for (int i = 0; i < static_cast<int>(net::Seen::kMax) + 10; ++i) {
        bssid[4] = static_cast<uint8_t>(i >> 8);
        bssid[5] = static_cast<uint8_t>(i);
        CHECK(full.meet(bssid));
    }
    CHECK(full.total() == net::Seen::kMax + 10);
    bssid[4] = 0;
    bssid[5] = 0;
    CHECK(!full.known(bssid));  // the first one met has been forgotten
    bssid[5] = 20;
    CHECK(full.known(bssid));
    CHECK(back.from_json(full.to_json()) && back.total() == full.total());
    // Damage is refused and leaves the memory as it was.
    net::Seen kept(5);
    kept.meet(a);
    CHECK(!kept.from_json("{\"v\":2,\"salt\":1,\"total\":0,\"h\":[]}") && kept.known(a));
    CHECK(!kept.from_json("{\"v\":1,\"salt\":1,\"total\":0,\"h\":[1,2]}") && kept.known(a));  // total < kept
    CHECK(!kept.from_json(json.substr(0, json.size() - 2)) && kept.known(a));
}

void test_shell_wifi()
{
    namespace net = pip::net;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    using Request = pip::ui::Shell::NetRequest;
    shell.set_wall_clock(1793974340, true);
    pip::ui::NetView status;
    status.revision = 1;
    status.ready = true;
    status.wifi_saved = true;
    std::snprintf(status.networks[0], sizeof(status.networks[0]), "HomeNet");
    shell.set_net(status);
    shell.render(f.canvas);
    shell.handle(tap(300, 440), 100);  // Tools
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetToolBase + pip::ui::kToolWifi) >= 0);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolWifi, pip::gfx::Turn::Landscape), 200);  // the Wi-Fi tile
    CHECK(shell.wifi_open());
    CHECK(shell.take_net_request() == Request::Survey);  // a first look around
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));

    // Scanning: the button waits; the status pill isn't shown inside the tool.
    status.revision = 2;
    status.activity = pip::ui::NetActivity::Surveying;
    shell.set_net(status);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetWifiScan) < 0);

    // A scan of 12 made-up networks, 3 new: Pip is curious, and the list pages.
    net::Survey survey;
    survey.revision = 1;
    survey.ok = true;
    survey.found = 14;
    survey.count = 12;
    bool fresh[net::kSurveyMax] = {};
    for (int i = 0; i < survey.count; ++i) {
        std::snprintf(survey.networks[i].ssid, sizeof(survey.networks[i].ssid), i == 2 ? "" : "Network %d", i);
        survey.networks[i].channel = static_cast<uint8_t>(1 + i % 11);
        survey.networks[i].rssi = static_cast<int8_t>(-40 - i * 4);
        survey.networks[i].security = i % 3 ? net::Security::Wpa2 : net::Security::Open;
        fresh[i] = i < 3;
    }
    std::snprintf(survey.networks[1].ssid, sizeof(survey.networks[1].ssid), "HomeNet");
    status.revision = 3;
    status.activity = pip::ui::NetActivity::Off;
    shell.set_net(status);
    shell.set_survey(survey, fresh, 3, 1793974340, 300);
    CHECK(shell.face() == pip::ui::Expression::Curious);
    CHECK(pet.networks_met == 3);
    CHECK(shell.pending_hint() != pip::ui::RefreshHint::None);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetWifiScan) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetWifiDown) >= 0 && shell.targets().index_of(pip::ui::kTargetWifiUp) < 0);
    shell.handle(tap(744, 129), 400);  // ↓
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetWifiUp) >= 0);
    shell.handle(tap(672, 129), 500);  // ↑
    shell.render(f.canvas);
    shell.handle(tap(690, 85), 600);   // Scan again
    CHECK(shell.take_net_request() == Request::Survey);

    // The connection check: its button, then its steps as they arrive.
    shell.handle(tap(260, 85), 700);  // Connection
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetWifiCheck) >= 0);
    shell.handle(tap(690, 85), 800);
    CHECK(shell.take_net_request() == Request::Check);
    net::Diagnosis check;
    check.revision = 4;
    check.running = true;
    check.outcomes[0] = net::Outcome::Passed;
    std::snprintf(check.details[0], sizeof(check.details[0]), "Joined HomeNet in 2.3 s on channel 6. Signal -54 dBm, excellent.");
    check.outcomes[1] = net::Outcome::Running;
    status.revision = 4;
    status.activity = pip::ui::NetActivity::Checking;
    shell.set_net(status);
    shell.set_diagnosis(check);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetWifiCheck) < 0);
    shell.set_diagnosis(check);  // the same revision: nothing new
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::None);
    for (int i = 1; i < net::Diagnosis::kSteps; ++i) {
        check.outcomes[i] = i == 3 ? net::Outcome::Warning : i == 5 ? net::Outcome::Failed : net::Outcome::Passed;
    }
    for (int i = 0; i < net::Diagnosis::kSignalSamples; ++i) {
        check.signal[i] = static_cast<int8_t>(-55 - (i % 7));
    }
    check.signal_count = net::Diagnosis::kSignalSamples;
    check.running = false;
    check.revision = 5;
    shell.set_diagnosis(check);
    CHECK(shell.pending_hint() != pip::ui::RefreshHint::None);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));

    // Elsewhere, a running check shows as a pill; no Wi-Fi saved, no check.
    shell.handle(tap(100, 26), 900);  // ← Tools
    shell.render(f.canvas);
    status = pip::ui::NetView();
    status.revision = 5;
    status.ready = true;
    shell.set_net(status);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolWifi, pip::gfx::Turn::Landscape), 1000);  // the Wi-Fi tile
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetWifiCheck) < 0);
}


void test_shell_life()
{
    namespace st = pip::state;
    namespace ui = pip::ui;
    Frame f;
    st::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    st::LifeGame game;
    shell.attach_life(game);
    const auto press = [&](int id, uint32_t at) {
        const int index = shell.targets().index_of(id);
        CHECK(index >= 0);
        if (index >= 0) {
            const pip::gfx::Rect r = shell.targets().at(index).rect;
            shell.handle(tap(r.x + r.w / 2, r.y + r.h / 2), at);
        }
        shell.render(f.canvas);
    };
    const auto at = [&](int x, int y, uint32_t when) {
        shell.handle(tap(x, y), when);
        shell.render(f.canvas);
    };
    const auto long_touch = [&](int x, int y, uint32_t when) {
        Event event;
        event.kind = Kind::LongTouch;
        event.x = x;
        event.y = y;
        shell.handle(event, when);
        shell.render(f.canvas);
    };

    // The layouts: players clockwise from the bottom left; the top row flipped.
    ui::LifeScreen::Panel panels[4];
    ui::LifeScreen::layout(4, panels);
    CHECK(panels[0].rect.x == 0 && panels[0].rect.y == 242 && panels[0].rect.w == 398 && !panels[0].flipped);
    CHECK(panels[1].rect.x == 402 && panels[1].rect.y == 242 && !panels[1].flipped);
    CHECK(panels[2].rect.x == 402 && panels[2].rect.y == 0 && panels[2].flipped);
    CHECK(panels[3].rect.x == 0 && panels[3].rect.y == 0 && panels[3].flipped);
    ui::LifeScreen::layout(3, panels);
    CHECK(panels[2].rect.w == 800 && panels[2].flipped && panels[0].rect.w == 398);
    ui::LifeScreen::layout(2, panels);
    CHECK(panels[0].rect.w == 800 && panels[0].rect.y == 242 && panels[1].rect.y == 0 && panels[1].flipped);

    // From the Tools grid: no game yet, so the setup.
    shell.render(f.canvas);
    at(300, 440, 100);  // Tools
    CHECK(shell.targets().index_of(ui::kTargetToolBase + ui::kToolLife) >= 0);
    press(ui::kTargetToolBase + ui::kToolLife, 200);  // the Life counter tile
    CHECK(shell.tool() == ui::Shell::Tool::Life && shell.life_open());
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(ui::kTargetLifeBegin) >= 0);
    CHECK(shell.targets().index_of(ui::kTargetLifeMinus) < 0);
    press(ui::kTargetLifePlayers + 2, 300);  // 4 players
    press(ui::kTargetLifeStart + 2, 400);    // 40 life
    CHECK(!game.active);
    press(ui::kTargetLifeBegin, 500);
    CHECK(game.active && game.players == 4 && game.start == 40 && shell.take_life_changed());
    CHECK(is_mono(f.canvas));
    for (int player = 0; player < 4; ++player) {
        CHECK(shell.targets().index_of(ui::kTargetLifeMinus + player) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetLifePlus + player) >= 0);
    }

    // Taps: the near players' left halves take, the far players' are flipped.
    at(100, 400, 600);  // player 1, left half: -1
    CHECK(game.life[0] == 39 && shell.take_life_changed());
    at(300, 400, 700);  // player 1, right half: +1
    at(300, 400, 800);
    CHECK(game.life[0] == 41);
    at(100, 100, 900);  // top left is player 4, upside down: its + side
    CHECK(game.life[3] == 41);
    at(700, 100, 1000);  // top right is player 3: our right is their left, -1
    CHECK(game.life[2] == 39);
    long_touch(700, 400, 1100);  // player 2 held on the + side: +10, with a beep up
    CHECK(game.life[1] == 50);
    CHECK(shell.take_chime() == ui::Shell::Chime::LifeTenUp && shell.take_chime() == ui::Shell::Chime::None);
    long_touch(500, 400, 1200);  // and on the - side: -10, with a beep down
    CHECK(game.life[1] == 40);
    CHECK(shell.take_chime() == ui::Shell::Chime::LifeTenDown);
    // The running change shows, then fades once changes stop for 3 s.
    CHECK(shell.ms_until_next_tick(1300) <= ui::LifeScreen::kRecentMs);
    shell.render(f.canvas);
    CHECK(!shell.tick(1300 + ui::LifeScreen::kRecentMs - 1000));
    shell.tick(600 + ui::LifeScreen::kRecentMs + 300);  // player 1's change fades...
    CHECK(shell.pending_hint() != ui::RefreshHint::None);
    shell.render(f.canvas);
    shell.tick(1200 + ui::LifeScreen::kRecentMs + 1);  // ...and the rest
    shell.render(f.canvas);
    CHECK(shell.ms_until_next_tick(5000) > ui::LifeScreen::kRecentMs);
    // A flick on a panel is a tap where it began, never a tab swipe; holding
    // Holding OK doesn't start a voice note.
    Event swipe;
    swipe.kind = Kind::SwipeLeft;
    swipe.x = 300;  // player 1's + side
    swipe.y = 400;
    const int before = game.life[0];
    shell.handle(swipe, 5100);
    shell.render(f.canvas);
    CHECK(shell.tool() == ui::Shell::Tool::Life && game.life[0] == before + 1);
    swipe.kind = Kind::SwipeUp;
    shell.handle(swipe, 5150);
    shell.render(f.canvas);
    CHECK(game.life[0] == before + 2);
    st::change_life(game, 0, -2);
    shell.handle(hold(Button::Ok), 5200);
    CHECK(shell.take_voice_request() == ui::Shell::VoiceRequest::None);

    // The menu in the middle: reset, then a new game for two.
    at(400, 240, 5300);
    CHECK(shell.targets().index_of(ui::kTargetLifeReset) >= 0 && shell.targets().index_of(ui::kTargetLifeMinus) < 0);
    press(ui::kTargetLifeReset, 5400);
    CHECK(game.life[0] == 40 && game.life[1] == 40 && game.life[2] == 40 && game.life[3] == 40);
    CHECK(shell.take_life_changed() && shell.targets().index_of(ui::kTargetLifeMinus + 3) >= 0);
    at(400, 240, 5500);
    press(ui::kTargetLifeNew, 5600);
    CHECK(shell.targets().index_of(ui::kTargetLifeBegin) >= 0);
    shell.handle(hold(Button::Up), 5650);  // back from the setup: the game as it was
    shell.render(f.canvas);
    CHECK(shell.tool() == ui::Shell::Tool::Life && shell.targets().index_of(ui::kTargetLifeMinus + 3) >= 0);
    at(400, 240, 5700);
    press(ui::kTargetLifeNew, 5800);
    press(ui::kTargetLifePlayers + 0, 5900);
    press(ui::kTargetLifeStart + 0, 6000);
    press(ui::kTargetLifeBegin, 6100);
    CHECK(game.players == 2 && game.start == 20 && game.life[0] == 20 && game.life[1] == 20);
    CHECK(shell.targets().index_of(ui::kTargetLifeMinus + 2) < 0);
    // Two players face each other: the top panel's + is on our left, drawn upside down.
    CHECK(f.canvas.pixel(744, 340) == Gray::Black && f.canvas.pixel(55, 340) == Gray::White);  // bottom: + right
    CHECK(f.canvas.pixel(55, 142) == Gray::Black && f.canvas.pixel(744, 142) == Gray::White);  // top: + left
    at(100, 100, 6200);
    CHECK(game.life[1] == 21);
    at(700, 400, 6300);
    CHECK(game.life[0] == 21);

    // Three: one across the top, two along the bottom.
    at(400, 240, 6400);
    press(ui::kTargetLifeNew, 6500);
    press(ui::kTargetLifePlayers + 1, 6600);
    press(ui::kTargetLifeBegin, 6700);
    CHECK(game.players == 3 && game.start == 20);
    at(600, 100, 6800);  // the top player's left (our right): -1
    CHECK(game.life[2] == 19);

    // Holding Up leaves; the game waits, and opens straight away next time.
    shell.handle(hold(Button::Up), 6900);
    shell.render(f.canvas);
    CHECK(shell.tool() == ui::Shell::Tool::None && !shell.life_open() && game.active);
    press(ui::kTargetToolBase + ui::kToolLife, 7000);  // the tile again
    CHECK(shell.tool() == ui::Shell::Tool::Life && shell.targets().index_of(ui::kTargetLifeMinus + 2) >= 0);
    // Leave from the menu, too.
    at(400, 240, 7100);
    press(ui::kTargetLifeLeave, 7200);
    CHECK(shell.tool() == ui::Shell::Tool::None);
}

// A voice note as main lists it: v<at>.wav, with its text once transcribed.
pip::voice::Note voice_note(int64_t at, uint32_t ms, const char *text = nullptr, bool noted = false,
                            const char *name = nullptr)
{
    pip::voice::Note note;
    note.name = name != nullptr ? name : pip::voice::file_name(at, 0);
    note.created_at = at;
    note.duration_ms = ms;
    note.has_text = text != nullptr;
    note.text = text != nullptr ? text : "";
    note.noted = noted;
    return note;
}

void test_shell_voice()
{
    namespace vc = pip::voice;
    using Voice = pip::ui::Shell::VoiceRequest;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    pip::notes::Book book;
    shell.attach_notes(book);
    pip::ui::NetView net;
    net.revision = 1;
    net.ready = true;
    shell.set_net(net);

    // Quick note starts; the button becomes Stop and stops.
    shell.render(f.canvas);
    const int quick = shell.targets().index_of(pip::ui::kTargetSecondary);
    CHECK(quick >= 0);
    const pip::gfx::Rect box = shell.targets().at(quick).rect;
    shell.handle(tap(box.x + box.w / 2, box.y + box.h / 2), 300);  // Quick note
    CHECK(shell.take_voice_request() == Voice::Start);
    shell.voice_started(400);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    shell.handle(tap(box.x + box.w / 2, box.y + box.h / 2), 5000);  // Stop
    CHECK(shell.take_voice_request() == Voice::Stop);
    shell.voice_stopped(false, "That was too short to keep.", 5100);
    CHECK(!shell.recording() && shell.face() == pip::ui::Expression::Neutral);
    // What Pip says is built in a buffer that's gone before the next frame:
    // the shell keeps its own copy (question marks on the device, 2026-12-22).
    {
        const auto says = [&](auto &&tell, const char *want) {
            char line[64];
            std::snprintf(line, sizeof(line), "%s", want);
            tell(line);
            std::memset(line, 0xC3, sizeof(line) - 1);  // whatever used that memory next
            line[sizeof(line) - 1] = '\0';
            shell.render(f.canvas);
            CHECK(std::strcmp(shell.speech(), want) == 0);
        };
        says([&](const char *line) { shell.voice_stopped(true, line, 5110); }, "Saved a 4-second voice note.");
        says([&](const char *line) { shell.voice_added(true, line, false, 5120); }, "Added 3 items to Shopping.");
        says([&](const char *line) { shell.voice_added(false, line, false, 5130); }, "That list is full.");
    }

    // The notes: a Voice button in Notes, the list, Delete asking first.
    std::vector<vc::Note> notes;
    for (int i = 0; i < 7; ++i) {
        notes.push_back(voice_note(1793974340 - i * 3600, 4000u + i * 1000));
    }
    shell.set_voice_notes(notes, true);
    shell.handle(tap(300, 440), 6000);  // Tools
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolNotes, pip::gfx::Turn::Landscape), 6100);  // the Notes tile
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesVoice) >= 0);
    shell.handle(tap(250, 84), 6200);  // Voice (7)
    CHECK(shell.tool() == pip::ui::Shell::Tool::Voice);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceDelete + 4) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceDown) >= 0);
    shell.handle(tap(744, 87), 6300);  // ↓: the last two
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceDelete + 1) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceDelete + 2) < 0);
    shell.handle(tap(716, 220), 6400);  // Delete, second row of page 2: note 6
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceYes) >= 0);
    shell.handle(tap(340, 270), 6500);  // Keep
    CHECK(shell.take_voice_request() == Voice::None);
    shell.render(f.canvas);
    shell.handle(tap(716, 220), 6600);
    shell.render(f.canvas);
    shell.handle(tap(124, 270), 6700);  // Delete
    CHECK(shell.take_voice_request() == Voice::Delete && shell.voice_to_delete() == notes[6].name);
    shell.render(f.canvas);
    shell.handle(tap(100, 26), 6800);  // ← Notes
    CHECK(shell.tool() == pip::ui::Shell::Tool::Notes);

    // Text from the transcription service: the start of each in the list, one
    // opened whole, Save as note, and back to the list.
    std::vector<vc::Note> heard = {voice_note(1793974340, 6900, "Mic check. 1, 2, 3. Hi there, Blip."),
                                   voice_note(1793970740, 4300, "Add milk, eggs, and bread to the shopping list.", true),
                                   voice_note(1793967140, 5000)};
    shell.set_voice_notes(heard, true);
    shell.render(f.canvas);
    shell.handle(tap(250, 84), 6900);  // Voice (3)
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    for (int row = 0; row < 3; ++row) {
        CHECK(shell.targets().index_of(pip::ui::kTargetVoiceOpen + row) >= 0);
    }
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceSend) < 0);  // no service yet
    net.revision = 70;
    net.ready = true;
    net.wifi_saved = true;
    std::snprintf(net.voice_service, sizeof(net.voice_service), "192.168.1.10:8178");
    shell.set_net(net);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceSend) >= 0);
    shell.handle(tap(696, 124), 7000);  // Send now
    CHECK(shell.take_voice_request() == Voice::Transcribe);
    shell.render(f.canvas);
    shell.handle(tap(200, 173), 7100);  // the first row: read it
    CHECK(shell.voice_selected() == heard[0].name && shell.tool() == pip::ui::Shell::Tool::Voice);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceSaveNote) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceDeleteOpen) >= 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceOpen) < 0);
    shell.handle(tap(144, 354), 7200);  // Save as note
    CHECK(shell.take_voice_request() == Voice::SaveAsNote && shell.voice_selected() == heard[0].name);
    shell.voice_noted(true, 7300);
    CHECK(shell.face() == pip::ui::Expression::Happy);
    heard[0].noted = true;  // as main lists it after saving
    shell.set_voice_notes(heard, true);
    CHECK(shell.voice_selected() == heard[0].name);  // still open
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceSaveNote) < 0);  // saved already
    shell.handle(tap(100, 26), 7400);  // ← Voice notes
    CHECK(shell.tool() == pip::ui::Shell::Tool::Voice && shell.voice_selected().empty());
    shell.render(f.canvas);
    shell.handle(tap(200, 265), 7500);  // the third row, still waiting
    CHECK(shell.voice_selected() == heard[2].name);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceSaveNote) < 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceSend) >= 0);
    shell.handle(tap(696, 354), 7600);  // Delete, which asks first
    shell.render(f.canvas);
    shell.handle(tap(124, 270), 7700);  // Delete
    CHECK(shell.take_voice_request() == Voice::Delete && shell.voice_to_delete() == heard[2].name);
    CHECK(shell.voice_selected().empty());
    heard.pop_back();
    shell.set_voice_notes(heard, true);
    shell.render(f.canvas);
    shell.handle(tap(200, 173), 7800);  // open the first again...
    shell.set_voice_notes({heard[1]}, true);  // ...then the phone page deletes it
    CHECK(shell.voice_selected().empty());
    shell.render(f.canvas);
    shell.handle(tap(100, 26), 7900);  // ← Notes
    CHECK(shell.tool() == pip::ui::Shell::Tool::Notes);

    // A note asking for items on a list: the card, ticks, another list, Add, Undo.
    const auto press = [&](int id, uint32_t at) {
        const int index = shell.targets().index_of(id);
        CHECK(index >= 0);
        if (index >= 0) {
            const pip::gfx::Rect r = shell.targets().at(index).rect;
            shell.handle(tap(r.x + r.w / 2, r.y + r.h / 2), at);
        }
    };
    for (const char *title : {"Shopping", "Hardware store"}) {
        pip::notes::Edit make;
        make.op = pip::notes::Op::AddList;
        make.title = title;
        CHECK(pip::notes::apply(book, make, 1793974340));
    }
    shell.notes_updated();
    std::vector<vc::Note> asks = {voice_note(1793974340, 5100, "Add milk, eggs, and bread to the shopping list.")};
    shell.set_voice_notes(asks, true);
    shell.render(f.canvas);
    press(pip::ui::kTargetNotesVoice, 8000);
    shell.render(f.canvas);
    press(pip::ui::kTargetVoiceOpen, 8100);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    for (int i = 0; i < 3; ++i) {
        CHECK(shell.targets().index_of(pip::ui::kTargetVoiceItem + i) >= 0);
    }
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceItem + 3) < 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceSaveNote) >= 0);
    press(pip::ui::kTargetVoiceItem + 1, 8200);  // untick eggs
    shell.render(f.canvas);
    press(pip::ui::kTargetVoiceAddItems, 8300);
    CHECK(shell.take_voice_request() == Voice::AddItems);
    CHECK(shell.voice_add().name == asks[0].name && shell.voice_add().list == "Shopping" && !shell.voice_add().new_list);
    CHECK((shell.voice_add().items == std::vector<std::string>{"milk", "bread"}));
    press(pip::ui::kTargetVoiceList, 8400);  // Other list: the hardware store
    shell.render(f.canvas);
    press(pip::ui::kTargetVoiceAddItems, 8500);
    CHECK(shell.take_voice_request() == Voice::AddItems && shell.voice_add().list == "Hardware store");
    press(pip::ui::kTargetVoiceList, 8600);  // and round to Shopping again
    shell.render(f.canvas);
    press(pip::ui::kTargetVoiceItem + 0, 8700);  // untick milk and bread too: no Add
    shell.render(f.canvas);
    press(pip::ui::kTargetVoiceItem + 2, 8800);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceAddItems) < 0);
    press(pip::ui::kTargetVoiceItem + 0, 8900);  // milk back
    shell.render(f.canvas);
    press(pip::ui::kTargetVoiceAddItems, 9000);
    CHECK(shell.take_voice_request() == Voice::AddItems && shell.voice_add().list == "Shopping");
    CHECK((shell.voice_add().items == std::vector<std::string>{"milk"}));
    // Main added it: the note says where, with Undo.
    shell.voice_added(true, "Added 1 item to Shopping.", true, 9100);
    asks[0].added_to = "Shopping";
    shell.set_voice_notes(asks, true);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceAddItems) < 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceItem) < 0);
    press(pip::ui::kTargetVoiceUndo, 9200);
    CHECK(shell.take_voice_request() == Voice::UndoAdd && shell.voice_selected() == asks[0].name);
    shell.voice_added(true, "Took them back off the list.", false, 9300);
    asks[0].added_to.clear();
    shell.set_voice_notes(asks, true);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceUndo) < 0);
    CHECK(shell.targets().index_of(pip::ui::kTargetVoiceAddItems) >= 0);  // the card again, ticks as they were
    // A note asking for a list Pip doesn't have: a new one, offered first.
    asks.push_back(voice_note(1793970000, 3000, "Add tent pegs to the camping list."));
    shell.set_voice_notes(asks, true);
    shell.handle(tap(100, 26), 9400);  // ← Voice notes
    shell.render(f.canvas);
    shell.handle(tap(200, 219), 9500);  // the second row
    shell.render(f.canvas);
    press(pip::ui::kTargetVoiceAddItems, 9600);
    CHECK(shell.take_voice_request() == Voice::AddItems && shell.voice_add().list == "Camping" &&
          shell.voice_add().new_list);
    shell.handle(tap(100, 26), 9700);  // ← Voice notes
    shell.render(f.canvas);
    shell.handle(tap(100, 26), 9800);  // ← Notes
    CHECK(shell.tool() == pip::ui::Shell::Tool::Notes);

    // No card: the list says so.
    shell.set_voice_notes({}, false);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetNotesVoice) < 0);
}


void test_journal_timeline()
{
    namespace st = pip::state;
    namespace ui = pip::ui;
    char text[96];
    ui::describe_event({0, st::EventKind::FocusDone, 25, 0}, text, sizeof(text));
    CHECK(std::strcmp(text, "Focused for 25 minutes.") == 0);
    ui::describe_event({0, st::EventKind::FocusDone, 1, 0}, text, sizeof(text));
    CHECK(std::strcmp(text, "Focused for 1 minute.") == 0);
    ui::describe_event({0, st::EventKind::SudokuSolved, 0, 9}, text, sizeof(text));
    CHECK(std::strcmp(text, "Solved an Easy Sudoku in 9 minutes.") == 0);
    ui::describe_event({0, st::EventKind::SudokuSolved, 2, 31}, text, sizeof(text));
    CHECK(std::strcmp(text, "Solved a Hard Sudoku in 31 minutes.") == 0);
    ui::describe_event({0, st::EventKind::NetworksMet, 1, 0}, text, sizeof(text));
    CHECK(std::strcmp(text, "Met a new Wi-Fi network.") == 0);
    ui::describe_event({0, st::EventKind::VoiceNote, 83, 0}, text, sizeof(text));
    CHECK(std::strcmp(text, "Recorded a 1:23 voice note.") == 0);

    // Grouped by local day (New York, 12-hour), newest first; unknown times last.
    const int64_t now = st::to_epoch({2026, 11, 6, 18, 0, 0});  // 1 pm in New York
    st::Journal journal;
    st::add_event(journal, {st::to_epoch({2026, 11, 3, 15, 0, 0}), st::EventKind::Hatched, 0, 0});
    st::add_event(journal, {now - 2 * 3600, st::EventKind::FocusDone, 25, 0});
    st::add_event(journal, {0, st::EventKind::VoiceNote, 5, 0});
    st::add_event(journal, {now - 26 * 3600, st::EventKind::NetworksMet, 3, 0});
    st::add_event(journal, {now - 3600, st::EventKind::SudokuSolved, 1, 12});
    ui::JournalView view;
    st::PetState pet;
    view.pet = &pet;
    view.journal = &journal;
    st::parse_zone("STD+5DST+4,M3.2.0/2,M11.1.0/2", view.zone);
    view.twelve_hour = true;
    view.now = now;
    view.voice_waiting = 2;
    const std::vector<ui::JournalRow> rows = ui::journal_rows(view);
    CHECK(rows.size() == 10);
    CHECK(!rows[0].heading && std::strcmp(rows[0].text, "2 voice notes waiting for transcription.") == 0);
    CHECK(rows[1].heading && std::strcmp(rows[1].text, "Today") == 0);
    CHECK(std::strcmp(rows[2].time, "12:00 pm") == 0 && std::strstr(rows[2].text, "Medium Sudoku") != nullptr);
    CHECK(std::strcmp(rows[3].time, "11:00 am") == 0 && std::strstr(rows[3].text, "Focused") != nullptr);
    CHECK(rows[4].heading && std::strcmp(rows[4].text, "Yesterday") == 0);
    CHECK(rows[6].heading && std::strcmp(rows[6].text, "Tue, Nov 3") == 0);
    CHECK(std::strcmp(rows[7].text, "Blip hatched. Hello!") == 0);
    CHECK(rows[8].heading && std::strcmp(rows[8].text, "Time unknown") == 0);
    CHECK(rows[9].time[0] == '\0' && std::strstr(rows[9].text, "voice note") != nullptr);
    CHECK(ui::journal_pages(view) == 2);
    // A day's heading never sits alone at the bottom of a page.
    st::add_event(journal, {now - 3 * 3600, st::EventKind::FocusDone, 10, 0});
    const std::vector<ui::JournalRow> longer = ui::journal_rows(view);
    for (size_t i = ui::kJournalRowsPerPage - 1; i < longer.size(); i += ui::kJournalRowsPerPage) {
        CHECK(!longer[i].heading);
    }
    view.journal = nullptr;
    view.voice_waiting = 0;
    CHECK(ui::journal_rows(view).empty() && ui::journal_pages(view) == 1);
}

// Every target on the canvas, and no two overlapping (plan §3.16's check,
// for screens laid out in both orientations).
// `on_top` may overlap others: a target registered first on purpose, so it
// wins where they meet (the life counter's Menu).
bool targets_fit(const pip::ui::HitList &targets, const Canvas &canvas, std::string *problem = nullptr,
                 int on_top = -1)
{
    for (int i = 0; i < targets.size(); ++i) {
        const pip::gfx::Rect &a = targets.at(i).rect;
        if (a.x < 0 || a.y < 0 || a.right() > canvas.width() || a.bottom() > canvas.height() || a.empty()) {
            if (problem != nullptr) {
                *problem = "target " + std::to_string(targets.at(i).id) + " is off the canvas";
            }
            return false;
        }
        for (int j = i + 1; j < targets.size(); ++j) {
            if (targets.at(i).id == on_top || targets.at(j).id == on_top) {
                continue;
            }
            if (!a.intersect(targets.at(j).rect).empty()) {
                if (problem != nullptr) {
                    *problem = "targets " + std::to_string(targets.at(i).id) + " and " +
                               std::to_string(targets.at(j).id) + " overlap";
                }
                return false;
            }
        }
    }
    return true;
}

// A tap on the middle of a target, sent as the landscape touch screen reports
// it for a frame shown with `turn`.
Event tap_target(const pip::ui::Shell &shell, int id, pip::gfx::Turn turn)
{
    const int index = shell.targets().index_of(id);
    if (index < 0) {
        return tap(-100, -100);
    }
    const pip::gfx::Rect &r = shell.targets().at(index).rect;
    const int fx = r.x + r.w / 2;
    const int fy = r.y + r.h / 2;
    for (int y = 0; y < pip::gfx::kScreenHeight; ++y) {  // the landscape point that lands there
        for (int x = 0; x < pip::gfx::kScreenWidth; ++x) {
            const pip::gfx::Point at = pip::gfx::frame_point(turn, x, y);
            if (at.x == fx && at.y == fy) {
                return tap(x, y);
            }
        }
    }
    return tap(-100, -100);
}

// Every Settings page, in both orientations and in the network's states:
// one colour of ink, and targets on the canvas, none overlapping.
void test_settings_pages()
{
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    Frame f;
    pip::state::PetState pet;
    pet.hatched_at = 1778371200;  // 2026-05-10
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    shell.set_battery(82);
    ui::AboutInfo about;
    about.firmware = "0a1dae4-dirty";
    about.millivolts = 3951;
    about.usb = true;
    about.card = true;
    shell.set_about(about);
    struct State {
        const char *name;
        bool ready;
        bool saved;
        ui::NetActivity activity;
        bool address;
    };
    const State states[] = {
        {"storage unavailable", false, false, ui::NetActivity::Off, false},
        {"no Wi-Fi", true, false, ui::NetActivity::Off, false},
        {"saved", true, true, ui::NetActivity::Off, false},
        {"joining", true, true, ui::NetActivity::Portal, false},
        {"open", true, true, ui::NetActivity::Portal, true},
        {"listening", true, true, ui::NetActivity::Listening, false},
    };
    const int rows[] = {ui::kTargetNetworks, ui::kTargetClockPage, ui::kTargetScreen, ui::kTargetSoundPage,
                        ui::kTargetVoicePage, ui::kTargetPhonePage, ui::kTargetAboutPage};
    const ui::SettingsPage pages[] = {ui::SettingsPage::Wifi,  ui::SettingsPage::Clock, ui::SettingsPage::Screen,
                                      ui::SettingsPage::Sound, ui::SettingsPage::Voice, ui::SettingsPage::Phone,
                                      ui::SettingsPage::About};
    uint32_t revision = 1;
    uint32_t at = 100;
    for (const bool portrait : {false, true}) {
        pip::state::ScreenPrefs prefs;
        prefs.portrait = portrait;
        shell.set_screen(prefs);
        shell.render(f.canvas);
        const Turn turn = portrait ? Turn::PortraitClockwise : Turn::Landscape;
        for (const State &state : states) {
            ui::NetView net;
            net.revision = ++revision;
            net.ready = state.ready;
            net.wifi_saved = state.saved;
            if (state.saved) {
                std::snprintf(net.networks[0], sizeof(net.networks[0]), "HomeNet");
                net.synced_at = 1793811709;
                std::snprintf(net.zone_name, sizeof(net.zone_name), "America/New_York");
                std::snprintf(net.voice_service, sizeof(net.voice_service), "192.168.1.40:8178");
            }
            net.activity = state.activity;
            if (state.address) {
                std::snprintf(net.address, sizeof(net.address), "192.168.100.200");
                std::snprintf(net.pin, sizeof(net.pin), "482916");
            }
            shell.set_net(net);
            shell.handle(tap_target(shell, ui::kTargetTabBase + 2, turn), at += 10);
            shell.render(f.canvas);
            for (int i = 0; i < 6; ++i) {
                shell.handle(tap_target(shell, rows[i], turn), at += 10);
                CHECK(shell.settings_page() == pages[i]);
                if (shell.settings_page() != pages[i]) {
                    std::printf("  %s, %s: row %d didn't open (tab %d, page %d)\n", portrait ? "portrait" : "landscape",
                                state.name, i, static_cast<int>(shell.tab()), static_cast<int>(shell.settings_page()));
                }
                shell.render(f.canvas);
                std::string problem;
                const bool fits = targets_fit(shell.targets(), f.canvas, &problem);
                CHECK(fits && is_mono(f.canvas));
                if (!fits) {
                    std::printf("  %s, %s, page %d: %s\n", portrait ? "portrait" : "landscape", state.name, i,
                                problem.c_str());
                }
                CHECK(shell.targets().index_of(ui::kTargetBack) >= 0);  // "← Settings"
                shell.handle(hold(Button::Up), at += 10);
                CHECK(shell.settings_page() == ui::SettingsPage::List);
                shell.render(f.canvas);
                CHECK(targets_fit(shell.targets(), f.canvas, &problem));
            }
            // What the Phone page offers in each state.
            shell.handle(tap_target(shell, ui::kTargetPhonePage, turn), at += 10);
            shell.render(f.canvas);
            const bool open = shell.targets().index_of(ui::kTargetPhoneOpen) >= 0;
            const bool stop = shell.targets().index_of(ui::kTargetPhoneStop) >= 0;
            const bool setup = shell.targets().index_of(ui::kTargetWifiSetup) >= 0;
            CHECK(open == (state.saved && state.activity == ui::NetActivity::Off));
            CHECK(stop == (state.activity == ui::NetActivity::Portal));
            CHECK(setup == (state.ready && !state.saved));
            CHECK(shell.take_net_request() == ui::Shell::NetRequest::None);  // looking doesn't start it
            shell.handle(hold(Button::Up), at += 10);
            shell.render(f.canvas);
        }
    }
}

// The Phone page from elsewhere: the status pill and the library's Add books
// open it, and Back returns where it came from.
void test_phone_page_routes()
{
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    using Request = ui::Shell::NetRequest;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.attach_reader();
    ui::NetView net;
    net.revision = 1;
    net.ready = true;
    net.wifi_saved = true;
    shell.set_net(net);
    shell.render(f.canvas);

    // Off: the Companion page has no pill to tap.
    CHECK(shell.targets().index_of(ui::kTargetStatusPill) < 0);

    // The library: Add books starts the page and opens it.
    shell.handle(tap_target(shell, ui::kTargetTabBase + 1, Turn::Landscape), 100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolReader, Turn::Landscape), 200);
    shell.take_reader_request();
    ui::ReaderScreen &reader = *shell.reader();
    reader.set_shelf(ui::ReaderScreen::Shelf::NoCard, {});
    shell.reader_updated();
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetLibraryPhone) < 0);  // no card, nowhere for books
    reader.set_shelf(ui::ReaderScreen::Shelf::Empty, {});
    shell.reader_updated();
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetLibraryPhone) >= 0);
    ui::LibraryEntry entry;
    entry.file = "short.txt";
    entry.title = "Short";
    reader.set_shelf(ui::ReaderScreen::Shelf::Ready, {entry});
    shell.reader_updated();
    shell.render(f.canvas);
    std::string problem;
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetLibraryPhone, Turn::Landscape), 300);
    CHECK(shell.take_net_request() == Request::OpenPortal);
    CHECK(shell.tab() == ui::Tab::Settings && shell.settings_page() == ui::SettingsPage::Phone);
    shell.render(f.canvas);
    CHECK(std::strcmp(shell.status().title, "← Library") == 0);
    net.revision = 2;
    net.activity = ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetPhoneBack, Turn::Landscape), 400);
    CHECK(shell.tab() == ui::Tab::Tools && shell.tool() == ui::Shell::Tool::Reader);
    shell.render(f.canvas);

    // The library shows the open page's pill; tapping it shows the Phone page
    // (nothing new started), and the title goes back.
    CHECK(shell.status().job_is_target && shell.targets().index_of(ui::kTargetStatusPill) >= 0);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetStatusPill, Turn::Landscape), 500);
    CHECK(shell.settings_page() == ui::SettingsPage::Phone);
    CHECK(shell.take_net_request() == Request::None);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetBack, Turn::Landscape), 600);  // "← Library"
    CHECK(shell.tool() == ui::Shell::Tool::Reader);
    shell.render(f.canvas);

    // From Companion, in portrait too: the pill and the back target share the strip.
    pip::state::ScreenPrefs prefs;
    prefs.portrait = true;
    shell.set_screen(prefs);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetTabBase + 0, Turn::PortraitClockwise), 700);
    shell.render(f.canvas);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetStatusPill, Turn::PortraitClockwise), 800);
    CHECK(shell.settings_page() == ui::SettingsPage::Phone);
    shell.render(f.canvas);
    CHECK(std::strcmp(shell.status().title, "← Companion") == 0);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetPhoneStop, Turn::PortraitClockwise), 900);
    CHECK(shell.take_net_request() == Request::ClosePortal);
    shell.handle(hold(Button::Up), 1000);
    CHECK(shell.tab() == ui::Tab::Companion);

    // A low battery refuses the page: it isn't left "joining".
    net.revision = 3;
    net.activity = ui::NetActivity::Off;
    net.address[0] = '\0';
    shell.set_net(net);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetTabBase + 2, Turn::PortraitClockwise), 1100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetPhonePage, Turn::PortraitClockwise), 1200);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetPhoneOpen, Turn::PortraitClockwise), 1300);
    CHECK(shell.take_net_request() == Request::OpenPortal);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetPhoneOpen) < 0);  // joining
    shell.radio_refused(1400);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetPhoneOpen) >= 0);
    // Back from a Phone page opened from the list goes to the list.
    shell.handle(hold(Button::Up), 1500);
    CHECK(shell.tab() == ui::Tab::Settings && shell.settings_page() == ui::SettingsPage::List);
}

// A new Pip, with no screen.json yet, starts upright like Seeed's own
// firmware (2026-12-15), the Reader's pages turned to match.
void test_fresh_screen()
{
    namespace st = pip::state;
    const st::ScreenPrefs fresh = st::fresh_screen();
    CHECK(fresh.portrait && !fresh.turned && fresh.seq == 0);
    CHECK(fresh.sleep == st::SleepShow::Pip && fresh.picture.empty() && fresh.outfits);
    CHECK(!st::ScreenPrefs{}.portrait);  // the struct's own default stays landscape
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.attach_reader();
    shell.set_screen(fresh);
    CHECK(shell.render(f.canvas) == pip::gfx::Turn::PortraitClockwise && f.canvas.width() == 480);
    CHECK(shell.reader()->clockwise());
}

void test_shell_orientation()
{
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    pip::state::Journal journal;
    shell.attach_journal(journal);
    shell.attach_reader();
    ui::NetView net;
    net.revision = 1;
    net.ready = true;
    net.wifi_saved = true;
    std::snprintf(net.networks[0], sizeof(net.networks[0]), "HomeNet");
    shell.set_net(net);

    // Landscape, as always, until Settings says otherwise.
    CHECK(shell.frame_turn() == Turn::Landscape);
    CHECK(shell.render(f.canvas) == Turn::Landscape && f.canvas.width() == 800);
    std::string problem;
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetTabBase + 2, Turn::Landscape), 100);  // Settings
    shell.render(f.canvas);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetScreen, Turn::Landscape), 200);
    shell.render(f.canvas);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    CHECK(shell.targets().index_of(ui::kTargetScreenPortrait) >= 0);

    // Portrait: the Reader's pages were turned clockwise, so the screen is too.
    shell.handle(tap_target(shell, ui::kTargetScreenPortrait, Turn::Landscape), 300);
    CHECK(shell.take_screen_changed() && !shell.take_screen_changed());
    CHECK(shell.screen().portrait && !shell.screen().turned);
    CHECK(shell.frame_turn() == Turn::PortraitClockwise);
    CHECK(shell.render(f.canvas) == Turn::PortraitClockwise);
    CHECK(f.canvas.width() == 480 && f.canvas.height() == 800 && is_mono(f.canvas));
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    if (!problem.empty()) {
        std::printf("  portrait Screen page: %s\n", problem.c_str());
        problem.clear();
    }

    // Each tab in portrait: targets fit, and taps arrive through the turn.
    const Turn turn = Turn::PortraitClockwise;
    for (int tab = 0; tab < ui::kTabCount; ++tab) {
        shell.handle(tap_target(shell, ui::kTargetTabBase + tab, turn), 400 + tab * 100);
        CHECK(static_cast<int>(shell.tab()) == tab);
        shell.render(f.canvas);
        CHECK(f.canvas.width() == 480 && targets_fit(shell.targets(), f.canvas, &problem));
        if (!problem.empty()) {
            std::printf("  portrait tab %d: %s\n", tab, problem.c_str());
            problem.clear();
        }
    }
    // Settings' other pages.
    shell.handle(tap_target(shell, ui::kTargetNetworks, turn), 900);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetNetworkForget) >= 0);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    if (!problem.empty()) {
        std::printf("  portrait networks: %s\n", problem.c_str());
        problem.clear();
    }
    shell.handle(tap_target(shell, ui::kTargetNetworksBack, turn), 1000);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetScreen) >= 0);

    // A swipe across the portrait screen, right to left, is the next tab:
    // on the landscape touch screen that's a swipe down.
    shell.handle(tap_target(shell, ui::kTargetTabBase + 0, turn), 1100);
    shell.render(f.canvas);
    Event swipe;
    swipe.kind = Kind::SwipeDown;
    swipe.x = 400;
    swipe.y = 100;
    shell.handle(swipe, 1200);
    CHECK(shell.tab() == ui::Tab::Tools);
    shell.render(f.canvas);

    // Focus has a portrait layout: its taps arrive through the turn.
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolFocus, turn), 1300);
    CHECK(shell.tool() == ui::Shell::Tool::Focus);
    CHECK(shell.render(f.canvas) == Turn::PortraitClockwise && targets_fit(shell.targets(), f.canvas));
    const uint32_t minutes = timer.work_minutes();
    shell.handle(tap_target(shell, ui::kTargetFocusMore, turn), 1400);
    CHECK(timer.work_minutes() > minutes);  // the next preset
    shell.handle(hold(Button::Up), 1450);  // back to the grid
    shell.render(f.canvas);

    // The Reader's library is portrait too.
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolReader, turn), 1460);
    CHECK(shell.tool() == ui::Shell::Tool::Reader);
    CHECK(shell.render(f.canvas) == Turn::PortraitClockwise && f.canvas.width() == 480);
    shell.take_reader_request();
    shell.handle(hold(Button::Up), 1470);  // back to the grid
    shell.render(f.canvas);

    // A life counter game for four keeps its table layout, drawn in
    // landscape; its taps map as landscape.
    pip::state::LifeGame life;
    pip::state::new_life_game(life, 4, 20);
    shell.attach_life(life);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolLife, turn), 1480);
    CHECK(shell.tool() == ui::Shell::Tool::Life);
    CHECK(shell.render(f.canvas) == Turn::Landscape && f.canvas.width() == 800);
    shell.handle(tap_target(shell, ui::kTargetLifePlus + 0, Turn::Landscape), 1490);
    CHECK(life.life[0] == 21);
    shell.handle(tap_target(shell, ui::kTargetLifeMenu, Turn::Landscape), 1495);
    CHECK(shell.render(f.canvas) == Turn::PortraitClockwise);  // its menu is held upright
    shell.handle(tap_target(shell, ui::kTargetLifeLeave, turn), 1498);
    CHECK(shell.tool() == ui::Shell::Tool::None);
    shell.handle(hold(Button::Up), 1500);  // the grid, in portrait
    CHECK(shell.render(f.canvas) == Turn::PortraitClockwise);

    // Turned around: counter-clockwise, and the Reader's pages follow.
    shell.handle(tap_target(shell, ui::kTargetTabBase + 2, turn), 1600);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetScreen, turn), 1700);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetScreenTurn, turn), 1800);
    CHECK(shell.take_screen_changed() && shell.screen().turned);
    CHECK(shell.render(f.canvas) == Turn::PortraitCounter);
    CHECK(!shell.reader()->clockwise() && shell.reader()->take_moved());
    // Holding Up leaves the Screen page.
    shell.handle(hold(Button::Up), 1900);
    shell.render(f.canvas);
    CHECK(shell.tab() == ui::Tab::Settings && shell.targets().index_of(ui::kTargetScreen) >= 0);

    // The sleep screen and messages are held the same way.
    CHECK(shell.render_sleep(f.canvas, 2000) == Turn::PortraitCounter && f.canvas.width() == 480);
    CHECK(shell.render_message(f.canvas, ui::Expression::Happy, "Updated!", "Restarting.") == Turn::PortraitCounter);
    shell.render(f.canvas);  // the sleep screen has no targets: back to Settings

    // Landscape turned around is upside down.
    shell.handle(tap_target(shell, ui::kTargetScreen, Turn::PortraitCounter), 2100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetScreenLandscape, Turn::PortraitCounter), 2200);
    CHECK(shell.take_screen_changed() && !shell.screen().portrait && !shell.screen().turned);
    CHECK(shell.render(f.canvas) == Turn::Landscape);
    shell.handle(tap_target(shell, ui::kTargetScreenTurn, Turn::Landscape), 2300);
    CHECK(shell.render(f.canvas) == Turn::LandscapeFlipped && f.canvas.width() == 800);
    shell.handle(tap_target(shell, ui::kTargetScreenBack, Turn::LandscapeFlipped), 2400);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetScreen) >= 0);

    // The setting round-trips through screen.json, newest copy first.
    pip::state::ScreenPrefs prefs;
    prefs.seq = 7;
    prefs.portrait = true;
    pip::state::ScreenPrefs read;
    CHECK(pip::state::from_json(pip::state::to_json(prefs), read) && read.seq == 7 && read.portrait && !read.turned);
    prefs.seq = 9;
    prefs.turned = true;
    CHECK(pip::state::load_newest({pip::state::to_json(read), "{\"v\":1}", pip::state::to_json(prefs)}, read) == 2 &&
          read.turned);
    CHECK(pip::state::from_json("{\"v\":1,\"seq\":1,\"portrait\":true,\"turned\":false}", read) &&
          read.sleep == pip::state::SleepShow::Pip && read.picture.empty());  // version 1, before the sleep choice
    CHECK(!pip::state::from_json("{\"v\":3,\"seq\":1,\"portrait\":true,\"turned\":false}", read));
    CHECK(!pip::state::from_json("{\"v\":2,\"seq\":1,\"portrait\":true,\"turned\":false}", read));
    prefs.sleep = pip::state::SleepShow::PictureWithPip;
    prefs.picture = "Beach day.p2b";
    CHECK(pip::state::from_json(pip::state::to_json(prefs), read) &&
          read.sleep == pip::state::SleepShow::PictureWithPip && read.picture == "Beach day.p2b");
    CHECK(!pip::state::from_json(
        "{\"v\":2,\"seq\":1,\"portrait\":true,\"turned\":false,\"sleep\":\"sometimes\",\"picture\":\"\"}", read));

    // Pictures (plan §4.5): the .p2b header and names.
    namespace gfx = pip::gfx;
    uint8_t header[gfx::kPictureHeaderBytes];
    gfx::PictureInfo info{480, 800};
    gfx::write_picture_header(info, header);
    gfx::PictureInfo back;
    CHECK(gfx::parse_picture_header(header, sizeof(header), back) && back.width == 480 && back.portrait());
    CHECK(gfx::kPictureFileBytes == 96016);
    header[8] = 0x21;  // 801 wide
    CHECK(!gfx::parse_picture_header(header, sizeof(header), back));
    gfx::write_picture_header({800, 480}, header);
    header[4] = 2;
    CHECK(!gfx::parse_picture_header(header, sizeof(header), back));
    CHECK(!gfx::parse_picture_header(header, 15, back));
    CHECK(gfx::picture_name("IMG_2034.JPG") == "IMG_2034.p2b");
    CHECK(gfx::picture_name("C:\\Photos\\Beach day (2).heic") == "Beach day (2).p2b");
    CHECK(gfx::picture_name("../../pip/x.png") == "x.p2b");
    CHECK(gfx::picture_name("Caf\xC3\xA9 & bar.jpeg") == "Caf_ _ bar.p2b");
    CHECK(gfx::picture_name("...") == "picture.p2b" && gfx::picture_name("") == "picture.p2b");
    CHECK(gfx::picture_name(std::string(80, 'a') + ".png") == std::string(48, 'a') + ".p2b");
    CHECK(gfx::is_picture_name("IMG_2034.p2b") && gfx::is_picture_name("Beach day (2).p2b"));
    CHECK(!gfx::is_picture_name("../x.p2b") && !gfx::is_picture_name("x.png") && !gfx::is_picture_name(".p2b"));
    // Shrinking: a 3 × 3 block of black, two-thirds black, and white.
    std::vector<uint8_t> big(120 * 6);
    std::vector<uint8_t> small(40 * 2);
    Canvas from(120, 6, big.data());
    Canvas to(40, 2, small.data());
    from.clear(Gray::White);
    to.clear(Gray::White);
    from.fill_rect({0, 0, 3, 3}, Gray::Black);
    from.fill_rect({3, 0, 3, 2}, Gray::Black);
    gfx::draw_shrunk(to, from, {0, 0, 120, 6}, 3, 0, 0);
    CHECK(to.pixel(0, 0) == Gray::Black && to.pixel(1, 0) == Gray::Dark && to.pixel(2, 0) == Gray::White);
}

// Covers in 256 grays (plan §4.4): fitting, resampling, dithering, .g8 files.
void test_gray_images()
{
    namespace gfx = pip::gfx;
    using gfx::Gray;
    const gfx::Size thumb = gfx::fit_size(1663, 2560, 48, 72);
    CHECK(thumb.w == 47 && thumb.h == 72);
    const gfx::Size whole = gfx::fit_size(1663, 2560, 480, 800);
    CHECK(whole.w == 480 && whole.h == 739);
    const gfx::Size wide = gfx::fit_size(800, 480, 480, 800);
    CHECK(wide.w == 480 && wide.h == 288);
    CHECK(gfx::fit_size(0, 10, 5, 5).w == 0);

    // Shrinking averages; growing goes smoothly between.
    const gfx::GrayImage four{2, 2, {0, 100, 200, 255}};
    gfx::GrayImage one = gfx::resample(gfx::view_of(four), 1, 1);
    CHECK(one.width == 1 && one.height == 1 && one.pixels[0] == 139);
    const gfx::GrayImage ends{2, 1, {0, 255}};
    gfx::GrayImage grown = gfx::resample(gfx::view_of(ends), 8, 1);
    bool rising = grown.pixels.front() == 0 && grown.pixels.back() == 255;
    for (int x = 1; x < 8; ++x) {
        rising = rising && grown.pixels[static_cast<size_t>(x)] >= grown.pixels[static_cast<size_t>(x - 1)];
    }
    CHECK(rising);
    CHECK(gfx::resample({}, 4, 4).empty());

    // Dithering a flat middle gray: Dark and Light for four tones, black and
    // white for two; white stays white. Fitted and centred in its box.
    std::vector<uint8_t> bytes(64 * 64 / 4);
    gfx::Canvas canvas(64, 64, bytes.data());
    const gfx::GrayImage middle{32, 32, std::vector<uint8_t>(32 * 32, 128)};
    const auto count = [&](Gray gray, const gfx::Rect &r) {
        int n = 0;
        for (int y = r.y; y < r.bottom(); ++y) {
            for (int x = r.x; x < r.right(); ++x) {
                n += canvas.pixel(x, y) == gray ? 1 : 0;
            }
        }
        return n;
    };
    canvas.clear(Gray::White);
    gfx::Rect at = gfx::draw_gray(canvas, gfx::view_of(middle), {0, 0, 64, 64}, gfx::Tones::Four);
    CHECK(at.x == 0 && at.w == 64 && at.h == 64);
    CHECK(count(Gray::Dark, at) > 64 * 64 / 4 && count(Gray::Light, at) > 64 * 64 / 4 &&
          count(Gray::Black, at) == 0 && count(Gray::White, at) == 0);
    canvas.clear(Gray::White);
    gfx::draw_gray(canvas, gfx::view_of(middle), {0, 0, 64, 64}, gfx::Tones::Two);
    const int black = count(Gray::Black, {0, 0, 64, 64});
    CHECK(black > 64 * 64 * 4 / 10 && black < 64 * 64 * 6 / 10 && count(Gray::Dark, {0, 0, 64, 64}) == 0);
    const gfx::GrayImage tall{10, 20, std::vector<uint8_t>(200, 255)};
    canvas.clear(Gray::Black);
    at = gfx::draw_gray(canvas, gfx::view_of(tall), {0, 0, 40, 40}, gfx::Tones::Two);
    CHECK(at.x == 10 && at.y == 0 && at.w == 20 && at.h == 40);
    CHECK(count(Gray::White, at) == 20 * 40 && canvas.pixel(5, 5) == Gray::Black);

    // The .g8 file.
    const gfx::GrayImage small{3, 2, {1, 2, 3, 4, 5, 6}};
    const std::string file = gfx::gray_to_bytes(small);
    gfx::GrayImage back;
    CHECK(file.size() == gfx::kGrayHeaderBytes + 6 && file.compare(0, 4, "PIPG") == 0);
    CHECK(gfx::gray_from_bytes(file, back) && back.width == 3 && back.height == 2 && back.pixels == small.pixels);
    CHECK(!gfx::gray_from_bytes(file.substr(0, file.size() - 1), back));
    std::string other = file;
    other[4] = 2;
    CHECK(!gfx::gray_from_bytes(other, back));
    const std::string huge = gfx::gray_to_bytes({5000, 1, {}});
    int w = 0;
    int h = 0;
    CHECK(!gfx::parse_gray_header(reinterpret_cast<const uint8_t *>(huge.data()), huge.size(), w, h));
}

// The sleep screen showing the book being read (plan §4.5).
void test_book_sleep()
{
    using pip::gfx::Gray;
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    namespace st = pip::state;
    Frame f;
    st::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    shell.set_battery(64);

    // "book" in screen.json; a name Pip doesn't know isn't loaded.
    st::ScreenPrefs prefs;
    prefs.seq = 4;
    prefs.sleep = st::SleepShow::Book;
    prefs.picture = "Cat.p2b";
    st::ScreenPrefs read;
    CHECK(st::from_json(st::to_json(prefs), read) && read.sleep == st::SleepShow::Book && read.picture == "Cat.p2b");
    std::string json = st::to_json(prefs);
    json.replace(json.find("\"book\""), 6, "\"books\"");
    CHECK(!st::from_json(json, read));
    CHECK(!st::shows_picture(st::SleepShow::Book) && st::shows_picture(st::SleepShow::PictureWithPip));

    // Chosen, but no book handed over: snoozing Pip, as when Pip is chosen.
    Frame plain;
    st::ScreenPrefs pip_only = prefs;
    pip_only.sleep = st::SleepShow::Pip;
    shell.set_screen(pip_only);
    shell.render_sleep(plain.canvas, 900);
    shell.set_screen(prefs);
    CHECK(shell.render_sleep(f.canvas, 900) == Turn::Landscape);
    CHECK(std::memcmp(f.canvas.data(), plain.canvas.data(), pip::gfx::kGrayFrameBytes) == 0);

    // A cover, in four grays, beside the title and Pip; upright when held so.
    pip::gfx::GrayImage cover{300, 460, std::vector<uint8_t>(300 * 460)};
    for (int y = 0; y < 460; ++y) {
        for (int x = 0; x < 300; ++x) {
            cover.pixels[static_cast<size_t>(y) * 300 + x] = static_cast<uint8_t>((x + y) * 255 / 760);
        }
    }
    ui::BookSleep book;
    book.title = "Moby Dick; Or, The Whale";
    book.author = "Herman Melville";
    book.percent = 34;
    book.cover = pip::gfx::view_of(cover);
    shell.set_sleep_book(&book);
    const auto grays_in = [&](const pip::gfx::Rect &r) {
        int dark = 0;
        int light = 0;
        for (int y = r.y; y < r.bottom(); ++y) {
            for (int x = r.x; x < r.right(); ++x) {
                dark += f.canvas.pixel(x, y) == Gray::Dark ? 1 : 0;
                light += f.canvas.pixel(x, y) == Gray::Light ? 1 : 0;
            }
        }
        return std::min(dark, light);
    };
    CHECK(shell.render_sleep(f.canvas, 900) == Turn::Landscape && f.canvas.width() == 800);
    CHECK(grays_in({24, 24, 320, 432}) > 5000);
    prefs.portrait = true;
    shell.set_screen(prefs);
    CHECK(shell.render_sleep(f.canvas, 900) == Turn::PortraitClockwise && f.canvas.width() == 480);
    CHECK(grays_in({24, 24, 432, 560}) > 5000);
    // Without a picture: a plain cover, in black and white.
    book.cover = {};
    shell.set_sleep_book(&book);
    shell.render_sleep(f.canvas, 900);
    CHECK(grays_in({24, 24, 432, 560}) == 0);
    bool ink = false;
    for (int x = 60; x < 420 && !ink; ++x) {
        ink = f.canvas.pixel(x, 170) == Gray::Black;
    }
    CHECK(ink);  // the title on it
    shell.set_sleep_book(nullptr);
    shell.render_sleep(f.canvas, 900);
    CHECK(grays_in({24, 24, 432, 560}) > 0);  // snoozing Pip again, in its grays
}

// Plan §3.16 part 2: the tools held upright, each screen's targets on the
// canvas and apart, and taps through the turn.
// --- Listening (Phase 5 increment 1): made-up 802.11 frames ---------------------------

using Bytes = std::vector<uint8_t>;

void put_address(Bytes &frame, const uint8_t *address)
{
    frame.insert(frame.end(), address, address + 6);
}

// A beacon (or, with probe, a probe response) from `bssid` with the given name and DS channel.
Bytes beacon_frame(const uint8_t *bssid, const std::string &ssid, int channel, bool probe = false,
                   bool zeroed_name = false)
{
    static const uint8_t kBroadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    Bytes f = {static_cast<uint8_t>(probe ? 0x50 : 0x80), 0x00, 0x00, 0x00};
    put_address(f, kBroadcast);
    put_address(f, bssid);
    put_address(f, bssid);
    f.insert(f.end(), {0x10, 0x00});                          // sequence
    f.insert(f.end(), 8, 0x00);                               // timestamp
    f.insert(f.end(), {0x64, 0x00, 0x11, 0x04});              // interval, capabilities
    f.push_back(0x00);
    f.push_back(static_cast<uint8_t>(ssid.size()));
    for (char c : ssid) {
        f.push_back(zeroed_name ? 0 : static_cast<uint8_t>(c));
    }
    f.insert(f.end(), {0x01, 0x04, 0x82, 0x84, 0x8B, 0x96});  // rates
    if (channel > 0) {
        f.insert(f.end(), {0x03, 0x01, static_cast<uint8_t>(channel)});
    }
    return f;
}

Bytes leave_frame(const uint8_t *bssid, bool deauth, bool broadcast = true, bool protected_frame = false)
{
    static const uint8_t kBroadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    static const uint8_t kStation[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    Bytes f = {static_cast<uint8_t>(deauth ? 0xC0 : 0xA0), static_cast<uint8_t>(protected_frame ? 0x40 : 0x00), 0x3A,
               0x01};
    put_address(f, broadcast ? kBroadcast : kStation);
    put_address(f, bssid);
    put_address(f, bssid);
    f.insert(f.end(), {0x20, 0x00, 0x07, 0x00});  // sequence, reason 7
    return f;
}

// An EAPOL-Key frame of the four-way handshake between `bssid` and a station.
// message 0: a group key frame. wpa_m4: message 4 the WPA way (Secure clear, zero nonce).
Bytes eapol_frame(const uint8_t *bssid, int message, bool qos = true, bool wpa_m4 = false)
{
    static const uint8_t kStation[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const bool from_ap = message == 1 || message == 3 || message == 0;
    Bytes f = {static_cast<uint8_t>(qos ? 0x88 : 0x08), static_cast<uint8_t>(from_ap ? 0x02 : 0x01), 0x2C, 0x00};
    if (from_ap) {
        put_address(f, kStation);
        put_address(f, bssid);
        put_address(f, bssid);
    } else {
        put_address(f, bssid);
        put_address(f, kStation);
        put_address(f, bssid);
    }
    f.insert(f.end(), {0x30, 0x00});
    if (qos) {
        f.insert(f.end(), {0x07, 0x00});
    }
    f.insert(f.end(), {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E});
    unsigned info = 0;
    switch (message) {
    case 1:
        info = 0x008A;
        break;
    case 2:
        info = 0x010A;
        break;
    case 3:
        info = 0x13CA;
        break;
    case 4:
        info = wpa_m4 ? 0x010A : 0x030A;
        break;
    default:
        info = 0x0382;  // group
        break;
    }
    f.insert(f.end(), {0x02, 0x03, 0x00, 0x5F, 0x02, static_cast<uint8_t>(info >> 8), static_cast<uint8_t>(info),
                       0x00, 0x10});
    f.insert(f.end(), 8, 0x01);  // replay counter
    const bool nonce = message == 1 || message == 2 || message == 3;
    f.insert(f.end(), 32, static_cast<uint8_t>(nonce ? 0x5A : 0x00));
    f.insert(f.end(), 16 + 8 + 8 + 16, 0x00);  // IV, RSC, ID, MIC
    f.insert(f.end(), {0x00, 0x00});           // key data length
    return f;
}

void test_listen_tally()
{
    namespace net = pip::net;
    const uint8_t a[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x01};
    const uint8_t b[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x02};
    const uint8_t c[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x03};
    const uint8_t d[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x04};
    const uint8_t group[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const auto feed = [](net::ListenTally &t, const Bytes &f, int channel, uint32_t at, int rssi = -50) {
        t.feed(f.data(), f.size(), channel, rssi, at);
    };

    // Which handshake message an EAPOL-Key body is.
    for (int m = 1; m <= 4; ++m) {
        const Bytes f = eapol_frame(a, m);
        CHECK(net::handshake_message(f.data() + 26 + 8, f.size() - 26 - 8) == m);
    }
    {
        const Bytes wpa = eapol_frame(a, 4, true, true);
        CHECK(net::handshake_message(wpa.data() + 34, wpa.size() - 34) == 4);
        const Bytes group_key = eapol_frame(a, 0);
        CHECK(net::handshake_message(group_key.data() + 34, group_key.size() - 34) == 0);
        const uint8_t eap[] = {0x02, 0x00, 0x00, 0x05, 0x01, 0x01, 0x00};  // an EAP packet, not a key
        CHECK(net::handshake_message(eap, sizeof(eap)) == 0);
        CHECK(net::handshake_message(wpa.data() + 34, 6) == 0);  // too short
        CHECK(net::handshake_message(nullptr, 40) == 0);
        const Bytes m2 = eapol_frame(a, 2);
        CHECK(net::handshake_message(m2.data() + 34, 20) == 2);  // no nonce to look at: message 2
    }

    // A network's key stays its own while the list re-sorts, and never finds
    // another network, not even in a later session.
    {
        static net::ListenTally k;
        k.reset();
        net::Listening rows;
        uint8_t got[6] = {};
        feed(k, leave_frame(a, true), 6, 100);
        feed(k, leave_frame(a, true), 6, 200);
        feed(k, leave_frame(b, true), 1, 300);
        k.fill(rows);
        CHECK(rows.notable_count == 2);
        const uint32_t key_a = rows.notable[0].key;
        const uint32_t key_b = rows.notable[1].key;
        CHECK(key_a != 0 && key_b != 0 && key_a != key_b);
        CHECK(k.bssid_of(key_a, got) && std::memcmp(got, a, 6) == 0);
        for (int i = 0; i < 4; ++i) {
            feed(k, leave_frame(b, true), 1, 400 + i);  // b overtakes a
        }
        k.fill(rows);
        CHECK(rows.notable[0].key == key_b && rows.notable[1].key == key_a);
        CHECK(k.bssid_of(key_a, got) && std::memcmp(got, a, 6) == 0);
        CHECK(k.bssid_of(key_b, got) && std::memcmp(got, b, 6) == 0);
        CHECK(!k.bssid_of(0, got) && !k.bssid_of(key_b + 50, got));
        k.reset();
        feed(k, leave_frame(c, true), 6, 100);
        CHECK(!k.bssid_of(key_a, got) && !k.bssid_of(key_b, got));
        k.fill(rows);
        CHECK(k.bssid_of(rows.notable[0].key, got) && std::memcmp(got, c, 6) == 0);
    }

    static net::ListenTally t;  // 5 KB
    t.reset();
    net::Listening out;
    t.fill(out);
    CHECK(out.frames == 0 && out.networks == 0 && out.notable_count == 0);

    // Beacons: each network on its own channel, heard while tuned next door.
    feed(t, beacon_frame(a, "Willow Lane", 6), 5, 100);
    feed(t, beacon_frame(a, "Willow Lane", 6), 6, 200);
    feed(t, beacon_frame(b, "Odd\x01name\x7f", 1), 1, 300);
    feed(t, beacon_frame(c, "secret", 11, false, true), 11, 400);  // hidden: a zeroed name
    feed(t, beacon_frame(d, "", 0), 3, 500);                       // no DS channel: where it was heard
    CHECK(t.networks() == 4 && t.frames() == 5 && t.events() == 0);
    t.fill(out);
    CHECK(out.networks == 4 && out.networks_on[6] == 1 && out.networks_on[1] == 1 && out.networks_on[11] == 1 &&
          out.networks_on[3] == 1 && out.networks_on[5] == 0);

    // beaconing_bssids returns every beaconing network's address (for the Seen
    // store's "networks met"), and honours the cap.
    uint8_t beacons[net::ListenTally::kMaxNetworks][6];
    const int bn = t.beaconing_bssids(beacons, net::ListenTally::kMaxNetworks);
    CHECK(bn == 4);
    const auto has_beacon = [&](const uint8_t m[6]) {
        for (int i = 0; i < bn; ++i) {
            if (std::memcmp(beacons[i], m, 6) == 0) {
                return true;
            }
        }
        return false;
    };
    CHECK(has_beacon(a) && has_beacon(b) && has_beacon(c) && has_beacon(d));
    CHECK(t.beaconing_bssids(beacons, 2) == 2);  // the cap holds

    feed(t, beacon_frame(c, "secret", 11, true), 11, 600);  // a probe response names the hidden one
    feed(t, beacon_frame(c, "secret", 11, false, true), 11, 700);  // ...and a zeroed beacon keeps it

    // Rates: frames a second per channel, smoothed over visits.
    static net::ListenTally r;
    r.reset();
    for (int i = 0; i < 50; ++i) {
        feed(r, beacon_frame(a, "Willow Lane", 6), 6, 1000);
    }
    r.dwell_done(6, 250);
    r.fill(out);
    CHECK(out.rate[6] == 200 && out.rate[1] == 0);
    r.dwell_done(6, 250);  // a quiet visit
    r.fill(out);
    CHECK(out.rate[6] == 125);
    r.dwell_done(0, 250);
    r.dwell_done(15, 250);
    r.dwell_done(6, 0);
    r.fill(out);
    CHECK(out.rate[6] == 125);

    // Deauth and disassoc: counted per network, protected or not; ten in ten
    // seconds is a burst, counted once per window.
    const uint32_t events_before = t.events();
    for (int i = 0; i < 9; ++i) {
        feed(t, leave_frame(a, true, i % 2 == 0, i == 3), 6, 1000 + i * 500);
    }
    CHECK(t.events() == events_before + 1);  // the first on this network
    t.fill(out);
    CHECK(out.deauth == 9 && out.bursts == 0 && out.notable_count == 1 && out.notable[0].most == 9);
    feed(t, leave_frame(a, true), 6, 6000);
    CHECK(t.events() == events_before + 2);
    for (int i = 0; i < 5; ++i) {
        feed(t, leave_frame(a, false), 6, 6100 + i * 100);
    }
    t.fill(out);
    CHECK(out.deauth == 10 && out.disassoc == 5 && out.bursts == 1 && out.notable[0].most == 15);
    CHECK(std::strcmp(out.notable[0].ssid, "Willow Lane") == 0 && out.notable[0].channel == 6);
    for (int i = 0; i < 10; ++i) {
        feed(t, leave_frame(a, true), 6, 20000 + i * 100);  // a new window
    }
    t.fill(out);
    CHECK(out.bursts == 2 && out.notable[0].most == 15 && out.notable[0].deauth == 20);
    feed(t, leave_frame(group, true), 6, 21000);  // no network to pin it on
    t.fill(out);
    CHECK(out.deauth == 21 && out.notable_count == 1);

    // EAPOL: messages 1 and 2 within five seconds are a handshake; 3 and 4
    // in the same window don't count again; a later one does.
    const uint32_t before_handshake = t.events();
    feed(t, eapol_frame(b, 1), 1, 30000);
    CHECK(t.events() == before_handshake);
    feed(t, eapol_frame(b, 2, false), 1, 30040);
    CHECK(t.events() == before_handshake + 1);
    feed(t, eapol_frame(b, 3), 1, 30080);
    feed(t, eapol_frame(b, 4, false), 1, 30120);
    feed(t, eapol_frame(b, 0), 1, 31000);  // a group key: EAPOL, not a handshake
    feed(t, eapol_frame(b, 1), 1, 40000);
    feed(t, eapol_frame(b, 4, true, true), 1, 40100);
    t.fill(out);
    CHECK(out.eapol == 7 && out.handshakes == 2 && out.notable_count == 2);
    CHECK(out.notable[0].most == 15);  // the burst first
    CHECK(std::strcmp(out.notable[1].ssid, "Odd?name?") == 0 && out.notable[1].handshakes == 2 &&
          out.notable[1].eapol == 7);
    feed(t, eapol_frame(b, 1), 1, 50000);  // one message alone isn't a handshake
    t.fill(out);
    CHECK(out.handshakes == 2);

    // Frames that aren't EAPOL, or aren't anything: counted as frames only.
    {
        Bytes protected_frame = eapol_frame(c, 1);
        protected_frame[1] |= 0x40;
        Bytes null_frame = eapol_frame(c, 2, false);
        null_frame[0] = 0x48;  // null data
        Bytes four_address = eapol_frame(c, 1, false);
        four_address[1] = 0x03;
        four_address.insert(four_address.begin() + 24, 6, 0x02);
        Bytes wrong_version = beacon_frame(d, "x", 4);
        wrong_version[0] |= 0x01;
        const uint32_t frames = t.frames();
        feed(t, protected_frame, 11, 60000);
        feed(t, null_frame, 11, 60000);
        feed(t, four_address, 11, 60000);
        feed(t, wrong_version, 4, 60000);
        const uint8_t tiny[] = {0x80, 0x00, 0x00};
        t.feed(tiny, sizeof(tiny), 4, -50, 60000);
        t.feed(nullptr, 40, 4, -50, 60000);
        Bytes cut = beacon_frame(a, "Willow Lane", 6);
        cut[37] = 200;  // the name runs past the end
        feed(t, cut, 6, 60000);
        Bytes short_mgmt = leave_frame(a, true);
        short_mgmt.resize(20);
        feed(t, short_mgmt, 6, 60000);
        t.fill(out);
        CHECK(t.frames() == frames + 5 && out.eapol == 9 && out.notable_count == 2 && out.deauth == 21);
    }

    // The table: 64 networks; a newcomer with something to show replaces the
    // quietest beacon-only one, and the count of networks heard stays.
    static net::ListenTally full;
    full.reset();
    uint8_t bssid[6] = {0x00, 0x22, 0x44, 0x66, 0x00, 0x00};
    for (int i = 0; i < net::ListenTally::kMaxNetworks; ++i) {
        bssid[5] = static_cast<uint8_t>(i);
        feed(full, beacon_frame(bssid, "n" + std::to_string(i), 1 + i % 11), 1 + i % 11, 1000 + i);
    }
    CHECK(full.networks() == 64);
    bssid[4] = 1;
    bssid[5] = 0;
    feed(full, leave_frame(bssid, true), 6, 5000);
    CHECK(full.networks() == 64 && full.overflow() == 0);
    full.fill(out);
    CHECK(out.notable_count == 1 && out.notable[0].ssid[0] == '\0' && out.notable[0].channel == 6);
    for (int i = 1; i < net::ListenTally::kMaxNetworks; ++i) {
        bssid[5] = static_cast<uint8_t>(i);
        feed(full, leave_frame(bssid, false), 6, 6000);
    }
    bssid[5] = 200;
    feed(full, leave_frame(bssid, true), 6, 7000);
    full.fill(out);
    CHECK(full.overflow() == 1 && full.networks() == 64 && out.notable_count == net::Listening::kNotable &&
          out.deauth == 2 && out.disassoc == 63);
    full.reset();
    full.fill(out);
    CHECK(out.frames == 0 && out.networks == 0 && out.notable_count == 0 && full.overflow() == 0 && out.rate[1] == 0);

    // More networks than the table holds, heard again and again: each counts
    // once, however often the table lets go of it.
    bssid[4] = 2;
    for (int round = 0; round < 5; ++round) {
        for (int i = 0; i < 100; ++i) {
            bssid[5] = static_cast<uint8_t>(i);
            feed(full, beacon_frame(bssid, "m" + std::to_string(i), 1), 1, 10000 + round * 1000 + i);
        }
        CHECK(full.networks() == 100);
    }
    // Past what it remembers the count stops, rather than growing without end.
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < 250; ++i) {
            bssid[5] = static_cast<uint8_t>(i);
            feed(full, beacon_frame(bssid, "m" + std::to_string(i), 1), 1, 20000 + round * 1000 + i);
        }
    }
    CHECK(full.networks() >= 128 && full.networks() <= 192);
    full.reset();
    CHECK(full.networks() == 0);
}

uint32_t read_u32le(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

// The Stage 1 "Pip meets Pip" BLE payload: the 15-byte profile, and the
// advertisement (service data, no company ID) a scanner parses back.
void test_stage1_payload()
{
    namespace soc = pip::social;

    soc::Profile p;
    p.version = soc::kStage1Version;
    p.pip_id = 0x0123456789ABCDEFull;
    p.appearance_seed = 0xBEEF;
    p.mood = 2;
    p.flags = soc::kFlagDiscoverable;

    uint8_t profile[soc::kProfileBytes];
    CHECK(soc::build_profile(p, profile) == soc::kProfileBytes);
    CHECK(profile[0] == 'P' && profile[1] == 'i');
    CHECK(profile[2] == soc::kStage1Version);
    // id is little-endian: low byte first.
    CHECK(profile[3] == 0xEF && profile[10] == 0x01);
    CHECK(profile[11] == 0xEF && profile[12] == 0xBE);  // seed LE
    CHECK(profile[13] == 2 && profile[14] == soc::kFlagDiscoverable);

    soc::Profile back;
    CHECK(soc::parse_profile(profile, sizeof(profile), back));
    CHECK(back.pip_id == p.pip_id && back.appearance_seed == p.appearance_seed);
    CHECK(back.mood == p.mood && back.flags == p.flags && back.version == p.version);

    // A profile that doesn't carry the magic is rejected.
    uint8_t bad[soc::kProfileBytes];
    std::memcpy(bad, profile, sizeof(bad));
    bad[0] = 'X';
    CHECK(!soc::parse_profile(bad, sizeof(bad), back));
    CHECK(!soc::parse_profile(profile, 4, back));  // too short

    // The advertisement (the release layout, 2026-12-15): Flags, then service
    // data under Pip's own 128-bit UUID. No company ID, and exactly 31 bytes.
    uint8_t adv[31];
    const size_t adv_len = soc::build_adv_data(p, adv);
    CHECK(adv_len == 31);
    CHECK(adv[0] == 0x02 && adv[1] == 0x01 && adv[2] == 0x06);  // Flags
    CHECK(adv[3] == 27 && adv[4] == 0x21);                      // service data, 128-bit UUID
    CHECK(std::memcmp(adv + 5, soc::kServiceUuid, 16) == 0);
    CHECK(adv[21] == soc::kStage1Version && adv[22] == 0xEF && adv[29] == 0x01);  // version, id LE
    CHECK(adv[30] == soc::kFlagDiscoverable);
    for (size_t i = 0; i + 1 < adv_len;) {  // no manufacturer data at all
        CHECK(adv[i + 1] != 0xFF);
        i += 1 + adv[i];
    }
    soc::Profile fromAdv;
    CHECK(soc::parse_advert(adv, adv_len, fromAdv));
    CHECK(fromAdv.pip_id == p.pip_id && fromAdv.flags == p.flags && fromAdv.version == soc::kStage1Version);
    CHECK(fromAdv.mood == 0 && fromAdv.appearance_seed == 0);  // not on air any more
    // Someone else's service data is not a Pip; nor is a short or version 1 payload.
    uint8_t other[31];
    std::memcpy(other, adv, sizeof(other));
    other[5] ^= 0x01;
    CHECK(!soc::parse_advert(other, sizeof(other), fromAdv));
    std::memcpy(other, adv, sizeof(other));
    other[21] = 1;
    CHECK(!soc::parse_advert(other, sizeof(other), fromAdv));
    CHECK(!soc::parse_advert(adv, 30, fromAdv));  // truncated: the AD runs off the end
    uint8_t payload[soc::kAdvertPayloadBytes];
    CHECK(soc::build_service_data(p, payload) == soc::kAdvertPayloadBytes);
    CHECK(!soc::parse_service_data(payload, soc::kAdvertPayloadBytes - 1, fromAdv));
    // A later version may add bytes after these.
    uint8_t longer[soc::kAdvertPayloadBytes + 2] = {};
    std::memcpy(longer, payload, sizeof(payload));
    longer[0] = 3;
    CHECK(soc::parse_service_data(longer, sizeof(longer), fromAdv) && fromAdv.pip_id == p.pip_id);

    // A scan response carries the name and a 128-bit service UUID, and the name
    // reads back from it.
    uint8_t rsp[31];
    const size_t rsp_len = soc::build_scan_response("Blip", rsp);
    CHECK(rsp_len <= 31);
    CHECK(rsp[6] == 0x11 && rsp[7] == 0x07 && std::memcmp(rsp + 8, soc::kServiceUuid, 16) == 0);  // after "Blip"
    char name[24];
    CHECK(soc::advert_name(rsp, rsp_len, name, sizeof(name)) == 4);
    CHECK(std::strcmp(name, "Blip") == 0);
    // An advertisement with no name reports none.
    CHECK(soc::advert_name(adv, adv_len, name, sizeof(name)) == 0 && name[0] == '\0');

    char label[16];
    soc::short_label(p.pip_id, label, sizeof(label));
    CHECK(std::strcmp(label, "Blip-0123") == 0);  // top 16 bits of the id
}

// The encounter journal: merging repeat sightings, "new friend" detection,
// best-rssi, mutual tracking, the cap, and a JSON round trip.
void test_encounters()
{
    namespace soc = pip::social;
    soc::Encounters journal;

    CHECK(journal.empty());
    CHECK(journal.note(soc::PeerKind::Pip, 0xAAAA, "", -60, 1000));   // new
    CHECK(!journal.note(soc::PeerKind::Pip, 0xAAAA, "", -50, 1010));  // repeat
    CHECK(journal.size() == 1);
    const soc::Encounter *a = journal.find(soc::PeerKind::Pip, 0xAAAA);
    CHECK(a != nullptr);
    CHECK(a->count == 2);
    CHECK(a->best_rssi == -50);          // strongest kept
    CHECK(a->first_seen == 1000 && a->last_seen == 1010);
    CHECK(a->mutual == soc::Mutual::Unknown);

    // A second, newer peer sorts to the front; a name is stored.
    CHECK(journal.note(soc::PeerKind::Pip, 0xBBBB, "Nimbus", -70, 2000));
    CHECK(journal.size() == 2);
    CHECK(journal.at(0).peer_id == 0xBBBB);
    CHECK(journal.at(0).name == "Nimbus");
    CHECK(journal.at(1).peer_id == 0xAAAA);

    // Same id, different kind is a different peer.
    CHECK(journal.note(soc::PeerKind::Pwnagotchi, 0xAAAA, "", -80, 2100));
    CHECK(journal.size() == 3);

    journal.set_mutual(soc::PeerKind::Pip, 0xBBBB, soc::Mutual::Yes);
    CHECK(journal.find(soc::PeerKind::Pip, 0xBBBB)->mutual == soc::Mutual::Yes);
    CHECK(journal.mutual_count() == 1);

    // JSON round trip preserves everything.
    const std::string json = journal.to_json();
    soc::Encounters loaded;
    CHECK(loaded.from_json(json.c_str()));
    CHECK(loaded.size() == 3);
    const soc::Encounter *b = loaded.find(soc::PeerKind::Pip, 0xBBBB);
    CHECK(b != nullptr && b->name == "Nimbus" && b->mutual == soc::Mutual::Yes);
    CHECK(b->best_rssi == -70 && b->count == 1);
    const soc::Encounter *pw = loaded.find(soc::PeerKind::Pwnagotchi, 0xAAAA);
    CHECK(pw != nullptr);

    // The cap holds, and a genuinely new, newer peer evicts the oldest.
    soc::Encounters big;
    for (int i = 0; i < static_cast<int>(soc::Encounters::kMax); ++i) {
        big.note(soc::PeerKind::Pip, 0x100000 + i, "", -60, 3000 + i);
    }
    CHECK(big.size() == soc::Encounters::kMax);
    CHECK(big.find(soc::PeerKind::Pip, 0x100000) != nullptr);  // the oldest, still in
    big.note(soc::PeerKind::Pip, 0x999999, "", -60, 9000);     // newer than all
    CHECK(big.size() == soc::Encounters::kMax);
    CHECK(big.find(soc::PeerKind::Pip, 0x999999) != nullptr);  // the newcomer is in
    CHECK(big.find(soc::PeerKind::Pip, 0x100000) == nullptr);  // the oldest was evicted

    // Without a clock (now = 0) a full journal of dated Pips has no room: the
    // newcomer isn't stored, and isn't "met" again at each sighting.
    CHECK(!big.note(soc::PeerKind::Pip, 0x777777, "", -60, 0));
    CHECK(!big.note(soc::PeerKind::Pip, 0x777777, "", -60, 0));
    CHECK(big.size() == soc::Encounters::kMax && big.find(soc::PeerKind::Pip, 0x777777) == nullptr);

    // Unusable input leaves a well-defined (empty) result.
    soc::Encounters junk;
    CHECK(!junk.from_json("not json"));

    // Six new Pips an hour may say hello; the seventh waits for the first's hour.
    soc::HelloLimit limit;
    for (int i = 0; i < soc::HelloLimit::kPerHour; ++i) {
        CHECK(limit.allow(5 + 10 * i));  // Pip has only just started
    }
    CHECK(!limit.allow(56) && !limit.allow(3604));
    CHECK(limit.allow(3605) && !limit.allow(3606));
    CHECK(limit.allow(3615));
    int let_in = 0;
    for (int64_t now = 100000; now < 100000 + 24 * 3600; now += 5) {
        let_in += limit.allow(now) ? 1 : 0;
    }
    CHECK(let_in == 24 * soc::HelloLimit::kPerHour);  // a day of someone trying
}

// The Nearby tool: opening it, the discoverability toggle, a look-around
// request, the reset-identity question, and that its targets fit upright and
// sideways.
// Listening feeds "networks met" like the survey: shell.networks_met() grows
// the pet counter (on_networks_met) and queues a NetworksMet Journal event.
void test_shell_networks_met()
{
    namespace ui = pip::ui;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(5000, true);

    std::vector<pip::state::Event> events;
    CHECK(!shell.take_events(events));       // nothing queued yet
    shell.networks_met(0, 5000, 100);        // zero is a no-op
    CHECK(!shell.take_events(events));

    const uint32_t before = pet.networks_met;
    shell.networks_met(3, 5000, 100);
    CHECK(pet.networks_met == before + 3);   // the shared counter grew
    CHECK(shell.take_events(events));
    CHECK(events.size() == 1);
    CHECK(events[0].kind == pip::state::EventKind::NetworksMet && events[0].value == 3 && events[0].at == 5000);

    // Listening: networks turn up one by one as the channels hop. They're
    // added up, and the session counts once, with one event, when it ends.
    for (int i = 0; i < 17; ++i) {
        shell.networks_heard(1);
    }
    shell.networks_heard(0);   // nothing new on this look
    shell.networks_heard(-2);  // never takes any away
    CHECK(!shell.take_events(events));  // nothing counted mid-session
    CHECK(pet.networks_met == before + 3);
    CHECK(shell.listen_finished(6000, 200) == 17);
    CHECK(pet.networks_met == before + 3 + 17);
    CHECK(shell.take_events(events));
    CHECK(events.size() == 1);
    CHECK(events[0].kind == pip::state::EventKind::NetworksMet && events[0].value == 17 && events[0].at == 6000);
    // A session that met nothing new makes no event, and the next starts at zero.
    CHECK(shell.listen_finished(7000, 300) == 0);
    CHECK(!shell.take_events(events));
    shell.networks_heard(2);
    CHECK(shell.listen_finished(8000, 400) == 2);
    CHECK(shell.take_events(events) && events.size() == 1 && events[0].value == 2);
}

void test_hop_order()
{
    using pip::net::kHopFirst;
    using pip::net::kHopLast;
    using pip::net::next_hop_channel;
    constexpr int kChannels = kHopLast - kHopFirst + 1;
    // 1, 6, 11, 5, 10, 4, 9, 3, 8, 2, 7, then round again.
    const int expected[] = {1, 6, 11, 5, 10, 4, 9, 3, 8, 2, 7, 1};
    int channel = kHopFirst;
    for (int i = 1; i < 12; ++i) {
        channel = next_hop_channel(channel);
        CHECK(channel == expected[i]);
    }
    // Every channel once a sweep, from wherever it starts.
    for (int start = kHopFirst; start <= kHopLast; ++start) {
        bool seen[kHopLast + 1] = {};
        int c = start;
        for (int i = 0; i < kChannels; ++i) {
            CHECK(c >= kHopFirst && c <= kHopLast && !seen[c]);
            seen[c] = true;
            c = next_hop_channel(c);
        }
        CHECK(c == start);
    }
    // Against a device sweeping in plain order, forwards or backwards, at the
    // same pace: they share a channel within one sweep, whatever the offset.
    // Plain order against plain order would stay apart for good.
    for (int direction : {1, -1}) {
        for (int offset = 0; offset < kChannels; ++offset) {
            int pip = kHopFirst;
            int met_at = -1;
            int plain_met_at = -1;
            int plain = kHopFirst;
            for (int step = 0; step < kChannels; ++step) {
                const int other = ((offset + direction * step) % kChannels + kChannels) % kChannels + kHopFirst;
                if (met_at < 0 && pip == other) {
                    met_at = step;
                }
                if (plain_met_at < 0 && plain == other) {
                    plain_met_at = step;
                }
                pip = next_hop_channel(pip);
                plain = plain % kChannels + kHopFirst;
            }
            CHECK(met_at >= 0);
            if (direction == 1 && offset != 0) {
                CHECK(plain_met_at < 0);  // why the order changed
            }
        }
    }
}

// Every touch target's ID range, by screen. The shell routes taps by ID, so
// no two screens may share one, and no screen's target may sit inside another
// screen's routed block (its ...First to ...Last). A new target goes in this
// table: the test reads the UI headers and fails on a kTarget it doesn't know.
void test_target_ids()
{
    namespace ui = pip::ui;
    struct Range {
        const char *name;
        const char *owner;
        int first;
        int last;
    };
    const auto one = [](const char *name, const char *owner, int id) { return Range{name, owner, id, id}; };
    const auto span = [](const char *name, const char *owner, int first, int count) {
        return Range{name, owner, first, first + count - 1};
    };
    const Range ranges[] = {
        // chrome and home
        one("kTargetPip", "home", ui::kTargetPip),
        one("kTargetPrimary", "home", ui::kTargetPrimary),
        one("kTargetSecondary", "home", ui::kTargetSecondary),
        one("kTargetContinue", "home", ui::kTargetContinue),
        one("kTargetBack", "chrome", ui::kTargetBack),
        one("kTargetStatusPill", "chrome", ui::kTargetStatusPill),
        span("kTargetTabBase", "chrome", ui::kTargetTabBase, ui::kTabCount),
        span("kTargetToolBase", "tools", ui::kTargetToolBase, ui::kToolCount),
        // Focus
        one("kTargetFocusLess", "focus", ui::kTargetFocusLess),
        one("kTargetFocusMore", "focus", ui::kTargetFocusMore),
        one("kTargetFocusStart", "focus", ui::kTargetFocusStart),
        one("kTargetFocusPause", "focus", ui::kTargetFocusPause),
        one("kTargetFocusResume", "focus", ui::kTargetFocusResume),
        one("kTargetFocusStop", "focus", ui::kTargetFocusStop),
        one("kTargetFocusBreak", "focus", ui::kTargetFocusBreak),
        one("kTargetFocusFinish", "focus", ui::kTargetFocusFinish),
        // Settings
        one("kTargetWifiSetup", "settings", ui::kTargetWifiSetup),
        one("kTargetClockSync", "settings", ui::kTargetClockSync),
        one("kTargetWifiForget", "settings", ui::kTargetWifiForget),
        one("kTargetForgetConfirm", "settings", ui::kTargetForgetConfirm),
        one("kTargetForgetCancel", "settings", ui::kTargetForgetCancel),
        one("kTargetSetupCancel", "settings", ui::kTargetSetupCancel),
        one("kTargetZoneChange", "settings", ui::kTargetZoneChange),
        one("kTargetPhoneStop", "settings", ui::kTargetPhoneStop),
        one("kTargetNetworks", "settings", ui::kTargetNetworks),
        one("kTargetNetworksBack", "settings", ui::kTargetNetworksBack),
        span("kTargetNetworkForget", "settings", ui::kTargetNetworkForget, pip::net::kMaxNetworks),
        one("kTargetScreen", "settings", ui::kTargetScreen),
        one("kTargetScreenPortrait", "settings", ui::kTargetScreenPortrait),
        one("kTargetScreenLandscape", "settings", ui::kTargetScreenLandscape),
        one("kTargetScreenTurn", "settings", ui::kTargetScreenTurn),
        one("kTargetScreenBack", "settings", ui::kTargetScreenBack),
        one("kTargetVoicePage", "settings", ui::kTargetVoicePage),
        one("kTargetKeepAlways", "settings", ui::kTargetKeepAlways),
        one("kTargetKeep30", "settings", ui::kTargetKeep30),
        one("kTargetKeep7", "settings", ui::kTargetKeep7),
        one("kTargetVoicePageBack", "settings", ui::kTargetVoicePageBack),
        one("kTargetScreenOutfits", "settings", ui::kTargetScreenOutfits),
        one("kTargetClockPage", "settings", ui::kTargetClockPage),
        one("kTargetClockBack", "settings", ui::kTargetClockBack),
        one("kTargetPhonePage", "settings", ui::kTargetPhonePage),
        one("kTargetPhoneOpen", "settings", ui::kTargetPhoneOpen),
        one("kTargetPhoneBack", "settings", ui::kTargetPhoneBack),
        one("kTargetAboutPage", "settings", ui::kTargetAboutPage),
        one("kTargetAboutBack", "settings", ui::kTargetAboutBack),
        one("kTargetSoundPage", "settings", ui::kTargetSoundPage),
        one("kTargetSound", "settings", ui::kTargetSound),
        span("kTargetSleepAfter", "settings", ui::kTargetSleepAfter,
             static_cast<int>(std::size(pip::state::kSleepMinutes))),
        one("kTargetSoundBack", "settings", ui::kTargetSoundBack),
        one("kTargetWelcomeAgain", "settings", ui::kTargetWelcomeAgain),
        // Notes: rows of a list or a note's lines, at most 14 on 800 px; 500-519 reserved
        span("kTargetNotesRowBase", "notes", ui::kTargetNotesRowBase, 20),
        one("kTargetNotesUp", "notes", ui::kTargetNotesUp),
        one("kTargetNotesDown", "notes", ui::kTargetNotesDown),
        one("kTargetNotesPhone", "notes", ui::kTargetNotesPhone),
        one("kTargetNotesPhoneStop", "notes", ui::kTargetNotesPhoneStop),
        one("kTargetNotesClear", "notes", ui::kTargetNotesClear),
        one("kTargetNotesClearYes", "notes", ui::kTargetNotesClearYes),
        one("kTargetNotesClearNo", "notes", ui::kTargetNotesClearNo),
        one("kTargetNotesVoice", "notes", ui::kTargetNotesVoice),
        one("kTargetNotesPin", "notes", ui::kTargetNotesPin),
        // Environment
        one("kTargetEnvRefresh", "environment", ui::kTargetEnvRefresh),
        one("kTargetEnvPlace", "environment", ui::kTargetEnvPlace),
        one("kTargetEnvPhoneStop", "environment", ui::kTargetEnvPhoneStop),
        one("kTargetEnvHistory", "environment", ui::kTargetEnvHistory),
        // Sudoku: 81 cells, digits 1-9 after kTargetSudokuDigit, three levels
        span("kTargetSudokuCell", "sudoku", ui::kTargetSudokuCell, 81),
        span("kTargetSudokuDigit", "sudoku", ui::kTargetSudokuDigit, 10),
        one("kTargetSudokuPencil", "sudoku", ui::kTargetSudokuPencil),
        one("kTargetSudokuErase", "sudoku", ui::kTargetSudokuErase),
        one("kTargetSudokuUndo", "sudoku", ui::kTargetSudokuUndo),
        one("kTargetSudokuNew", "sudoku", ui::kTargetSudokuNew),
        one("kTargetSudokuLeave", "sudoku", ui::kTargetSudokuLeave),
        span("kTargetSudokuLevel", "sudoku", ui::kTargetSudokuLevel, 3),
        one("kTargetSudokuContinue", "sudoku", ui::kTargetSudokuContinue),
        one("kTargetSudokuNewYes", "sudoku", ui::kTargetSudokuNewYes),
        one("kTargetSudokuNewNo", "sudoku", ui::kTargetSudokuNewNo),
        // Wi-Fi: channels 1-11 after kTargetWifiChannel, the notable rows
        one("kTargetWifiNearby", "wifi", ui::kTargetWifiNearby),
        one("kTargetWifiConnection", "wifi", ui::kTargetWifiConnection),
        one("kTargetWifiScan", "wifi", ui::kTargetWifiScan),
        one("kTargetWifiCheck", "wifi", ui::kTargetWifiCheck),
        one("kTargetWifiUp", "wifi", ui::kTargetWifiUp),
        one("kTargetWifiDown", "wifi", ui::kTargetWifiDown),
        one("kTargetWifiListen", "wifi", ui::kTargetWifiListen),
        one("kTargetWifiListenStart", "wifi", ui::kTargetWifiListenStart),
        one("kTargetWifiListenStop", "wifi", ui::kTargetWifiListenStop),
        one("kTargetWifiAllChannels", "wifi", ui::kTargetWifiAllChannels),
        span("kTargetWifiChannel", "wifi", ui::kTargetWifiChannel, pip::net::kHopLast + 1),
        one("kTargetWifiCapture", "wifi", ui::kTargetWifiCapture),
        one("kTargetWifiCaptureFilter", "wifi", ui::kTargetWifiCaptureFilter),
        span("kTargetWifiCaptureNet", "wifi", ui::kTargetWifiCaptureNet, pip::net::Listening::kNotable),
        // Voice notes
        span("kTargetVoiceOpen", "voice", ui::kTargetVoiceOpen, ui::kVoiceMaxRows),
        one("kTargetVoiceSaveNote", "voice", ui::kTargetVoiceSaveNote),
        one("kTargetVoiceSend", "voice", ui::kTargetVoiceSend),
        one("kTargetVoiceDeleteOpen", "voice", ui::kTargetVoiceDeleteOpen),
        one("kTargetVoiceAddItems", "voice", ui::kTargetVoiceAddItems),
        one("kTargetVoiceUndo", "voice", ui::kTargetVoiceUndo),
        one("kTargetVoiceList", "voice", ui::kTargetVoiceList),
        span("kTargetVoiceItem", "voice", ui::kTargetVoiceItem, ui::kVoiceChips),
        span("kTargetVoiceDelete", "voice", ui::kTargetVoiceDelete, ui::kVoiceMaxRows),
        one("kTargetVoiceUp", "voice", ui::kTargetVoiceUp),
        one("kTargetVoiceDown", "voice", ui::kTargetVoiceDown),
        one("kTargetVoiceYes", "voice", ui::kTargetVoiceYes),
        one("kTargetVoiceNo", "voice", ui::kTargetVoiceNo),
        // Journal
        one("kTargetJournalUp", "journal", ui::kTargetJournalUp),
        one("kTargetJournalDown", "journal", ui::kTargetJournalDown),
        // Life counter: four players, three player counts, three starting totals
        span("kTargetLifeMinus", "life", ui::kTargetLifeMinus, 4),
        span("kTargetLifePlus", "life", ui::kTargetLifePlus, 4),
        one("kTargetLifeMenu", "life", ui::kTargetLifeMenu),
        span("kTargetLifePlayers", "life", ui::kTargetLifePlayers, 3),
        span("kTargetLifeStart", "life", ui::kTargetLifeStart, 3),
        one("kTargetLifeBegin", "life", ui::kTargetLifeBegin),
        one("kTargetLifeBack", "life", ui::kTargetLifeBack),
        one("kTargetLifeReset", "life", ui::kTargetLifeReset),
        one("kTargetLifeNew", "life", ui::kTargetLifeNew),
        one("kTargetLifeLeave", "life", ui::kTargetLifeLeave),
        // Reader: the library, a book's menu, chapters and bookmarks
        span("kTargetLibraryRow", "reader", ui::kTargetLibraryRow, ui::ReaderScreen::kMaxLibraryRows),
        one("kTargetLibraryUp", "reader", ui::kTargetLibraryUp),
        one("kTargetLibraryDown", "reader", ui::kTargetLibraryDown),
        one("kTargetLibraryLook", "reader", ui::kTargetLibraryLook),
        one("kTargetLibraryPhone", "reader", ui::kTargetLibraryPhone),
        one("kTargetReaderMenu", "reader", ui::kTargetReaderMenu),
        one("kTargetReaderPrevious", "reader", ui::kTargetReaderPrevious),
        one("kTargetReaderNext", "reader", ui::kTargetReaderNext),
        one("kTargetReaderResume", "reader", ui::kTargetReaderResume),
        one("kTargetReaderChapters", "reader", ui::kTargetReaderChapters),
        one("kTargetReaderSmaller", "reader", ui::kTargetReaderSmaller),
        one("kTargetReaderLarger", "reader", ui::kTargetReaderLarger),
        one("kTargetReaderTurn", "reader", ui::kTargetReaderTurn),
        one("kTargetReaderLibrary", "reader", ui::kTargetReaderLibrary),
        one("kTargetReaderSleepCover", "reader", ui::kTargetReaderSleepCover),
        one("kTargetReaderMark", "reader", ui::kTargetReaderMark),
        one("kTargetReaderMarks", "reader", ui::kTargetReaderMarks),
        span("kTargetChapterRow", "reader", ui::kTargetChapterRow, ui::ReaderScreen::kChapterRows),
        one("kTargetChapterUp", "reader", ui::kTargetChapterUp),
        one("kTargetChapterDown", "reader", ui::kTargetChapterDown),
        one("kTargetChapterBack", "reader", ui::kTargetChapterBack),
        span("kTargetMarkRow", "reader", ui::kTargetMarkRow, ui::ReaderScreen::kChapterRows),
        one("kTargetMarkUp", "reader", ui::kTargetMarkUp),
        one("kTargetMarkDown", "reader", ui::kTargetMarkDown),
        one("kTargetMarkBack", "reader", ui::kTargetMarkBack),
        // Images
        span("kTargetImagesRow", "images", ui::kTargetImagesRow, ui::kImagesMaxRows),
        one("kTargetImagesUp", "images", ui::kTargetImagesUp),
        one("kTargetImagesDown", "images", ui::kTargetImagesDown),
        one("kTargetImagesPhone", "images", ui::kTargetImagesPhone),
        one("kTargetImagesPhoneStop", "images", ui::kTargetImagesPhoneStop),
        one("kTargetImagesSleepPip", "images", ui::kTargetImagesSleepPip),
        one("kTargetImagesSleepPicture", "images", ui::kTargetImagesSleepPicture),
        one("kTargetImagesSleepBoth", "images", ui::kTargetImagesSleepBoth),
        one("kTargetImagesSleepBook", "images", ui::kTargetImagesSleepBook),
        one("kTargetImagesChange", "images", ui::kTargetImagesChange),
        one("kTargetImagesPicture", "images", ui::kTargetImagesPicture),
        one("kTargetImagesBack", "images", ui::kTargetImagesBack),
        one("kTargetImagesPrevious", "images", ui::kTargetImagesPrevious),
        one("kTargetImagesNext", "images", ui::kTargetImagesNext),
        one("kTargetImagesSleepThis", "images", ui::kTargetImagesSleepThis),
        // Nearby
        one("kTargetNearbyDiscoverable", "nearby", ui::kTargetNearbyDiscoverable),
        one("kTargetNearbyLook", "nearby", ui::kTargetNearbyLook),
        one("kTargetNearbyReset", "nearby", ui::kTargetNearbyReset),
        one("kTargetNearbyResetYes", "nearby", ui::kTargetNearbyResetYes),
        one("kTargetNearbyResetNo", "nearby", ui::kTargetNearbyResetNo),
        // The welcome
        one("kTargetWelcomeNext", "welcome", ui::kTargetWelcomeNext),
        one("kTargetWelcomeSkip", "welcome", ui::kTargetWelcomeSkip),
        one("kTargetWelcomeUpright", "welcome", ui::kTargetWelcomeUpright),
        one("kTargetWelcomeSideways", "welcome", ui::kTargetWelcomeSideways),
        one("kTargetWelcomeTurn", "welcome", ui::kTargetWelcomeTurn),
        one("kTargetWelcomeWifi", "welcome", ui::kTargetWelcomeWifi),
        span("kTargetWelcomeName", "welcome", ui::kTargetWelcomeName, ui::kWelcomeNameCount),
    };
    // The blocks the shell hands to a screen whole.
    const Range blocks[] = {
        {"life", "life", ui::kTargetLifeFirst, ui::kTargetLifeLast},
        {"reader", "reader", ui::kTargetReaderFirst, ui::kTargetReaderLast},
        {"images", "images", ui::kTargetImagesFirst, ui::kTargetImagesLast},
    };
    const char *const aliases[] = {"kTargetLifeFirst",   "kTargetLifeLast",   "kTargetReaderFirst",
                                   "kTargetReaderLast",  "kTargetImagesFirst", "kTargetImagesLast"};

    int problems = 0;
    for (const Range &r : ranges) {
        problems += r.first > 0 && r.first <= r.last ? 0 : 1;
    }
    for (size_t i = 0; i < std::size(ranges); ++i) {
        for (size_t j = i + 1; j < std::size(ranges); ++j) {
            const bool overlap = ranges[i].first <= ranges[j].last && ranges[j].first <= ranges[i].last;
            if (overlap) {
                ++problems;
                std::printf("  target ids overlap: %s %d-%d and %s %d-%d\n", ranges[i].name, ranges[i].first,
                            ranges[i].last, ranges[j].name, ranges[j].first, ranges[j].last);
            }
        }
    }
    for (const Range &block : blocks) {
        for (const Range &r : ranges) {
            const bool inside = r.first <= block.last && block.first <= r.last;
            if (std::strcmp(r.owner, block.owner) == 0) {
                if (r.first < block.first || r.last > block.last) {  // a screen's targets stay in its block
                    ++problems;
                    std::printf("  %s is outside its own %s block\n", r.name, block.name);
                }
            } else if (inside) {
                ++problems;
                std::printf("  %s (%s) sits in the %s block\n", r.name, r.owner, block.name);
            }
        }
    }

    // Every kTarget constant in the UI headers is in the table above.
    std::vector<std::string> known;
    for (const Range &r : ranges) {
        known.push_back(r.name);
    }
    for (const char *alias : aliases) {
        known.push_back(alias);
    }
    const std::regex declared(R"(inline constexpr int (kTarget\w+)\s*=)");
    int found = 0;
    for (const auto &entry : std::filesystem::directory_iterator(PIP_UI_HEADERS)) {
        if (entry.path().extension() != ".h") {
            continue;
        }
        std::ifstream in(entry.path());
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (std::sregex_iterator it(text.begin(), text.end(), declared), end; it != end; ++it) {
            ++found;
            const std::string name = (*it)[1];
            const bool listed = std::find(known.begin(), known.end(), name) != known.end();
            if (!listed) {
                ++problems;
                std::printf("  %s (%s) isn't in test_target_ids' table\n", name.c_str(),
                            entry.path().filename().c_str());
            }
        }
    }
    CHECK(problems == 0);
    CHECK(found == static_cast<int>(std::size(ranges) + std::size(aliases)));  // the table names only real ones
}

// More pizazz (2026-11-20): headlines fit, every occasion has its words and a
// short tune within the piezo's range.
void test_occasion_extras()
{
    namespace pet = pip::pet;
    using O = pet::Occasion;
    const int landscape_w = 800 - 404 - 28;
    const int portrait_w = 480 - 2 * 32;
    char line[64];
    for (int o = 1; o <= static_cast<int>(O::Birthday); ++o) {
        const O occasion = static_cast<O>(o);
        for (int days : {-3, -1, 0}) {
            if (days == -3 && (occasion == O::Birthday || occasion == O::HatchDay)) {
                continue;  // their windows are a day either side
            }
            const char *headline = pet::occasion_headline(occasion, days);
            CHECK(headline != nullptr);
            if (headline != nullptr) {
                const int width = pip::gfx::text_width(pip::gfx::fonts::ui_sans_bold_40, headline);
                CHECK(width <= landscape_w && width <= portrait_w);
                if (width > landscape_w || width > portrait_w) {
                    std::printf("  headline too wide: %s (%d px)\n", headline, width);
                }
            }
            pet::occasion_chatter(occasion, days, line, sizeof(line));
            CHECK((days == 0) == (line[0] == '\0'));
        }
        pet::occasion_chatter(occasion, 1, line, sizeof(line));
        CHECK(line[0] != '\0');
        CHECK(pet::occasion_tickle_line(occasion, 1)[0] != '\0' && pet::occasion_tickle_line(occasion, 2)[0] != '\0');
        CHECK(std::strcmp(pet::occasion_tickle_line(occasion, 1), pet::occasion_tickle_line(occasion, 2)) != 0);
        const pet::Note *notes = nullptr;
        const size_t count = pet::occasion_tune(occasion, &notes);
        CHECK(count > 0 && count <= pet::kMaxTuneNotes && notes != nullptr);
        int total = 0;
        for (size_t i = 0; i < count; ++i) {
            CHECK(notes[i].hz == 0 || (notes[i].hz >= 1000 && notes[i].hz <= 3500));
            total += notes[i].ms;
        }
        CHECK(total > 500 && total <= 3000);
    }
    pet::occasion_chatter(O::Halloween, -4, line, sizeof(line));
    CHECK(std::strcmp(line, "4 more sleeps until Halloween. Boo!") == 0);
    CHECK(pet::occasion_headline(O::Halloween, 1) == nullptr);  // the day after: Pip's own
    CHECK(pet::occasion_headline(O::WinterHolidays, 2) != nullptr);  // still the holidays
    const pet::Note *notes = nullptr;
    CHECK(pet::occasion_tune(O::None, &notes) == 0 && notes == nullptr);
    CHECK(pet::days_from(O::Halloween, 2026, 10, 27, {}, {}) == -4 && pet::days_from(O::Halloween, 2026, 11, 1, {}, {}) == 1);
    CHECK(pet::days_from(O::NewYear, 2026, 12, 30, {}, {}) == -2 && pet::days_from(O::NewYear, 2027, 1, 2, {}, {}) == 1);
}

void test_outfit_dates()
{
    namespace pet = pip::pet;
    using O = pet::Occasion;
    // Easter and Thanksgiving move; checked against published dates.
    const auto same = [](pet::MonthDay a, int month, int day) { return a.month == month && a.day == day; };
    CHECK(same(pet::easter(2024), 3, 31) && same(pet::easter(2025), 4, 20) && same(pet::easter(2026), 4, 5));
    CHECK(same(pet::easter(2027), 3, 28) && same(pet::easter(2038), 4, 25) && same(pet::easter(2285), 3, 22));
    CHECK(pet::thanksgiving_day(2024) == 28 && pet::thanksgiving_day(2025) == 27);
    CHECK(pet::thanksgiving_day(2026) == 26 && pet::thanksgiving_day(2027) == 25);

    const pet::MonthDay none;
    const auto on = [&](int y, int m, int d) { return pet::occasion_on(y, m, d, none, none); };
    CHECK(on(2026, 11, 19) == O::None);  // the week before Thanksgiving
    CHECK(on(2026, 11, 22) == O::None && on(2026, 11, 23) == O::Thanksgiving && on(2026, 11, 27) == O::Thanksgiving);
    CHECK(on(2026, 11, 28) == O::None);
    CHECK(on(2026, 12, 17) == O::None && on(2026, 12, 18) == O::WinterHolidays && on(2026, 12, 28) == O::WinterHolidays);
    CHECK(on(2026, 12, 29) == O::NewYear && on(2026, 12, 31) == O::NewYear && on(2027, 1, 2) == O::NewYear);
    CHECK(on(2027, 1, 3) == O::None);
    CHECK(on(2027, 2, 10) == O::None && on(2027, 2, 11) == O::Valentines && on(2027, 2, 15) == O::Valentines);
    CHECK(on(2027, 3, 14) == O::StPatricks && on(2027, 3, 19) == O::None);
    CHECK(on(2026, 4, 1) == O::None && on(2026, 4, 2) == O::Easter && on(2026, 4, 6) == O::Easter);
    CHECK(on(2026, 4, 7) == O::None);
    CHECK(on(2027, 7, 1) == O::IndependenceDay && on(2027, 7, 5) == O::IndependenceDay && on(2027, 7, 6) == O::None);
    CHECK(on(2026, 10, 23) == O::None && on(2026, 10, 24) == O::Halloween && on(2026, 11, 1) == O::Halloween);
    CHECK(on(2026, 11, 2) == O::None);
    CHECK(on(2026, 13, 1) == O::None && on(2026, 0, 1) == O::None);  // not a date

    // Personal days: the day itself wins; a holiday beats the days either side.
    const pet::MonthDay june{6, 15};
    CHECK(pet::occasion_on(2027, 6, 15, none, june) == O::Birthday);
    CHECK(pet::occasion_on(2027, 6, 14, none, june) == O::Birthday && pet::occasion_on(2027, 6, 16, none, june) == O::Birthday);
    CHECK(pet::occasion_on(2027, 6, 17, none, june) == O::None);
    const pet::MonthDay halloween{10, 31};
    CHECK(pet::occasion_on(2026, 10, 31, none, halloween) == O::Birthday);
    CHECK(pet::occasion_on(2026, 10, 30, none, halloween) == O::Halloween);
    CHECK(pet::occasion_on(2026, 12, 25, {12, 25}, none) == O::HatchDay);
    CHECK(pet::occasion_on(2026, 12, 24, {12, 25}, none) == O::WinterHolidays);
    CHECK(pet::occasion_on(2027, 5, 1, {5, 1}, {5, 1}) == O::Birthday);  // both: the user's birthday
    CHECK(pet::occasion_on(2027, 2, 28, none, {2, 29}) == O::Birthday);  // a leap-day birthday in other years
    CHECK(pet::occasion_on(2028, 2, 29, none, {2, 29}) == O::Birthday);
    CHECK(pet::occasion_on(2028, 2, 28, none, {2, 29}) == O::Birthday);  // the day before
    CHECK(pet::occasion_on(2026, 12, 31, none, {1, 1}) == O::NewYear);   // across the year, a holiday wins
    CHECK(pet::occasion_on(2027, 1, 1, none, {1, 1}) == O::Birthday);
    CHECK(pet::occasion_on(2027, 4, 9, {13, 40}, none) == O::None);     // not a day: ignored

    // The day itself, for Pip's line.
    CHECK(pet::is_the_day(O::Thanksgiving, 2026, 11, 26, none, none));
    CHECK(!pet::is_the_day(O::Thanksgiving, 2026, 11, 25, none, none));
    CHECK(pet::is_the_day(O::Birthday, 2027, 6, 15, none, june) && !pet::is_the_day(O::Birthday, 2027, 6, 16, none, june));
    CHECK(pet::is_the_day(O::NewYear, 2027, 1, 1, none, none) && !pet::is_the_day(O::None, 2027, 1, 1, none, none));

    // Every occasion has an outfit, a name and a line; None has neither.
    for (O o : {O::NewYear, O::Valentines, O::StPatricks, O::Easter, O::IndependenceDay, O::Halloween,
                O::Thanksgiving, O::WinterHolidays, O::HatchDay, O::Birthday}) {
        CHECK(pet::outfit_for(o) != pet::Outfit::None && pet::occasion_line(o)[0] != '\0');
    }
    CHECK(pet::outfit_for(O::None) == pet::Outfit::None && pet::occasion_line(O::None)[0] == '\0');
    CHECK(pet::outfit_for(O::Birthday) == pet::Outfit::PartyHat && pet::outfit_for(O::Halloween) == pet::Outfit::WitchHat);
    CHECK(pet::days_in_month(2) == 29 && pet::days_in_month(4) == 30 && pet::days_in_month(13) == 0);
}

// Holiday outfits in the shell (plan §3.11): Pip dresses for the local date
// on the Companion page (still black and white, the touches inside Pip's
// stage) and the sleep screen, says the day's line once any welcome has been
// said, and Settings' Screen page turns it all off.
// Seeed's layout (2026-11-20): a short OK press with nothing highlighted
// goes home; in a book it closes the menu it opened instead.
void test_shell_ok_home()
{
    namespace ui = pip::ui;
    using pip::gfx::Turn;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.attach_reader();
    ui::NetView net;
    net.revision = 1;
    net.ready = true;
    shell.set_net(net);
    shell.render(f.canvas);

    // Settings' Screen page: OK goes straight home.
    shell.handle(tap_target(shell, ui::kTargetTabBase + 2, Turn::Landscape), 100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetScreen, Turn::Landscape), 200);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetScreenPortrait) >= 0);
    shell.handle(click(Button::Ok), 300);
    CHECK(shell.tab() == ui::Tab::Companion && shell.tool() == ui::Shell::Tool::None);
    shell.render(f.canvas);
    // With something highlighted, OK presses it instead.
    shell.handle(click(Button::Down), 400);
    CHECK(shell.focused_target() == ui::kTargetPip);
    for (int i = 0; i < 4; ++i) {
        shell.handle(click(Button::Down), 500);
    }
    shell.handle(click(Button::Ok), 600);
    CHECK(shell.tab() == ui::Tab::Tools);
    shell.render(f.canvas);
    // On Companion already, OK stays there.
    shell.handle(hold(Button::Up), 700);
    CHECK(shell.tab() == ui::Tab::Companion);
    shell.handle(click(Button::Ok), 800);
    CHECK(shell.tab() == ui::Tab::Companion && shell.tool() == ui::Shell::Tool::None);
    shell.render(f.canvas);

    // In a book: OK opens the menu, OK again closes it; it never jumps home
    // with the book open. Holding OK doesn't record over a book.
    shell.handle(tap_target(shell, ui::kTargetTabBase + 1, Turn::Landscape), 900);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolReader, Turn::Landscape), 1000);
    CHECK(shell.tool() == ui::Shell::Tool::Reader);
    shell.take_reader_request();
    ui::ReaderScreen &reader = *shell.reader();
    const std::string text = std::string(1, static_cast<char>(pip::books::text::kKindBase + 7)) +
                             "A short book, enough for a page or two.\n";
    pip::books::MemorySource source(text);
    pip::books::BookMeta meta;
    meta.title = "Short";
    meta.text_size = static_cast<uint32_t>(text.size());
    pip::books::OpenBook book(source, meta, ui::reader_spec(reader.text_size()));
    book.set_pages(pip::books::paginate(book.window(), book.layout()));
    ui::LibraryEntry entry;
    entry.file = "short.txt";
    entry.title = "Short";
    reader.set_shelf(ui::ReaderScreen::Shelf::Ready, {entry});
    reader.opened(&book);
    shell.reader_updated();
    shell.render(f.canvas);
    CHECK(reader.on_page());
    shell.handle(click(Button::Ok), 1100);
    shell.render(f.canvas);
    CHECK(reader.full_screen() && !reader.on_page());  // the menu
    shell.handle(hold(Button::Ok), 1150);
    CHECK(shell.take_voice_request() == ui::Shell::VoiceRequest::None);
    shell.handle(click(Button::Ok), 1200);
    shell.render(f.canvas);
    CHECK(shell.tool() == ui::Shell::Tool::Reader && reader.on_page());
    // Up and Down held together still put Pip to sleep from a book.
    Event both;
    both.kind = Kind::ButtonsBoth;
    shell.handle(both, 1300);
    CHECK(shell.take_sleep_request() && reader.on_page());
}

// --- The useful sleep screen (plan §4.5): the pin, the date and the forecast ---------

void test_notes_pin()
{
    notes::Edit edit;
    CHECK(notes::parse_edit("{\"op\":\"pin\",\"entry\":3}", edit) && edit.op == notes::Op::Pin && edit.entry == 3);
    CHECK(notes::parse_edit("{\"op\":\"unpin\",\"entry\":3}", edit) && edit.op == notes::Op::Unpin);
    CHECK(!notes::parse_edit("{\"op\":\"pin\"}", edit));  // no entry

    notes::Book book;
    uint32_t first = 0;
    uint32_t second = 0;
    notes::apply(book, make_edit(notes::Op::AddList, 0, 0, nullptr, -1, "Shopping"), 100, &first);
    notes::apply(book, make_edit(notes::Op::AddNote, 0, 0, "Water the plants.", -1, "Home"), 100, &second);
    CHECK(book.pinned == 0 && notes::to_json(book).find("pinned") == std::string::npos);  // as before the feature

    // One at a time; the entry itself isn't changed, but the book is.
    const uint32_t seq = book.seq;
    CHECK(notes::apply(book, make_edit(notes::Op::Pin, first), 200));
    CHECK(book.pinned == first && book.seq == seq + 1 && notes::find(book, first)->updated_at == 100);
    CHECK(!notes::apply(book, make_edit(notes::Op::Pin, first), 201));     // already
    CHECK(!notes::apply(book, make_edit(notes::Op::Unpin, second), 201));  // not the pinned one
    CHECK(!notes::apply(book, make_edit(notes::Op::Pin, 99), 201));        // no such entry
    CHECK(book.pinned == first && book.seq == seq + 1);
    CHECK(notes::apply(book, make_edit(notes::Op::Pin, second), 202) && book.pinned == second);

    notes::Book read;
    CHECK(notes::from_json(notes::to_json(book), read) && read.pinned == second);
    // A pin on an entry that isn't there is dropped, not the book with it.
    std::string json = notes::to_json(book);
    const std::string field = "\"pinned\":" + std::to_string(second);
    CHECK(json.find(field) != std::string::npos);
    json.replace(json.find(field), field.size(), "\"pinned\":77");
    CHECK(notes::from_json(json, read) && read.pinned == 0 && read.entries.size() == 2);

    CHECK(notes::apply(book, make_edit(notes::Op::RemoveEntry, first), 203) && book.pinned == second);
    CHECK(notes::apply(book, make_edit(notes::Op::RemoveEntry, second), 204) && book.pinned == 0);
}

pip::env::Weather three_days(int year, int month, int day)
{
    pip::env::Weather weather;
    weather.valid = true;
    weather.day_count = 3;
    weather.days[0] = {year, month, day, 2, 50.4f, 38.6f, 10};
    weather.days[1] = {year, month, day + 1, 61, 45.2f, 35.4f, 70};
    weather.days[2] = {year, month, day + 2, 3, -0.4f, -12.6f, 29};
    return weather;
}

void test_glance()
{
    namespace ui = pip::ui;
    namespace st = pip::state;
    st::Zone zone;
    CHECK(st::parse_zone("EST5EDT,M3.2.0,M11.1.0", zone) || st::parse_zone("STD+5DST+4,M3.2.0/2,M11.1.0/2", zone));
    const auto utc = [](int y, int mo, int d, int h, int mi) { return st::to_epoch({y, mo, d, h, mi, 0}); };
    const pip::env::Weather weather = three_days(2026, 12, 22);
    ui::Glance g;

    // Nothing known and nothing pinned: nothing to show, and no wake for it.
    ui::fill_glance(g, false, utc(2026, 12, 22, 20, 0), zone, weather, nullptr, true, false);
    CHECK(!ui::glance_shown(g) && g.shown_date == 0 && g.portrait == 1 && g.turned == 0);
    CHECK(!ui::glance_due(g, utc(2026, 12, 25, 0, 0)));
    CHECK(ui::glance_day(g, 20261222) == nullptr && ui::glance_day(g, 0) == nullptr);

    // 3 pm in New York on a Tuesday. The day turns at 05:00 UTC, not at 00:00.
    ui::fill_glance(g, true, utc(2026, 12, 22, 20, 0), zone, weather, nullptr, false, true);
    CHECK(ui::glance_shown(g) && g.shown_date == 20261222 && g.portrait == 0 && g.turned == 1);
    CHECK(!ui::glance_due(g, utc(2026, 12, 23, 0, 0)) && !ui::glance_due(g, utc(2026, 12, 23, 4, 59)));
    CHECK(ui::glance_due(g, utc(2026, 12, 23, 5, 0)));
    CHECK(std::strcmp(ui::glance_weekday(20261222), "Tuesday") == 0);
    CHECK(std::strcmp(ui::glance_weekday(20261101), "Sunday") == 0);
    CHECK(std::strcmp(ui::glance_weekday(20280229), "Tuesday") == 0);
    char text[64];
    ui::glance_month_day(20261222, text, sizeof(text));
    CHECK(std::strcmp(text, "December 22") == 0);

    // Each day's own forecast, rain once it's likely, then none past the last.
    ui::glance_forecast(*ui::glance_day(g, 20261222), text, sizeof(text));
    CHECK(std::strcmp(text, "Partly cloudy, 50° / 39°") == 0);
    ui::glance_forecast(*ui::glance_day(g, 20261223), text, sizeof(text));
    CHECK(std::strcmp(text, "70% rain, 45° / 35°") == 0);
    ui::glance_forecast(*ui::glance_day(g, 20261224), text, sizeof(text));
    CHECK(std::strstr(text, "0° / -13°") != nullptr && std::strstr(text, "-0°") == nullptr);
    CHECK(ui::glance_day(g, 20261225) == nullptr && ui::glance_day(g, 20261221) == nullptr);

    // Across the change from daylight saving time (November 1, 2026): midnight
    // is 04:00 UTC before it and 05:00 after.
    ui::fill_glance(g, true, utc(2026, 10, 31, 20, 0), zone, {}, nullptr, true, false);
    CHECK(g.shown_date == 20261031 && ui::glance_due(g, utc(2026, 11, 1, 4, 0)) &&
          !ui::glance_due(g, utc(2026, 11, 1, 3, 59)));
    g.shown_date = 20261101;
    CHECK(!ui::glance_due(g, utc(2026, 11, 2, 4, 59)) && ui::glance_due(g, utc(2026, 11, 2, 5, 0)));

    // "Asleep since": as drawn the same day, with the weekday after midnight,
    // then the date once that would be ambiguous.
    ui::fill_glance(g, true, utc(2026, 12, 23, 2, 14), zone, weather, nullptr, true, false);  // 9:14 pm on the 22nd
    const int64_t slept = utc(2026, 12, 23, 2, 14);
    const auto since = [&](int64_t now) {
        ui::glance_since(g, slept, now, "9:14 pm", text, sizeof(text));
        return std::string(text);
    };
    CHECK(since(slept + 60) == "9:14 pm" && since(utc(2026, 12, 23, 5, 0)) == "Tue 9:14 pm");
    CHECK(since(utc(2026, 12, 28, 12, 0)) == "Tue 9:14 pm" && since(utc(2026, 12, 29, 12, 0)) == "Dec 22");
    ui::glance_since(g, slept, utc(2026, 12, 29, 12, 0), "", text, sizeof(text));
    CHECK(text[0] == '\0');  // unknown stays unknown

    // The pin: open items only, in order; without a date too.
    notes::Book book = sample_book();
    uint32_t shopping = 0;
    uint32_t plain = 0;
    for (const notes::Entry &entry : book.entries) {
        (entry.title == "Shopping" ? shopping : plain) = entry.id;
    }
    notes::apply(book, make_edit(notes::Op::Pin, shopping), 5);
    ui::fill_glance(g, false, 0, zone, weather, &book, true, false);
    CHECK(ui::glance_shown(g) && g.pin == static_cast<uint8_t>(ui::GlancePin::List));
    CHECK(g.open == 5 && g.total == 7 && std::strcmp(g.title, "Shopping") == 0);
    CHECK(std::strcmp(g.text, "Milk\nRice\nCoffee beans, medium roast\nLemons\nBin bags") == 0);
    notes::apply(book, make_edit(notes::Op::Unpin, shopping), 6);
    ui::fill_glance(g, false, 0, zone, weather, &book, true, false);
    CHECK(!ui::glance_shown(g) && g.title[0] == '\0');

    // More than fits: whole items only, valid UTF-8, and the true count kept.
    uint32_t big = 0;
    notes::apply(book, make_edit(notes::Op::AddList, 0, 0, nullptr, -1, "Much"), 7, &big);
    std::string items;
    for (int i = 0; i < 60; ++i) {
        items += (i > 0 ? "\n" : "") + std::to_string(i) + " ééééééééééééééééééééééééééééééééééééééééé";
    }
    notes::apply(book, make_edit(notes::Op::AddItems, big, 0, items.c_str()), 8);
    notes::apply(book, make_edit(notes::Op::Pin, big), 9);
    ui::fill_glance(g, true, utc(2026, 12, 22, 20, 0), zone, weather, &book, true, false);
    CHECK(g.open == 60 && std::strlen(g.text) < sizeof(g.text) && std::strlen(g.text) > 400);
    std::string line;
    int whole_lines = 0;
    for (const char *c = g.text;; ++c) {
        if (*c == '\n' || *c == '\0') {
            // Its number, whole two-byte letters, then the ellipsis.
            const size_t letters = line.find(' ') + 1;
            CHECK(line.size() > 3 && line.compare(line.size() - 3, 3, "…") == 0);
            CHECK((line.size() - 3 - letters) % 2 == 0);
            ++whole_lines;
            line.clear();
            if (*c == '\0') {
                break;
            }
        } else {
            line += *c;
        }
    }
    CHECK(whole_lines >= 9);  // at least what the sleep screen has rows for in landscape

    // A note's body, cut the same way.
    uint32_t note = 0;
    notes::apply(book, make_edit(notes::Op::AddNote, 0, 0, std::string(2000, 'n').c_str(), -1, "Long"), 10, &note);
    notes::apply(book, make_edit(notes::Op::Pin, note), 11);
    ui::fill_glance(g, true, utc(2026, 12, 22, 20, 0), zone, weather, &book, true, false);
    CHECK(g.pin == static_cast<uint8_t>(ui::GlancePin::Note) && std::strlen(g.text) == sizeof(g.text) - 1);
}

// The Pin button in a list and a note, both ways up; and that pinning, here
// or on the phone page, puts the sleep screen back to Pip's own.
void test_shell_pin()
{
    namespace ui = pip::ui;
    namespace st = pip::state;
    using pip::gfx::Turn;
    Frame f;
    for (const bool portrait : {false, true}) {
        const Turn turn = portrait ? Turn::PortraitClockwise : Turn::Landscape;
        st::PetState pet;
        pip::pet::Engine engine(pet);
        pip::focus::Timer timer;
        ui::Shell shell(engine, timer);
        shell.set_wall_clock(1793974340, true);
        st::ScreenPrefs prefs;
        prefs.portrait = portrait;
        prefs.sleep = st::SleepShow::Picture;
        prefs.picture = "Cat.p2b";
        shell.set_screen(prefs);
        shell.take_screen_changed();
        notes::Book book = sample_book();
        uint32_t long_note = 0;
        std::string body;
        for (int i = 0; i < 80; ++i) {
            body += "Line " + std::to_string(i) + "\n";
        }
        notes::apply(book, make_edit(notes::Op::AddNote, 0, 0, body.c_str(), -1, "A title too long for the header by far"), 9,
                     &long_note);
        shell.attach_notes(book);
        std::string problem;
        const auto press = [&](int id, uint32_t at) {
            shell.render(f.canvas);
            CHECK(shell.targets().index_of(id) >= 0);
            shell.handle(tap_target(shell, id, turn), at);
        };
        const auto fits = [&](const char *what) {
            shell.render(f.canvas);
            const bool ok = targets_fit(shell.targets(), f.canvas, &problem) && is_mono(f.canvas);
            CHECK(ok);
            if (!ok) {
                std::printf("  %s, %s: %s\n", portrait ? "portrait" : "landscape", what, problem.c_str());
            }
        };
        press(ui::kTargetTabBase + 1, 100);
        press(ui::kTargetToolBase + ui::kToolNotes, 200);
        shell.render(f.canvas);
        CHECK(shell.targets().index_of(ui::kTargetNotesPin) < 0);  // only inside an entry
        press(ui::kTargetNotesRowBase + 0, 300);                   // the newest: the long note
        fits("a note");
        press(ui::kTargetNotesPin, 400);
        CHECK(book.pinned == long_note && shell.take_notes_changed());
        CHECK(shell.screen().sleep == st::SleepShow::Pip && shell.screen().picture == "Cat.p2b");
        CHECK(shell.take_screen_changed());
        fits("a pinned note");
        CHECK(std::strcmp(shell.status().job, "Shown asleep") == 0);
        CHECK(shell.ms_until_next_tick(400) <= ui::Shell::kNoticeMs);
        shell.tick(400 + ui::Shell::kNoticeMs);
        shell.render(f.canvas);
        CHECK(shell.status().job == nullptr || std::strcmp(shell.status().job, "Shown asleep") != 0);

        // Unpinning leaves the sleep choice alone, and says nothing.
        press(ui::kTargetNotesPin, 5000);
        CHECK(book.pinned == 0 && shell.take_notes_changed() && !shell.take_screen_changed());
        fits("unpinned again");
        CHECK(shell.status().job == nullptr || std::strcmp(shell.status().job, "Shown asleep") != 0);

        // The list, with ticked items: no Pin while it asks about clearing.
        shell.handle(hold(Button::Up), 5100);
        press(ui::kTargetNotesRowBase + 1, 5200);
        fits("a list");
        press(ui::kTargetNotesPin, 5300);
        CHECK(notes::find(book, book.pinned) != nullptr && notes::find(book, book.pinned)->title == "Shopping");
        fits("a pinned list");
        press(ui::kTargetNotesClear, 5400);
        fits("asking to clear");
        press(ui::kTargetNotesClearNo, 5500);
        shell.handle(hold(Button::Up), 5600);
        fits("the index");

        // From the phone: a new pin switches a picture back to Pip; the same
        // pin again (any other edit) doesn't undo the user's choice.
        prefs = shell.screen();
        prefs.sleep = st::SleepShow::PictureWithPip;
        shell.set_screen(prefs);
        shell.take_screen_changed();
        notes::apply(book, make_edit(notes::Op::Rename, long_note, 0, nullptr, -1, "Renamed"), 10);
        shell.notes_updated();
        CHECK(shell.screen().sleep == st::SleepShow::PictureWithPip && !shell.take_screen_changed());
        notes::apply(book, make_edit(notes::Op::Pin, long_note), 11);
        shell.notes_updated();
        CHECK(shell.screen().sleep == st::SleepShow::Pip && shell.take_screen_changed());

        // A pin already there at boot changes nothing.
        ui::Shell again(engine, timer);
        again.set_screen(prefs);
        again.take_screen_changed();
        again.attach_notes(book);
        again.notes_updated();
        CHECK(again.screen().sleep == st::SleepShow::PictureWithPip && !again.take_screen_changed());
    }
}

void test_glance_sleep_screen()
{
    namespace ui = pip::ui;
    namespace st = pip::state;
    namespace fonts = pip::gfx::fonts;
    Frame f;
    Frame plain;
    st::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    notes::Book book = sample_book();
    shell.attach_notes(book);
    shell.set_battery(82);
    const auto same = [&] { return std::memcmp(f.canvas.data(), plain.canvas.data(), pip::gfx::kGrayFrameBytes) == 0; };

    // The clock or the time zone unknown: the plain screen, and no date kept.
    shell.render_sleep(plain.canvas, 0);
    CHECK(shell.asleep_glance().shown_date == 0 && is_sleep_picture(plain.canvas));
    const int64_t now = st::to_epoch({2026, 12, 23, 18, 0, 0});  // a Wednesday
    shell.set_wall_clock(now, true);
    shell.render_sleep(f.canvas, 0);
    CHECK(shell.asleep_glance().shown_date == 0);
    ui::NetView net;
    net.revision = 1;
    std::snprintf(net.zone_rule, sizeof(net.zone_rule), "STD+5DST+4,M3.2.0/2,M11.1.0/2");
    shell.set_net(net);
    shell.render_sleep(f.canvas, 0);
    CHECK(shell.asleep_glance().shown_date == 20261223 && is_sleep_picture(f.canvas) && !same());
    shell.set_weather(three_days(2026, 12, 23));
    shell.render_sleep(plain.canvas, 0);
    CHECK(!same());  // the forecast

    // A picture, a cover, a session or a flat battery goes first: nothing kept
    // for a new day's wake then.
    st::ScreenPrefs prefs;
    prefs.sleep = st::SleepShow::Book;
    shell.set_screen(prefs);
    ui::BookSleep cover;
    cover.title = "A book";
    shell.set_sleep_book(&cover);
    shell.render_sleep(f.canvas, 0);
    CHECK(shell.asleep_glance().shown_date == 0);
    shell.set_sleep_book(nullptr);
    prefs.sleep = st::SleepShow::Pip;
    shell.set_screen(prefs);
    shell.set_power(st::BatteryLevel::Critical, 0);
    shell.render_sleep(f.canvas, 0);
    CHECK(shell.asleep_glance().shown_date == 0);
    shell.set_power(st::BatteryLevel::Ok, 0);

    // Every weekday, both ways up, with and without a pin: grays only in the
    // art, and nothing cut off at the right edge.
    uint32_t shopping = 0;
    for (const notes::Entry &entry : book.entries) {
        shopping = entry.title == "Shopping" ? entry.id : shopping;
    }
    for (const bool pinned : {false, true}) {
        if (pinned) {
            notes::apply(book, make_edit(notes::Op::Pin, shopping), 1);
        }
        for (const bool portrait : {false, true}) {
            for (int day = 0; day < 7; ++day) {
                ui::Glance glance;
                st::Zone utc;
                const int64_t at = now + day * 86400;
                ui::fill_glance(glance, true, at, utc, three_days(2026, 12, 23), &book, portrait, false);
                glance.days[1].code = 96;  // "Thunderstorm, hail": the longest there is, at its widest
                glance.days[1].rain = 0;
                glance.days[1].high = glance.days[1].low = -10;
                ui::SleepView view;
                view.glance = &glance;
                view.now = at;
                view.since = "Wed 12:00 pm";
                view.battery_percent = 100;
                f.canvas.set_shape(portrait ? 480 : 800, portrait ? 800 : 480);
                ui::draw_sleep_screen(f.canvas, view);
                bool edge = true;
                for (int y = 0; y < f.canvas.height(); ++y) {
                    for (int x = f.canvas.width() - 6; x < f.canvas.width(); ++x) {
                        edge = edge && f.canvas.pixel(x, y) == Gray::White;
                    }
                }
                CHECK(edge);
                CHECK(portrait || is_sleep_picture(f.canvas));
            }
        }
    }
    f.canvas.set_shape(800, 480);
    // The forecast's credit whole in the narrowest column it's drawn in.
    CHECK(pip::gfx::text_width(fonts::ui_sans_20, "Open-Meteo.com, CC BY 4.0") <= 348);
    CHECK(pip::gfx::text_width(fonts::ui_sans_20, "Weather: Open-Meteo.com, CC BY 4.0") <= 416);

    // Drawn again from the kept copy alone, as a timer wake does: the same
    // frame on the same day, another on the next.
    shell.render_sleep(f.canvas, 0);
    const ui::Glance kept = shell.asleep_glance();
    CHECK(kept.pin == static_cast<uint8_t>(ui::GlancePin::List));
    ui::SleepView view;
    view.glance = &kept;
    view.since = shell.asleep_since();
    view.battery_percent = 82;
    view.outfit = shell.asleep_outfit();
    view.now = now;
    ui::draw_sleep_screen(plain.canvas, view);
    CHECK(same());
    view.now = now + 86400;
    CHECK(ui::glance_due(kept, view.now));
    ui::draw_sleep_screen(plain.canvas, view);
    CHECK(!same());
}

void test_shell_outfits()
{
    namespace ui = pip::ui;
    namespace pet = pip::pet;
    using O = pet::Occasion;
    using pip::gfx::Turn;
    const auto at = [](int year, int month, int day) { return pip::state::to_epoch({year, month, day, 12, 0, 0}); };

    // Every occasion, both ways up: the Companion page stays black and white,
    // and the outfit and its scene change only Pip's stage and the garland's
    // band along the top (clear of the headline).
    for (bool portrait : {false, true}) {
        Frame plain;
        Frame dressed;
        const int w = portrait ? 480 : 800;
        const int h = portrait ? 800 : 480;
        Canvas a(w, h, plain.bytes.data());
        Canvas b(w, h, dressed.bytes.data());
        ui::HomeModel home;
        home.headline = "Hi, I'm Blip!";
        home.speech = "Hello.";
        home.primary_action = "Start focus";
        home.secondary_action = "Quick note";
        ui::HitList targets;
        a.clear(Gray::White);
        ui::draw_home_content(a, home, targets);
        const pip::gfx::Rect stage = portrait ? pip::gfx::Rect{0, ui::kStatusHeight, 480, 290}
                                              : pip::gfx::Rect{0, ui::kStatusHeight, 380, 310};
        const pip::gfx::Rect garland = {0, ui::kStatusHeight, w, 46};
        for (int o = 1; o <= static_cast<int>(O::Birthday); ++o) {
            home.occasion = static_cast<O>(o);
            home.outfit = pet::outfit_for(home.occasion);
            targets.clear();
            b.clear(Gray::White);
            ui::draw_home_content(b, home, targets);
            CHECK(is_mono(b));
            bool outside = false;
            bool changed = false;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (a.pixel(x, y) != b.pixel(x, y)) {
                        changed = true;
                        outside = outside || (!stage.contains(x, y) && !garland.contains(x, y));
                    }
                }
            }
            CHECK(changed && !outside);
            if (outside) {
                std::printf("  occasion %d draws outside Blip's stage (%s)\n", o, portrait ? "portrait" : "landscape");
            }
        }
    }

    Frame f;
    pip::state::PetState state;
    state.hatched_at = at(2026, 11, 4);  // no zone set: UTC
    pet::Engine engine(state);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    ui::NetView net;
    net.revision = 1;
    net.ready = true;
    shell.set_net(net);

    // The clock unknown: nothing to wear.
    CHECK(shell.occasion(0) == O::None);
    shell.render_sleep(f.canvas, 0);
    CHECK(shell.asleep_outfit() == pet::Outfit::None);

    // Halloween itself: the witch hat, and Pip says so.
    shell.set_wall_clock(at(2026, 10, 31), true);
    bool the_day = false;
    CHECK(shell.occasion(0, &the_day) == O::Halloween && the_day);
    CHECK(std::strcmp(shell.speech(), pet::occasion_line(O::Halloween)) == 0);
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    shell.render_sleep(f.canvas, 0);
    CHECK(shell.asleep_outfit() == pet::Outfit::WitchHat);
    // A few days before: the hat, and a countdown.
    shell.set_wall_clock(at(2026, 10, 27), true);
    CHECK(shell.occasion(0, &the_day) == O::Halloween && !the_day);
    CHECK(std::strcmp(shell.speech(), "4 more sleeps until Halloween. Boo!") == 0);
    shell.set_wall_clock(at(2026, 10, 30), true);
    CHECK(std::strcmp(shell.speech(), "Halloween is tomorrow! Got a costume?") == 0);

    // Pip's hatch day, a year on, and the day after.
    shell.set_wall_clock(at(2027, 11, 4), true);
    CHECK(shell.occasion(0, &the_day) == O::HatchDay && the_day);
    shell.set_wall_clock(at(2027, 11, 5), true);
    CHECK(shell.occasion(0, &the_day) == O::HatchDay && !the_day);
    CHECK(std::strcmp(shell.speech(), "Thanks for celebrating my hatch day!") == 0);

    // A tickle around an occasion has a holiday line.
    shell.set_wall_clock(at(2026, 10, 31), true);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetPip, Turn::Landscape), 10);
    CHECK(std::strcmp(shell.speech(), pet::occasion_tickle_line(O::Halloween, engine.state().tickles)) == 0);
    shell.tick(10000);  // the reaction is over
    shell.take_chime();

    // The tune: once on the day itself, never over a recording, and not
    // again that day.
    {
        pip::state::PetState tuned;
        tuned.hatched_at = at(2026, 11, 4);
        pet::Engine tuned_engine(tuned);
        pip::focus::Timer tuned_timer;
        ui::Shell tuner(tuned_engine, tuned_timer);
        tuner.set_net(net);
        tuner.set_wall_clock(at(2026, 10, 27), true);
        tuner.tick(0);
        CHECK(tuner.take_chime() == ui::Shell::Chime::None);  // only on the day itself
        tuner.set_wall_clock(at(2026, 10, 31), true);
        tuner.voice_started(100);
        tuner.tick(200);
        CHECK(tuner.take_chime() == ui::Shell::Chime::None);  // not over a recording
        tuner.voice_stopped(true, "Saved.", 300);
        tuner.tick(400);
        CHECK(tuner.take_chime() == ui::Shell::Chime::Holiday && tuner.tune_occasion() == O::Halloween);
        CHECK(tuned.tune_day == 20261031 && tuned_engine.take_changed());
        tuner.tick(500);
        CHECK(tuner.take_chime() == ui::Shell::Chime::None);  // once a day
        tuner.set_wall_clock(at(2027, 10, 31), true);
        tuner.tick(600);
        CHECK(tuner.take_chime() == ui::Shell::Chime::Holiday);  // and again next year
        // Dressing up turned off: no tune.
        pip::state::ScreenPrefs off = tuner.screen();
        off.outfits = false;
        tuner.set_screen(off);
        tuner.set_wall_clock(at(2028, 10, 31), true);
        tuner.tick(700);
        CHECK(tuner.take_chime() == ui::Shell::Chime::None);
    }

    // The user's birthday, from the phone page.
    shell.set_wall_clock(at(2027, 6, 15), true);
    CHECK(shell.occasion(0) == O::None);
    net.revision = 2;
    net.birthday_month = 6;
    net.birthday_day = 15;
    shell.set_net(net);
    CHECK(shell.occasion(0, &the_day) == O::Birthday && the_day);
    CHECK(std::strcmp(shell.speech(), pet::occasion_line(O::Birthday)) == 0);

    // A welcome is said first; the day's line waits for it.
    {
        pip::state::PetState fresh;
        pet::Engine welcoming(fresh);
        ui::Shell other(welcoming, timer);
        other.set_net(net);
        welcoming.wake(at(2027, 6, 15), 7);
        other.set_wall_clock(at(2027, 6, 15), true);
        CHECK(welcoming.welcoming() && other.occasion(0) == O::Birthday);
        CHECK(std::strcmp(other.speech(), welcoming.line()) == 0);
    }

    // Settings, Screen: the tick box turns outfits off and on again.
    shell.render(f.canvas);  // the sleep screen left no targets
    shell.handle(tap_target(shell, ui::kTargetTabBase + 2, Turn::Landscape), 100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetScreen, Turn::Landscape), 200);
    shell.render(f.canvas);
    std::string problem;
    CHECK(targets_fit(shell.targets(), f.canvas, &problem) && shell.targets().index_of(ui::kTargetScreenOutfits) >= 0);
    shell.handle(tap_target(shell, ui::kTargetScreenOutfits, Turn::Landscape), 300);
    CHECK(shell.take_screen_changed() && !shell.screen().outfits);
    CHECK(shell.occasion(0) == O::None && std::strcmp(shell.speech(), engine.line()) == 0);
    shell.render_sleep(f.canvas, 0);
    CHECK(shell.asleep_outfit() == pet::Outfit::None);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetScreenOutfits, Turn::Landscape), 400);
    CHECK(shell.take_screen_changed() && shell.screen().outfits && shell.occasion(0) == O::Birthday);
    // Upright too: the tick box fits beside the rest.
    shell.handle(tap_target(shell, ui::kTargetScreenPortrait, Turn::Landscape), 500);
    CHECK(shell.render(f.canvas) == Turn::PortraitClockwise);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem) && shell.targets().index_of(ui::kTargetScreenOutfits) >= 0);
    if (!problem.empty()) {
        std::printf("  Screen page: %s\n", problem.c_str());
    }

    // The setting round-trips; older files, without it, load with outfits on.
    pip::state::ScreenPrefs prefs;
    prefs.outfits = false;
    pip::state::ScreenPrefs read;
    CHECK(pip::state::from_json(pip::state::to_json(prefs), read) && !read.outfits);
    CHECK(pip::state::from_json(R"({"v":2,"seq":3,"portrait":true,"turned":false,"sleep":"pip","picture":""})", read) &&
          read.outfits);
}

void test_battery_level()
{
    using L = pip::state::BatteryLevel;
    using pip::state::next_battery_level;
    const auto at = [](int percent, int millivolts = 3900, bool usb = false) {
        pip::state::BatteryReading r;
        r.percent = percent;
        r.millivolts = millivolts;
        r.external = usb;
        return r;
    };
    // Going down needs no margin: 15% is low, 5% nearly empty.
    CHECK(next_battery_level(L::Unknown, at(80)) == L::Ok);
    CHECK(next_battery_level(L::Unknown, at(16)) == L::Ok);
    CHECK(next_battery_level(L::Unknown, at(15)) == L::Low);
    CHECK(next_battery_level(L::Ok, at(15)) == L::Low);
    CHECK(next_battery_level(L::Ok, at(6)) == L::Low);
    CHECK(next_battery_level(L::Ok, at(5)) == L::Critical);
    CHECK(next_battery_level(L::Ok, at(0)) == L::Critical);
    CHECK(next_battery_level(L::Unknown, at(3)) == L::Critical);
    // The voltage floor backs up the gauge's percent; no voltage reading leaves the percent alone.
    CHECK(next_battery_level(L::Ok, at(40, 3449)) == L::Critical);
    CHECK(next_battery_level(L::Ok, at(40, 3450)) == L::Ok);
    CHECK(next_battery_level(L::Ok, at(40, 0)) == L::Ok);
    // No reading keeps the level.
    CHECK(next_battery_level(L::Low, at(-1)) == L::Low);
    CHECK(next_battery_level(L::Critical, at(-1)) == L::Critical);
    CHECK(next_battery_level(L::Unknown, at(-1)) == L::Unknown);
    // USB lifts every level, even with no reading or a low voltage.
    CHECK(next_battery_level(L::Critical, at(2, 3300, true)) == L::Ok);
    CHECK(next_battery_level(L::Low, at(-1, 0, true)) == L::Ok);
    // Climbing back out takes 3 points above the threshold left behind.
    CHECK(next_battery_level(L::Low, at(16)) == L::Low);
    CHECK(next_battery_level(L::Low, at(18)) == L::Low);
    CHECK(next_battery_level(L::Low, at(19)) == L::Ok);
    CHECK(next_battery_level(L::Critical, at(7)) == L::Critical);
    CHECK(next_battery_level(L::Critical, at(8)) == L::Critical);
    CHECK(next_battery_level(L::Critical, at(9)) == L::Low);
    CHECK(next_battery_level(L::Critical, at(18)) == L::Low);
    CHECK(next_battery_level(L::Critical, at(30)) == L::Ok);
    CHECK(next_battery_level(L::Critical, at(30, 3400)) == L::Critical);  // still under the floor
    // What each level allows.
    CHECK(pip::state::radio_allowed(L::Unknown) && pip::state::radio_allowed(L::Ok));
    CHECK(!pip::state::radio_allowed(L::Low) && !pip::state::radio_allowed(L::Critical));
    CHECK(std::string(pip::state::battery_level_name(L::Critical)) == "critical");

    // Radio work Pip starts by itself wants 20% on battery, any charge on USB.
    using pip::state::background_radio_allowed;
    CHECK(background_radio_allowed(L::Ok, at(20)));
    CHECK(!background_radio_allowed(L::Ok, at(19)));
    CHECK(background_radio_allowed(L::Ok, at(-1)));  // no reading: as before
    CHECK(background_radio_allowed(L::Unknown, at(80)));
    CHECK(background_radio_allowed(L::Ok, at(3, 3400, true)));  // a flat battery on USB: the clock can sync
    CHECK(!background_radio_allowed(L::Low, at(30)));            // the level still rules
    CHECK(!background_radio_allowed(L::Critical, at(3, 3400, true)));
    // On USB next_battery_level() says Ok, so the two together let it run.
    CHECK(background_radio_allowed(next_battery_level(L::Critical, at(1, 3100, true)), at(1, 3100, true)));
}

void test_shell_power()
{
    namespace ui = pip::ui;
    using L = pip::state::BatteryLevel;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(5000, true);
    Frame f;
    shell.render(f.canvas);
    CHECK(shell.status().job == nullptr);  // nothing running, the battery not read yet
    const auto job = [&shell]() { return std::string(shell.status().job != nullptr ? shell.status().job : ""); };

    // Turning low: Pip says so once, and the status strip keeps saying so.
    shell.set_power(L::Ok, 100);
    CHECK(std::string(shell.speech()).find("battery") == std::string::npos);
    shell.set_power(L::Low, 200);
    CHECK(shell.power() == L::Low);
    CHECK(shell.face() == ui::Expression::Sleepy);
    CHECK(std::string(shell.speech()).find("battery") != std::string::npos);
    shell.render(f.canvas);
    CHECK(job() == "Low battery");
    shell.tick(200 + 9000);  // the reaction is over
    CHECK(std::string(shell.speech()).find("battery") == std::string::npos);
    shell.set_power(L::Critical, 9300);  // low to nearly empty: nothing new to say
    CHECK(std::string(shell.speech()).find("battery") == std::string::npos);
    shell.set_power(L::Low, 9400);

    // Refused radio work: "Charge me first" for a few seconds, then "Low battery" again.
    shell.radio_refused(10000);
    shell.render(f.canvas);
    CHECK(job() == "Charge me first");
    CHECK(shell.ms_until_next_tick(10000) <= ui::Shell::kNoticeMs);
    shell.tick(10000 + ui::Shell::kNoticeMs - 1);
    shell.render(f.canvas);
    CHECK(job() == "Charge me first");  // not quite yet
    CHECK(shell.tick(10000 + ui::Shell::kNoticeMs));  // redraws to take it away
    shell.render(f.canvas);
    CHECK(job() == "Low battery");

    // A running job keeps its pill; "Low battery" is for when nothing else is shown.
    ui::NetView net;
    net.revision = 1;  // set_net() skips a status it has seen
    net.activity = ui::NetActivity::Syncing;
    shell.set_net(net);
    shell.render(f.canvas);
    CHECK(job() == "Syncing");
    net.revision = 2;
    net.activity = ui::NetActivity::Off;
    shell.set_net(net);

    // Nearly empty: the sleep screen asks to be charged, and shows Pip even
    // with a book chosen for it.
    pip::ui::BookSleep reading;
    reading.title = "A Book";
    shell.set_sleep_book(&reading);
    pip::state::ScreenPrefs prefs = shell.screen();
    prefs.sleep = pip::state::SleepShow::Book;
    shell.set_screen(prefs);
    Frame flat_book;
    Frame flat_pip;
    Frame asleep;
    shell.set_power(L::Critical, 20000);
    shell.render_sleep(flat_book.canvas, 20000);
    CHECK(is_sleep_picture(flat_book.canvas));
    prefs.sleep = pip::state::SleepShow::Pip;
    shell.set_screen(prefs);
    shell.render_sleep(flat_pip.canvas, 20000);
    CHECK(flat_book.bytes == flat_pip.bytes);
    shell.set_power(L::Ok, 20000);
    shell.render_sleep(asleep.canvas, 20000);
    CHECK(asleep.bytes != flat_pip.bytes);  // "Sleeping..." rather than "Charge me..."

    // USB in (Ok): no pill.
    shell.render(f.canvas);
    CHECK(shell.status().job == nullptr);
}

void test_shell_nearby()
{
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    namespace soc = pip::social;

    soc::Encounters met;
    met.note(soc::PeerKind::Pip, 0xAAAA0000u, "Nimbus", -55, 1000);
    met.note(soc::PeerKind::Pip, 0xBBBB0000u, "", -80, 1100);
    met.set_mutual(soc::PeerKind::Pip, 0xAAAA0000u, soc::Mutual::Yes);
    // Pwnagotchis (Stage 2) share the list: one named, one that sent no name.
    met.note(soc::PeerKind::Pwnagotchi, 0xC0FFEE00u, "pwny<3", -62, 1200);
    met.note(soc::PeerKind::Pwnagotchi, 0xD00DD00Du, "", -90, 1150);

    for (bool portrait : {false, true}) {
        Frame f;
        pip::state::PetState pet;
        pip::pet::Engine engine(pet);
        pip::focus::Timer timer;
        ui::Shell shell(engine, timer);
        shell.set_wall_clock(2000, true);
        pip::state::ScreenPrefs prefs;
        prefs.portrait = portrait;
        shell.set_screen(prefs);
        shell.attach_social(met);
        shell.set_social(0x1234ABCD5678ULL, false, false, 0);
        const Turn turn = portrait ? Turn::PortraitClockwise : Turn::Landscape;
        std::string problem;
        const auto fits = [&](const char *what) {
            const bool ok = targets_fit(shell.targets(), f.canvas, &problem);
            CHECK(ok);
            if (!ok) {
                std::printf("  nearby %s %s: %s\n", portrait ? "portrait" : "landscape", what, problem.c_str());
                problem.clear();
            }
        };

        // Reach the Tools grid, then open Nearby.
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetTabBase + 1, turn), 100);  // Tools
        shell.render(f.canvas);
        CHECK(shell.tab() == ui::Tab::Tools);
        shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolNearby, turn), 150);
        CHECK(shell.tool() == ui::Shell::Tool::Nearby);
        CHECK(shell.nearby_open());
        CHECK(shell.render(f.canvas) == turn);
        fits("list");
        CHECK(shell.targets().index_of(ui::kTargetNearbyDiscoverable) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetNearbyLook) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetNearbyReset) >= 0);

        // Discoverability toggle flips the wanted state and asks the service.
        CHECK(!shell.discoverable_wanted());
        shell.handle(tap_target(shell, ui::kTargetNearbyDiscoverable, turn), 200);
        CHECK(shell.take_social_request() == ui::Shell::SocialRequest::SetDiscoverable);
        CHECK(shell.discoverable_wanted());
        shell.render(f.canvas);

        // Look around asks for a scan; the "Looking..." view still fits.
        shell.handle(tap_target(shell, ui::kTargetNearbyLook, turn), 300);
        CHECK(shell.take_social_request() == ui::Shell::SocialRequest::LookAround);
        shell.set_social(0x1234ABCD5678ULL, true, true, 2);
        CHECK(shell.render(f.canvas) == turn);
        fits("scanning");
        shell.set_social(0x1234ABCD5678ULL, true, false, 0);
        shell.render(f.canvas);

        // Reset identity asks first, then requests on confirm.
        shell.handle(tap_target(shell, ui::kTargetNearbyReset, turn), 400);
        CHECK(shell.render(f.canvas) == turn);
        fits("confirm");
        CHECK(shell.targets().index_of(ui::kTargetNearbyResetYes) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetNearbyResetNo) >= 0);
        shell.handle(tap_target(shell, ui::kTargetNearbyResetYes, turn), 500);
        CHECK(shell.take_social_request() == ui::Shell::SocialRequest::ResetIdentity);
    }

    // An empty journal shows the invitation, and still fits.
    {
        Frame f;
        pip::state::PetState pet;
        pip::pet::Engine engine(pet);
        pip::focus::Timer timer;
        ui::Shell shell(engine, timer);
        shell.set_wall_clock(2000, true);
        soc::Encounters none;
        shell.attach_social(none);
        shell.set_social(0x42ULL, false, false, 0);
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetTabBase + 1, Turn::Landscape), 100);
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolNearby, Turn::Landscape), 150);
        shell.render(f.canvas);
        std::string problem;
        CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    }
}

// The PCAP byte layout the capture writes, checked against what Wireshark and
// tshark expect, and the capture filter's choice of frames.
void test_pcap()
{
    namespace net = pip::net;

    // The global header: microsecond magic, version 2.4, snaplen 65535, the
    // radiotap link type.
    uint8_t global[net::kPcapGlobalHeaderBytes];
    net::pcap_global_header(global);
    CHECK(read_u32le(global + 0) == 0xa1b2c3d4);
    CHECK(global[4] == 2 && global[5] == 0 && global[6] == 4 && global[7] == 0);
    CHECK(read_u32le(global + 8) == 0 && read_u32le(global + 12) == 0);
    CHECK(read_u32le(global + 16) == 65535);
    CHECK(read_u32le(global + 20) == 127);  // LINKTYPE_IEEE802_11_RADIOTAP

    // 2.4 GHz channel centre frequencies.
    CHECK(net::channel_frequency(1) == 2412 && net::channel_frequency(6) == 2437 &&
          net::channel_frequency(11) == 2462 && net::channel_frequency(14) == 2484);

    // The radiotap header: version 0, 16 bytes, the three present fields, no
    // FCS flag, the channel and the signal.
    uint8_t radiotap[net::kRadiotapBytes];
    net::radiotap_header(radiotap, 6, -42);
    CHECK(radiotap[0] == 0 && radiotap[1] == 0);
    CHECK((radiotap[2] | (radiotap[3] << 8)) == 16);
    CHECK(read_u32le(radiotap + 4) == ((1u << 1) | (1u << 3) | (1u << 5)));
    CHECK(radiotap[8] == 0);  // flags: no FCS
    CHECK((radiotap[10] | (radiotap[11] << 8)) == 2437);
    CHECK((radiotap[12] | (radiotap[13] << 8)) == 0x0080);  // 2.4 GHz
    CHECK(static_cast<int8_t>(radiotap[14]) == -42);

    // The record header: epoch seconds and microseconds, both lengths the
    // radiotap header plus the frame.
    uint8_t record[net::kPcapRecordHeaderBytes];
    net::pcap_record_header(record, 1793978193LL * 1000000 + 250000, net::kRadiotapBytes + 100);
    CHECK(read_u32le(record + 0) == 1793978193u);
    CHECK(read_u32le(record + 4) == 250000u);
    CHECK(read_u32le(record + 8) == 116 && read_u32le(record + 12) == 116);
    // Without a clock, times are microseconds since boot: small, and the
    // microseconds field stays in range.
    net::pcap_record_header(record, 1500000, 16);
    CHECK(read_u32le(record + 0) == 1 && read_u32le(record + 4) == 500000);

    // The filter. All keeps everything; Management keeps management frames
    // (beacon, deauth) and drops data (EAPOL rides a data frame); OneNetwork
    // keeps only frames naming the target in an address.
    const uint8_t a[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x01};
    const uint8_t b[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x02};
    const Bytes beacon = beacon_frame(a, "Willow Lane", 6);
    const Bytes deauth = leave_frame(a, true);
    const Bytes eapol = eapol_frame(a, 2);
    CHECK(net::capture_keep(beacon.data(), beacon.size(), net::CaptureFilter::All, nullptr));
    CHECK(net::capture_keep(eapol.data(), eapol.size(), net::CaptureFilter::All, nullptr));
    CHECK(net::capture_keep(beacon.data(), beacon.size(), net::CaptureFilter::Management, nullptr));
    CHECK(net::capture_keep(deauth.data(), deauth.size(), net::CaptureFilter::Management, nullptr));
    CHECK(!net::capture_keep(eapol.data(), eapol.size(), net::CaptureFilter::Management, nullptr));
    CHECK(net::capture_keep(beacon.data(), beacon.size(), net::CaptureFilter::OneNetwork, a));
    CHECK(net::capture_keep(eapol.data(), eapol.size(), net::CaptureFilter::OneNetwork, a));
    CHECK(!net::capture_keep(beacon.data(), beacon.size(), net::CaptureFilter::OneNetwork, b));
    const uint8_t tooshort[4] = {0x80, 0x00, 0x00, 0x00};
    CHECK(!net::capture_keep(tooshort, sizeof(tooshort), net::CaptureFilter::All, nullptr));

    // A whole one-record file: global header, then record header, radiotap and
    // the frame; the record's stored length matches the bytes that follow.
    std::vector<uint8_t> file(global, global + sizeof(global));
    net::pcap_record_header(record, 0, net::kRadiotapBytes + beacon.size());
    net::radiotap_header(radiotap, 6, -55);
    file.insert(file.end(), record, record + sizeof(record));
    file.insert(file.end(), radiotap, radiotap + sizeof(radiotap));
    file.insert(file.end(), beacon.begin(), beacon.end());
    CHECK(file.size() == net::kPcapGlobalHeaderBytes + net::kPcapRecordHeaderBytes + net::kRadiotapBytes +
                             beacon.size());
    CHECK(read_u32le(file.data() + net::kPcapGlobalHeaderBytes + 8) == net::kRadiotapBytes + beacon.size());

    // With PIP_PCAP_OUT set, write a small capture of real frame types for an
    // external check (tshark) that the bytes parse, not only match constants.
    if (const char *out = std::getenv("PIP_PCAP_OUT")) {
        std::vector<uint8_t> whole(global, global + sizeof(global));
        const auto append = [&](const Bytes &frame, uint8_t channel, int8_t rssi, int64_t us) {
            net::pcap_record_header(record, us, net::kRadiotapBytes + frame.size());
            net::radiotap_header(radiotap, channel, rssi);
            whole.insert(whole.end(), record, record + sizeof(record));
            whole.insert(whole.end(), radiotap, radiotap + sizeof(radiotap));
            whole.insert(whole.end(), frame.begin(), frame.end());
        };
        const int64_t base = 1793978193LL * 1000000;
        append(beacon_frame(a, "Willow Lane", 6), 6, -55, base);
        append(leave_frame(a, true), 6, -60, base + 100000);
        append(eapol_frame(a, 1), 6, -58, base + 200000);
        append(eapol_frame(a, 2), 6, -58, base + 260000);
        FILE *fp = std::fopen(out, "wb");
        if (fp != nullptr) {
            std::fwrite(whole.data(), 1, whole.size(), fp);
            std::fclose(fp);
        }
    }
}

void test_shell_listen()
{
    namespace net = pip::net;
    namespace ui = pip::ui;
    using pip::gfx::Turn;
    using Request = ui::Shell::NetRequest;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    ui::NetView status;
    status.revision = 1;
    status.ready = true;
    shell.set_net(status);
    std::string problem;
    const auto fits = [&](const char *what, Turn turn) {
        const bool ok = shell.render(f.canvas) == turn && targets_fit(shell.targets(), f.canvas, &problem) &&
                        is_mono(f.canvas);
        CHECK(ok);
        if (!ok) {
            std::printf("  listen %s: %s\n", what, problem.c_str());
            problem.clear();
        }
    };
    const auto press = [&](int id, Turn turn, uint32_t at) {
        CHECK(shell.targets().index_of(id) >= 0);
        shell.handle(tap_target(shell, id, turn), at);
    };

    net::Listening heard;
    heard.revision = 1;
    heard.running = true;
    heard.seconds = 130;
    heard.frames = 5321;
    heard.networks = 14;
    heard.deauth = 42;
    heard.disassoc = 3;
    heard.eapol = 9;
    heard.handshakes = 2;
    heard.pwn_seen = 2;  // the Listen view's "Pwnagotchis seen" line (Stage 2)
    const uint16_t rates[] = {0, 120, 4, 9, 0, 2, 340, 18, 0, 3, 7, 61};
    for (int c = 1; c <= 11; ++c) {
        heard.rate[c] = rates[c];
        heard.networks_on[c] = static_cast<uint16_t>(c % 4);
    }
    heard.notable_count = 3;
    heard.notable[0].key = 71;
    heard.notable[1].key = 72;
    heard.notable[2].key = 73;
    std::snprintf(heard.notable[0].ssid, sizeof(heard.notable[0].ssid), "Willow Lane");
    heard.notable[0].channel = 6;
    heard.notable[0].deauth = 40;
    heard.notable[0].most = 32;
    heard.notable[1].channel = 11;  // no name heard
    heard.notable[1].eapol = 5;
    heard.notable[1].handshakes = 2;
    std::snprintf(heard.notable[2].ssid, sizeof(heard.notable[2].ssid), "Thirty-two characters, exactly!!");
    heard.notable[2].channel = 1;
    heard.notable[2].deauth = 2;
    heard.notable[2].disassoc = 3;
    heard.notable[2].eapol = 4;

    for (const bool portrait : {false, true}) {
        const Turn turn = portrait ? Turn::PortraitClockwise : Turn::Landscape;
        pip::state::ScreenPrefs prefs;
        prefs.portrait = portrait;
        shell.set_screen(prefs);
        shell.render(f.canvas);
        press(ui::kTargetTabBase + 1, turn, 100);  // Tools
        shell.render(f.canvas);
        press(ui::kTargetToolBase + ui::kToolWifi, turn, 200);
        shell.take_net_request();  // a first survey, the first time
        shell.render(f.canvas);
        press(ui::kTargetWifiListen, turn, 300);
        CHECK(shell.take_net_request() == Request::None);
        fits(portrait ? "portrait, before" : "before", turn);
        if (!portrait) {
            CHECK(shell.targets().index_of(ui::kTargetWifiChannel + 6) < 0);  // no chart before a session
        }
        // Listen: hopping.
        press(ui::kTargetWifiListenStart, turn, 400);
        CHECK(shell.take_net_request() == Request::Listen && shell.listen_channel() == 0);
        status.revision += 1;
        status.activity = ui::NetActivity::Listening;
        shell.set_net(status);
        heard.revision += 1;
        heard.pinned = 0;
        heard.bursts = 0;
        shell.set_listening(heard, 500);
        fits(portrait ? "portrait, hopping" : "hopping", turn);
        CHECK(shell.targets().index_of(ui::kTargetWifiListenStop) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetWifiListenStart) < 0);
        CHECK(shell.targets().index_of(ui::kTargetWifiAllChannels) < 0);
        for (int c = 1; c <= 11; ++c) {
            CHECK(shell.targets().index_of(ui::kTargetWifiChannel + c) >= 0);
        }
        CHECK(shell.targets().index_of(ui::kTargetWifiChannel) < 0);  // no channel 0
        // The capture control shows while listening (channel 12's old slot is
        // now the Capture button at 922).
        CHECK(shell.targets().index_of(ui::kTargetWifiCapture) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetWifiCaptureFilter) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetWifiCaptureNet) >= 0);  // a notable row captures one network
        // Capture asks to start with the chip's filter (all or management).
        press(ui::kTargetWifiCapture, turn, 505);
        CHECK(shell.take_net_request() == Request::StartCapture && shell.capture_key() == 0);
        const net::CaptureFilter before = shell.capture_filter();
        CHECK(before == net::CaptureFilter::All || before == net::CaptureFilter::Management);
        // The filter chip toggles between all and management.
        press(ui::kTargetWifiCaptureFilter, turn, 510);
        press(ui::kTargetWifiCapture, turn, 520);
        CHECK(shell.take_net_request() == Request::StartCapture);
        CHECK(shell.capture_filter() != before);
        CHECK(shell.capture_filter() == net::CaptureFilter::All ||
              shell.capture_filter() == net::CaptureFilter::Management);
        // Tapping a notable network captures just that one (by its key, not an address).
        press(ui::kTargetWifiCaptureNet + 0, turn, 530);
        CHECK(shell.take_net_request() == Request::StartCapture);
        CHECK(shell.capture_filter() == net::CaptureFilter::OneNetwork && shell.capture_key() == 71);
        // The list re-sorts each second, but the screen may show the old order
        // for up to ten: a tap means the network that was drawn there.
        shell.render(f.canvas);
        net::Listening resorted = heard;
        resorted.revision += 1;
        std::swap(resorted.notable[0], resorted.notable[1]);
        shell.set_listening(resorted, 531);  // no news, so no redraw yet
        shell.handle(tap_target(shell, ui::kTargetWifiCaptureNet + 0, turn), 532);
        CHECK(shell.take_net_request() == Request::StartCapture && shell.capture_key() == 71);
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetWifiCaptureNet + 0, turn), 533);
        CHECK(shell.take_net_request() == Request::StartCapture && shell.capture_key() == 72);
        heard.revision = resorted.revision;
        // A capture that didn't start, or ended by itself, is news, and says why.
        for (const net::CaptureFailure failure : {net::CaptureFailure::Card, net::CaptureFailure::Memory,
                                                  net::CaptureFailure::Network, net::CaptureFailure::Full}) {
            shell.render(f.canvas);
            const std::vector<uint8_t> before_failure(f.canvas.data(), f.canvas.data() + pip::gfx::kGrayFrameBytes);
            heard.revision += 1;
            heard.capture_failure = failure;
            shell.set_listening(heard, 534);
            CHECK(shell.pending_hint() != ui::RefreshHint::None);
            fits(portrait ? "portrait, no capture" : "no capture", turn);
            CHECK(shell.targets().index_of(ui::kTargetWifiCapture) >= 0);  // to try again
            CHECK(std::memcmp(before_failure.data(), f.canvas.data(), before_failure.size()) != 0);
        }
        heard.revision += 1;
        heard.capture_failure = net::CaptureFailure::None;
        shell.set_listening(heard, 535);
        // While capturing: the filter chip and per-network rows give way, and
        // Capture stops it.
        net::Listening caphear = heard;
        caphear.revision += 1;
        caphear.capturing = true;
        caphear.capture_filter = net::CaptureFilter::Management;
        caphear.capture_records = 1234;
        caphear.capture_bytes = 700u * 1024;
        caphear.capture_files = 1;
        shell.set_listening(caphear, 540);
        fits(portrait ? "portrait, capturing" : "capturing", turn);
        CHECK(shell.targets().index_of(ui::kTargetWifiCaptureFilter) < 0);
        CHECK(shell.targets().index_of(ui::kTargetWifiCaptureNet) < 0);
        press(ui::kTargetWifiCapture, turn, 550);
        CHECK(shell.take_net_request() == Request::StopCapture);
        heard.revision = caphear.revision + 1;  // back to not capturing for the rest
        shell.set_listening(heard, 560);
        // Stay on channel 6.
        press(ui::kTargetWifiChannel + 6, turn, 600);
        CHECK(shell.take_net_request() == Request::Listen && shell.listen_channel() == 6);
        heard.revision += 1;
        heard.pinned = 6;
        shell.set_listening(heard, 700);
        CHECK(shell.pending_hint() != ui::RefreshHint::None);
        fits(portrait ? "portrait, on channel 6" : "on channel 6", turn);
        // Only the time changed: no redraw until ten seconds have passed.
        heard.revision += 1;
        heard.seconds += 1;
        shell.set_listening(heard, 1700);
        CHECK(shell.pending_hint() == ui::RefreshHint::None);
        heard.revision += 1;
        heard.seconds += 9;
        shell.set_listening(heard, 700 + ui::Shell::kListenRedrawMs);
        CHECK(shell.pending_hint() != ui::RefreshHint::None);
        shell.render(f.canvas);
        // A burst: at once, and Pip reacts.
        heard.revision += 1;
        heard.bursts = 1;
        shell.set_listening(heard, 12000);
        CHECK(shell.pending_hint() != ui::RefreshHint::None);
        CHECK(shell.face() == ui::Expression::Curious);
        shell.render(f.canvas);
        press(ui::kTargetWifiAllChannels, turn, 13000);
        CHECK(shell.take_net_request() == Request::Listen && shell.listen_channel() == 0);
        press(ui::kTargetWifiListenStop, turn, 14000);
        CHECK(shell.take_net_request() == Request::StopListen);
        // Ended at the limit.
        status.revision += 1;
        status.activity = ui::NetActivity::Off;
        shell.set_net(status);
        heard.revision += 1;
        heard.running = false;
        heard.capped = true;
        heard.seconds = net::kListenMaxS;
        shell.set_listening(heard, 15000);
        fits(portrait ? "portrait, ended" : "ended", turn);
        CHECK(shell.targets().index_of(ui::kTargetWifiListenStart) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetWifiListenStop) < 0);
        // Nothing notable, and nothing heard.
        heard.revision += 1;
        const net::Listening kept = heard;
        heard.notable_count = 0;
        for (int c = 1; c <= 11; ++c) {
            heard.rate[c] = 0;
        }
        shell.set_listening(heard, 16000);
        fits(portrait ? "portrait, quiet" : "quiet", turn);
        heard = kept;
        // A channel after the session: listening starts there.
        press(ui::kTargetWifiChannel + 11, turn, 17000);
        CHECK(shell.take_net_request() == Request::Listen && shell.listen_channel() == 11);
        // Another job on the radio: no Listen button.
        status.revision += 1;
        status.activity = ui::NetActivity::Syncing;
        shell.set_net(status);
        shell.render(f.canvas);
        CHECK(shell.targets().index_of(ui::kTargetWifiListenStart) < 0);
        status.revision += 1;
        status.activity = ui::NetActivity::Off;
        shell.set_net(status);
        // The other views still work, and the burst seen doesn't react again.
        press(ui::kTargetWifiNearby, turn, 18000);
        CHECK(shell.targets().index_of(ui::kTargetWifiListenStart) < 0);
        shell.render(f.canvas);
        CHECK(shell.targets().index_of(ui::kTargetWifiChannel + 6) < 0);
        press(ui::kTargetWifiListen, turn, 19000);
        shell.render(f.canvas);
        press(ui::kTargetBack, turn, 20000);
        shell.render(f.canvas);
    }
}

void test_portrait_tools()
{
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    namespace notes = pip::notes;
    Frame f;
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    const int64_t now = 1793974340;
    shell.set_wall_clock(now, true);
    pip::state::ScreenPrefs prefs;
    prefs.portrait = true;
    shell.set_screen(prefs);
    const Turn turn = Turn::PortraitClockwise;
    std::string problem;
    const auto check = [&](const char *what, int on_top = -1) {
        const bool fits = shell.render(f.canvas) == turn && f.canvas.width() == 480 &&
                          targets_fit(shell.targets(), f.canvas, &problem, on_top);
        CHECK(fits);
        if (!fits) {
            std::printf("  portrait %s: %s\n", what, problem.empty() ? "not portrait" : problem.c_str());
            problem.clear();
        }
    };
    const auto press = [&](int id, uint32_t at) {
        CHECK(shell.targets().index_of(id) >= 0);
        shell.handle(tap_target(shell, id, turn), at);
    };

    // Notes: the index with twelve entries (pages), a long list, a long note.
    notes::Book book;
    uint32_t id = 0;
    for (int i = 0; i < 12; ++i) {
        notes::Edit e;
        e.op = i == 0 ? notes::Op::AddNote : notes::Op::AddList;
        e.title = "Entry " + std::to_string(i);
        if (i == 0) {
            e.text = std::string(40, 'w') + " and a note long enough to need several pages of lines in portrait. ";
            for (int k = 0; k < 6; ++k) {
                e.text += e.text;
            }
            e.has_text = true;
        }
        notes::apply(book, e, now, &id);
        if (i > 0) {
            notes::Edit items;
            items.op = notes::Op::AddItems;
            items.entry = id;
            items.text = "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\neleven\ntwelve";
            notes::apply(book, items, now);
        }
    }
    shell.attach_notes(book);
    shell.render(f.canvas);
    press(ui::kTargetTabBase + 1, 100);
    shell.render(f.canvas);
    press(ui::kTargetToolBase + ui::kToolNotes, 200);
    check("notes index");
    CHECK(shell.targets().index_of(ui::kTargetNotesDown) >= 0 && shell.targets().index_of(ui::kTargetNotesPhone) >= 0);
    CHECK(shell.targets().index_of(ui::kTargetNotesRowBase + 9) >= 0);  // ten rows, against landscape's five
    press(ui::kTargetNotesRowBase + 0, 300);  // the newest: a list
    check("notes list");
    press(ui::kTargetNotesRowBase + 1, 400);  // tick its second item
    check("notes list, one ticked");
    press(ui::kTargetNotesClear, 500);
    check("notes list, asking to clear");
    press(ui::kTargetNotesClearNo, 600);
    shell.handle(hold(Button::Up), 700);  // the index
    shell.render(f.canvas);
    press(ui::kTargetNotesDown, 800);  // the second page, where the note is
    shell.render(f.canvas);
    const int last = shell.targets().index_of(ui::kTargetNotesRowBase + 1);
    CHECK(last >= 0);
    press(ui::kTargetNotesRowBase + 1, 900);
    check("a note");
    CHECK(shell.targets().index_of(ui::kTargetNotesDown) >= 0);  // pages of it

    // Voice notes: a long list, then one open.
    std::vector<pip::voice::Note> voice;
    for (int i = 0; i < 9; ++i) {
        pip::voice::Note note;
        note.name = "v" + std::to_string(now - i * 600) + ".wav";
        note.created_at = now - i * 600;
        note.duration_ms = 4000 + i * 1000;
        note.has_text = i % 3 != 0;
        note.text = note.has_text ? "Remember to call about the bike's back brake before the weekend, please." : "";
        voice.push_back(note);
    }
    shell.set_voice_notes(voice, true);
    shell.handle(hold(Button::Up), 1000);  // the index
    shell.render(f.canvas);
    press(ui::kTargetNotesVoice, 1100);
    check("voice notes");
    CHECK(shell.targets().index_of(ui::kTargetVoiceOpen + 6) >= 0);  // seven rows
    press(ui::kTargetVoiceOpen + 1, 1200);
    check("a voice note");
    CHECK(shell.voice_selected() == voice[1].name);
    shell.handle(hold(Button::Up), 1300);
    shell.render(f.canvas);
    press(ui::kTargetVoiceDelete + 6, 1400);
    check("voice notes, asking to delete");
    press(ui::kTargetVoiceNo, 1500);

    // Environment, with a reading, the weather and a day of history.
    pip::env::Indoor indoor;
    indoor.valid = true;
    indoor.celsius = 21.4f;
    indoor.humidity = 48;
    shell.set_indoor(indoor);
    pip::env::Weather weather;
    weather.valid = true;
    weather.as_of = now - 600;
    weather.temperature = 8;
    weather.humidity = 80;
    weather.code = 3;
    weather.day_count = 3;
    for (int i = 0; i < 3; ++i) {
        weather.days[i] = {2026, 11, 6 + i, 61, 10.0f + i, 3.0f - i, 40};
    }
    shell.set_weather(weather);
    pip::env::History history;
    pip::env::clear(history);
    for (int i = 0; i < 48; ++i) {
        pip::env::Indoor reading = indoor;
        reading.celsius = 19 + (i % 12) * 0.3f;
        pip::env::record(history, now - (47 - i) * pip::env::History::kSlotS, reading);
    }
    shell.attach_history(history);
    ui::NetView net;
    net.revision = 1;
    net.ready = true;
    net.wifi_saved = true;
    std::snprintf(net.place, sizeof(net.place), "Springfield");
    std::snprintf(net.networks[0], sizeof(net.networks[0]), "HomeNet");
    shell.set_net(net);
    shell.handle(hold(Button::Up), 1600);  // Notes' index
    shell.handle(hold(Button::Up), 1700);  // the grid
    shell.render(f.canvas);
    press(ui::kTargetToolBase + ui::kToolEnvironment, 1800);
    check("environment");
    press(ui::kTargetEnvHistory, 1900);
    check("environment, past day");
    shell.handle(hold(Button::Up), 2000);
    shell.render(f.canvas);
    net.revision = 2;
    net.activity = ui::NetActivity::Portal;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    check("environment with the phone page");
    net.revision = 3;
    net.activity = ui::NetActivity::Off;
    shell.set_net(net);

    // Wi-Fi: twelve networks (pages), then the connection check.
    pip::net::Survey survey;
    survey.revision = 1;
    survey.ok = true;
    survey.found = survey.count = 12;
    for (int i = 0; i < survey.count; ++i) {
        std::snprintf(survey.networks[i].ssid, sizeof(survey.networks[i].ssid), "Network number %d", i);
        survey.networks[i].channel = static_cast<uint8_t>(1 + i % 11);
        survey.networks[i].rssi = static_cast<int8_t>(-40 - i * 3);
    }
    const bool fresh[pip::net::kSurveyMax] = {true, false, true};
    shell.set_survey(survey, fresh, 2, now, 2100);
    shell.handle(hold(Button::Up), 2200);  // the grid
    shell.render(f.canvas);
    press(ui::kTargetToolBase + ui::kToolWifi, 2300);
    shell.take_net_request();
    check("wi-fi nearby");
    CHECK(shell.targets().index_of(ui::kTargetWifiDown) >= 0 && shell.targets().index_of(ui::kTargetWifiScan) >= 0);
    press(ui::kTargetWifiConnection, 2400);
    check("wi-fi connection, before a check");
    pip::net::Diagnosis diagnosis;
    diagnosis.revision = 1;
    diagnosis.signal_count = 20;
    for (int i = 0; i < 20; ++i) {
        diagnosis.signal[i] = static_cast<int8_t>(-55 - i % 7);
    }
    shell.set_diagnosis(diagnosis);
    check("wi-fi connection");
    CHECK(shell.targets().index_of(ui::kTargetWifiCheck) >= 0);

    // The setup screen, with its QR code.
    net.revision = 4;
    net.activity = ui::NetActivity::Setup;
    std::snprintf(net.hotspot, sizeof(net.hotspot), "Blip-ab3k");
    std::snprintf(net.passphrase, sizeof(net.passphrase), "abcd-efgh-jkmn");
    std::snprintf(net.pin, sizeof(net.pin), "123456");
    std::snprintf(net.setup_line, sizeof(net.setup_line), "Waiting for your details on the page.");
    shell.set_net(net);
    shell.render(f.canvas);
    press(ui::kTargetTabBase + 2, 2500);
    check("wi-fi setup");
    press(ui::kTargetSetupCancel, 2600);
    CHECK(shell.take_net_request() == ui::Shell::NetRequest::StopSetup);

    // Part 3: Sudoku's levels, a board with its keypad, asking before a new
    // puzzle; the life counter's setup, a game for two, its menu.
    net.revision = 5;
    net.activity = ui::NetActivity::Off;
    shell.set_net(net);
    pip::sudoku::Game sudoku;
    shell.attach_sudoku(sudoku);
    pip::state::LifeGame life;
    shell.attach_life(life);
    shell.render(f.canvas);
    press(ui::kTargetTabBase + 1, 2700);
    shell.render(f.canvas);
    press(ui::kTargetToolBase + ui::kToolSudoku, 2800);
    check("sudoku levels");
    press(ui::kTargetSudokuLevel + 1, 2900);
    check("a sudoku board");
    int empty = -1;
    for (int cell = 0; cell < pip::sudoku::kCells && empty < 0; ++cell) {
        empty = pip::sudoku::is_given(sudoku, cell) ? -1 : cell;
    }
    press(ui::kTargetSudokuCell + empty, 3000);
    shell.render(f.canvas);
    press(ui::kTargetSudokuDigit + 5, 3100);
    CHECK(sudoku.entries[empty] == 5);
    shell.render(f.canvas);
    press(ui::kTargetSudokuPencil, 3200);
    check("a sudoku board, pencil on");
    press(ui::kTargetSudokuNew, 3300);
    check("sudoku, asking for a new puzzle");
    press(ui::kTargetSudokuNewNo, 3400);
    shell.render(f.canvas);
    press(ui::kTargetSudokuLeave, 3500);
    shell.render(f.canvas);
    CHECK(shell.tool() == ui::Shell::Tool::None);
    press(ui::kTargetToolBase + ui::kToolLife, 3600);
    check("life counter setup");
    press(ui::kTargetLifeBegin, 3700);  // two players at 20
    check("a life counter game for two", ui::kTargetLifeMenu);
    press(ui::kTargetLifeMinus + 1, 3800);  // the top player's minus, upside down for them
    CHECK(life.life[1] == 19 && life.life[0] == 20);
    shell.render(f.canvas);
    press(ui::kTargetLifeMenu, 3900);
    check("life counter menu");
}

// The Images tool and picture sleep screens (plan §4.5).
void test_images_tool()
{
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    namespace st = pip::state;
    Frame f;
    st::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    shell.set_battery(64);
    shell.attach_images();
    std::string problem;
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetTabBase + 1, Turn::Landscape), 100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolImages, Turn::Landscape), 200);
    CHECK(shell.images_open() && shell.take_images_request() == ui::ImagesScreen::Request::Scan);
    ui::ImagesScreen &images = *shell.images();
    images.set_shelf(ui::ImagesScreen::Shelf::Ready,
                     {{"Beach.p2b", false}, {"Cat.p2b", true}, {"Hills.p2b", false}});
    shell.images_updated();
    CHECK(shell.render(f.canvas) == Turn::Landscape && targets_fit(shell.targets(), f.canvas, &problem));
    CHECK(shell.targets().index_of(ui::kTargetImagesSleepPicture) < 0);  // no picture chosen yet

    // A portrait picture: shown in its own shape, whole.
    shell.handle(tap_target(shell, ui::kTargetImagesRow + 1, Turn::Landscape), 300);
    CHECK(shell.take_images_request() == ui::ImagesScreen::Request::Show && *images.wanted() == "Cat.p2b");
    CHECK(shell.pending_hint() == ui::RefreshHint::Picture);
    std::vector<uint8_t> cat(pip::gfx::kGrayFrameBytes);
    for (size_t i = 0; i < cat.size(); ++i) {
        cat[i] = static_cast<uint8_t>(i * 37);
    }
    images.shown(cat.data(), {480, 800});
    CHECK(shell.render(f.canvas) == Turn::PortraitClockwise && f.canvas.width() == 480);
    CHECK(std::memcmp(f.canvas.data(), cat.data(), cat.size()) == 0);
    CHECK(shell.targets().size() == 1);  // the picture: a tap brings the bar
    shell.handle(tap_target(shell, ui::kTargetImagesPicture, Turn::PortraitClockwise), 400);
    CHECK(shell.pending_hint() == ui::RefreshHint::Picture);
    shell.render(f.canvas);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem, ui::kTargetImagesPicture));
    shell.handle(tap_target(shell, ui::kTargetImagesSleepThis, Turn::PortraitClockwise), 500);
    CHECK(shell.screen().sleep == st::SleepShow::Picture && shell.screen().picture == "Cat.p2b");
    CHECK(shell.take_screen_changed());
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetImagesSleepThis) < 0);  // "Shown while asleep" instead
    // Down: the next picture, a landscape one.
    pip::input::Event down;
    down.kind = Kind::ButtonClick;
    down.button = Button::Down;
    shell.handle(down, 600);
    CHECK(shell.take_images_request() == ui::ImagesScreen::Request::Show && *images.wanted() == "Hills.p2b");
    std::vector<uint8_t> hills(pip::gfx::kGrayFrameBytes, 0xAA);
    images.shown(hills.data(), {800, 480});
    CHECK(shell.render(f.canvas) == Turn::Landscape && f.canvas.width() == 800);
    // Holding Up: the list, where Both can be chosen now.
    shell.handle(hold(Button::Up), 700);
    CHECK(shell.render(f.canvas) == Turn::Landscape && !images.full_screen());
    shell.handle(tap_target(shell, ui::kTargetImagesSleepBoth, Turn::Landscape), 800);
    CHECK(shell.screen().sleep == st::SleepShow::PictureWithPip && shell.take_screen_changed());
    shell.render(f.canvas);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem));
    // The phone page opening (its address arriving) redraws the list.
    // It says it's joining at once, before the network service answers.
    CHECK(shell.targets().index_of(ui::kTargetImagesPhoneStop) < 0);
    shell.handle(tap_target(shell, ui::kTargetImagesPhone, Turn::Landscape), 850);
    CHECK(shell.take_net_request() == ui::Shell::NetRequest::OpenPortal);
    shell.render(f.canvas);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem) && shell.targets().index_of(ui::kTargetImagesPhoneStop) >= 0);
    ui::NetView net;
    net.revision = 1;
    net.activity = ui::NetActivity::Portal;
    shell.set_net(net);
    shell.render(f.canvas);
    net.revision = 2;
    std::snprintf(net.address, sizeof(net.address), "192.168.1.23");
    std::snprintf(net.pin, sizeof(net.pin), "482916");
    shell.set_net(net);
    CHECK(shell.pending_hint() != ui::RefreshHint::None);
    shell.render(f.canvas);
    CHECK(targets_fit(shell.targets(), f.canvas, &problem) && shell.targets().index_of(ui::kTargetImagesPhoneStop) >= 0);
    net.revision = 3;
    net.activity = ui::NetActivity::Off;
    net.address[0] = '\0';
    shell.set_net(net);

    // The sleep screen: the picture in its own shape with the corner badge,
    // then snoozing Pip when it couldn't be loaded.
    shell.set_sleep_picture(cat.data(), {480, 800});
    CHECK(shell.render_sleep(f.canvas, 900) == Turn::PortraitClockwise && f.canvas.width() == 480);
    CHECK(std::memcmp(f.canvas.data(), cat.data(), 480 * 400 / 4) == 0);  // the top half untouched
    int white = 0;  // the badge's box: mostly white, where the picture had every gray
    for (int y = 640; y < 780; ++y) {
        for (int x = 300; x < 440; ++x) {
            white += f.canvas.pixel(x, y) == Gray::White ? 1 : 0;
        }
    }
    CHECK(white > 140 * 140 * 6 / 10);
    shell.set_screen([&] {
        st::ScreenPrefs prefs = shell.screen();
        prefs.sleep = st::SleepShow::Picture;
        return prefs;
    }());
    shell.render_sleep(f.canvas, 900);
    CHECK(std::memcmp(f.canvas.data(), cat.data(), cat.size()) == 0);  // the picture alone
    shell.set_sleep_picture(nullptr, {});
    CHECK(shell.render_sleep(f.canvas, 900) == Turn::Landscape);  // snoozing Pip, held as Pip is

    // Held upright, a landscape picture still shows sideways, whole.
    st::ScreenPrefs upright = shell.screen();
    upright.portrait = true;
    shell.set_screen(upright);
    shell.render(f.canvas);
    CHECK(f.canvas.width() == 480 && targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetImagesRow + 0, Turn::PortraitClockwise), 1000);
    CHECK(shell.take_images_request() == ui::ImagesScreen::Request::Show && *images.wanted() == "Beach.p2b");
    images.shown(hills.data(), {800, 480});
    CHECK(shell.render(f.canvas) == Turn::Landscape);
    // The phone page sets the choice too; a picture that went turns Pip back on.
    shell.set_sleep_choice(st::SleepShow::Pip, "");
    CHECK(shell.screen().sleep == st::SleepShow::Pip && shell.take_screen_changed());
    // The list's Book choice: the book being read.
    shell.handle(hold(Button::Up), 1100);
    shell.render(f.canvas);
    CHECK(!images.full_screen() && targets_fit(shell.targets(), f.canvas, &problem));
    shell.handle(tap_target(shell, ui::kTargetImagesSleepBook, Turn::PortraitClockwise), 1200);
    CHECK(shell.screen().sleep == st::SleepShow::Book && shell.take_screen_changed());
}

// The sleep pictures taking turns (plan §4.5): the choice in screen.json,
// when a change is due, which picture is next, and the Images tool's button.
void test_picture_turns()
{
    using pip::gfx::Turn;
    namespace ui = pip::ui;
    namespace st = pip::state;

    // screen.json: "change" is optional in version 2.
    st::ScreenPrefs prefs;
    prefs.seq = 3;
    prefs.sleep = st::SleepShow::Picture;
    prefs.picture = "Cat.p2b";
    st::ScreenPrefs read;
    for (const st::PictureChange change :
         {st::PictureChange::Never, st::PictureChange::EachSleep, st::PictureChange::Hourly, st::PictureChange::Daily}) {
        prefs.change = change;
        read.change = st::PictureChange::Never;
        CHECK(st::from_json(st::to_json(prefs), read) && read.change == change && read.picture == "Cat.p2b");
    }
    read.change = st::PictureChange::Daily;
    CHECK(st::from_json("{\"v\":2,\"seq\":1,\"portrait\":true,\"turned\":false,\"sleep\":\"picture\",\"picture\":\"A.p2b\"}",
                        read) &&
          read.change == st::PictureChange::Never);  // saved before the choice existed
    read.change = st::PictureChange::Daily;
    CHECK(st::from_json("{\"v\":2,\"seq\":1,\"portrait\":true,\"turned\":false,\"sleep\":\"picture\",\"picture\":\"A.p2b\","
                        "\"change\":\"fortnightly\"}",
                        read) &&
          read.change == st::PictureChange::Never);  // a newer firmware's choice: the file still loads
    st::PictureChange change = st::PictureChange::Never;
    CHECK(st::picture_change_from_name("hour", change) && change == st::PictureChange::Hourly);
    CHECK(!st::picture_change_from_name("Hour", change));

    // The button steps through them and comes round again.
    CHECK(st::next_change(st::PictureChange::Never) == st::PictureChange::EachSleep);
    CHECK(st::next_change(st::PictureChange::EachSleep) == st::PictureChange::Hourly);
    CHECK(st::next_change(st::PictureChange::Hourly) == st::PictureChange::Daily);
    CHECK(st::next_change(st::PictureChange::Daily) == st::PictureChange::Never);
    CHECK(st::change_period_s(st::PictureChange::Never) < 0 && st::change_period_s(st::PictureChange::EachSleep) == 0);
    CHECK(st::change_period_s(st::PictureChange::Hourly) == 3600 &&
          st::change_period_s(st::PictureChange::Daily) == 86400);

    // Due: an hour or a day after the picture went up, give or take the
    // early allowance; never for Never or EachSleep (which changes at sleep),
    // or when the start isn't known.
    const int64_t shown = 1793974340;
    CHECK(!st::picture_due(st::PictureChange::Hourly, shown, shown + 3600 - st::kChangeEarlyS - 1));
    CHECK(st::picture_due(st::PictureChange::Hourly, shown, shown + 3600 - st::kChangeEarlyS));
    CHECK(st::picture_due(st::PictureChange::Hourly, shown, shown + 5 * 3600));
    CHECK(!st::picture_due(st::PictureChange::Daily, shown, shown + 86400 - st::kChangeEarlyS - 1));
    CHECK(st::picture_due(st::PictureChange::Daily, shown, shown + 86400 - st::kChangeEarlyS));
    CHECK(!st::picture_due(st::PictureChange::EachSleep, shown, shown + 86400));
    CHECK(!st::picture_due(st::PictureChange::Never, shown, shown + 86400));
    CHECK(!st::picture_due(st::PictureChange::Hourly, 0, shown));
    CHECK(!st::picture_due(st::PictureChange::Hourly, shown, 0));
    // Half-hour wakes 20 s in, with the sleep timer 0.2% fast: an hour after
    // a picture went up at 21:14, it changes on the 22:30 wake, then each
    // hour on the half hour, even when the wake comes 7 s early.
    const int64_t at_2114 = shown;
    CHECK(!st::picture_due(st::PictureChange::Hourly, at_2114, at_2114 + 46 * 60 + 20));  // 22:00
    CHECK(st::picture_due(st::PictureChange::Hourly, at_2114, at_2114 + 76 * 60 + 20));   // 22:30
    const int64_t at_2230 = at_2114 + 76 * 60 + 20;
    CHECK(st::picture_due(st::PictureChange::Hourly, at_2230, at_2230 + 3600 - 7));

    // The next picture, in the Images tool's order (case ignored), round to
    // the first; a deleted picture's place is still known by its name.
    const std::vector<std::string> names = {"apple.p2b", "Beach.p2b", "cat.p2b"};
    CHECK(st::next_picture({}, "cat.p2b").empty());
    CHECK(st::next_picture(names, "Beach.p2b") == "cat.p2b");
    CHECK(st::next_picture(names, "beach.p2b") == "cat.p2b");
    CHECK(st::next_picture(names, "cat.p2b") == "apple.p2b");
    CHECK(st::next_picture(names, "Bird.p2b") == "cat.p2b");  // deleted, between Beach and cat
    CHECK(st::next_picture(names, "") == "apple.p2b");
    CHECK(st::next_picture({"only.p2b"}, "only.p2b") == "only.p2b");

    // A picture lies the way it was made; "turned around" turns it.
    CHECK(ui::picture_turn(true, false) == Turn::PortraitClockwise);
    CHECK(ui::picture_turn(true, true) == Turn::PortraitCounter);
    CHECK(ui::picture_turn(false, false) == Turn::Landscape);
    CHECK(ui::picture_turn(false, true) == Turn::LandscapeFlipped);

    // The Images tool: the button shows while a picture is the sleep screen
    // and there's another to change to.
    Frame f;
    st::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    shell.attach_images();
    std::string problem;
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetTabBase + 1, Turn::Landscape), 100);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolImages, Turn::Landscape), 200);
    ui::ImagesScreen &images = *shell.images();
    shell.take_images_request();
    images.set_shelf(ui::ImagesScreen::Shelf::Ready, {{"Beach.p2b", false}, {"Cat.p2b", true}});
    shell.images_updated();
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetImagesChange) < 0);  // snoozing Pip: nothing to change
    shell.set_sleep_choice(st::SleepShow::Picture, "Cat.p2b");
    shell.take_screen_changed();
    for (const bool portrait : {false, true}) {
        st::ScreenPrefs held = shell.screen();
        held.portrait = portrait;
        held.change = st::PictureChange::Never;
        shell.set_screen(held);
        const Turn turn = portrait ? Turn::PortraitClockwise : Turn::Landscape;
        CHECK(shell.render(f.canvas) == turn && targets_fit(shell.targets(), f.canvas, &problem));
        CHECK(shell.targets().index_of(ui::kTargetImagesChange) >= 0);
        CHECK(shell.targets().index_of(ui::kTargetImagesSleepBook) >= 0 &&
              shell.targets().index_of(ui::kTargetImagesRow + 1) >= 0);  // the choices and both rows still there
        for (const st::PictureChange expected : {st::PictureChange::EachSleep, st::PictureChange::Hourly,
                                                 st::PictureChange::Daily, st::PictureChange::Never}) {
            shell.handle(tap_target(shell, ui::kTargetImagesChange, turn), 300);
            CHECK(shell.screen().change == expected && shell.take_screen_changed());
            CHECK(shell.pending_hint() != ui::RefreshHint::None);
            shell.render(f.canvas);
            CHECK(targets_fit(shell.targets(), f.canvas, &problem));
        }
    }
    shell.set_sleep_choice(st::SleepShow::PictureWithPip, "Cat.p2b");
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetImagesChange) >= 0);  // Both too
    images.set_shelf(ui::ImagesScreen::Shelf::Ready, {{"Cat.p2b", true}});
    shell.images_updated();
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetImagesChange) < 0);  // one picture: nothing to change to
    if (!problem.empty()) {
        std::printf("    %s\n", problem.c_str());
    }

    // The sleep screen keeps when Pip fell asleep, for timer wakes to draw again.
    shell.render_sleep(f.canvas, 900);
    CHECK(std::strlen(shell.asleep_since()) > 0);
}

void test_shell_journal()
{
    namespace st = pip::state;
    Frame f;
    pip::state::PetState pet;
    pet.hatched_at = 1793811709;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    pip::ui::Shell shell(engine, timer);
    shell.set_wall_clock(1793974340, true);
    st::Journal journal;
    shell.attach_journal(journal);
    std::vector<st::Event> events;
    CHECK(!shell.take_events(events));

    // A finished focus session is an event.
    timer.start_work(1793974340);
    shell.tick(0);
    shell.tick(static_cast<uint32_t>(timer.work_minutes()) * 60 * 1000 + 1000);
    CHECK(shell.take_events(events) && events.size() == 1 && events[0].kind == st::EventKind::FocusDone);
    CHECK(events[0].value == static_cast<int32_t>(timer.work_minutes()) && events[0].at > 0);
    for (const st::Event &event : events) {
        st::add_event(journal, event);
    }
    CHECK(!shell.take_events(events));

    // New networks are one too.
    pip::net::Survey survey;
    survey.revision = 1;
    survey.ok = true;
    survey.found = survey.count = 2;
    const bool fresh[pip::net::kSurveyMax] = {true, true};
    shell.set_survey(survey, fresh, 2, 1793974400, 5000);
    CHECK(shell.take_events(events) && events.size() == 1 && events[0].kind == st::EventKind::NetworksMet &&
          events[0].value == 2);
    st::add_event(journal, events[0]);

    // The Journal tile (in Tools: plan §3.10) shows them and pages when there are many.
    shell.render(f.canvas);
    shell.handle(tap(300, 440), 5900);  // Tools
    shell.render(f.canvas);
    shell.handle(tap_target(shell, pip::ui::kTargetToolBase + pip::ui::kToolJournal, pip::gfx::Turn::Landscape), 6000);
    CHECK(shell.tab() == pip::ui::Tab::Tools && shell.journal_open());
    shell.render(f.canvas);
    CHECK(is_mono(f.canvas));
    CHECK(shell.targets().index_of(pip::ui::kTargetJournalDown) < 0);
    for (int i = 0; i < 12; ++i) {
        st::add_event(journal, {1793974340 - i * 7200, st::EventKind::VoiceNote, 10 + i, 0});
    }
    shell.journal_updated();
    CHECK(shell.pending_hint() != pip::ui::RefreshHint::None);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetJournalDown) >= 0);
    shell.handle(tap(744, 87), 7000);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(pip::ui::kTargetJournalUp) >= 0);
    shell.handle(tap(100, 440), 8000);  // Companion
    shell.render(f.canvas);
    shell.journal_updated();  // not on the Journal: nothing to redraw
    CHECK(shell.pending_hint() == pip::ui::RefreshHint::None);
}

}  // namespace

void test_zone()
{
    namespace st = pip::state;
    const auto at = [](int y, int mo, int d, int h, int mi, int s) { return st::to_epoch({y, mo, d, h, mi, s}); };
    st::Zone zone;

    // US Eastern, as the phone page writes it and in the classic form.
    for (const char *rule : {"STD+5DST+4,M3.2.0/2,M11.1.0/2", "EST5EDT,M3.2.0,M11.1.0"}) {
        CHECK(st::parse_zone(rule, zone));
        CHECK(zone.has_dst && zone.std_offset_s == -5 * 3600 && zone.dst_offset_s == -4 * 3600);
        CHECK(st::offset_at(zone, at(2026, 1, 15, 12, 0, 0)) == -5 * 3600);
        CHECK(st::offset_at(zone, at(2026, 3, 8, 6, 59, 59)) == -5 * 3600);  // 01:59:59 EST
        CHECK(st::offset_at(zone, at(2026, 3, 8, 7, 0, 0)) == -4 * 3600);    // 02:00 EST becomes 03:00 EDT
        CHECK(st::offset_at(zone, at(2026, 7, 4, 12, 0, 0)) == -4 * 3600);
        CHECK(st::offset_at(zone, at(2026, 11, 1, 5, 59, 59)) == -4 * 3600);
        CHECK(st::offset_at(zone, at(2026, 11, 1, 6, 0, 0)) == -5 * 3600);  // 02:00 EDT becomes 01:00 EST
        CHECK(st::offset_at(zone, at(2027, 3, 14, 7, 0, 0)) == -4 * 3600);  // the second Sunday of 2027
        CHECK(st::offset_at(zone, at(2027, 3, 14, 6, 59, 0)) == -5 * 3600);
    }
    const st::CivilTime local = st::to_local(zone, at(2026, 11, 6, 14, 12, 20));
    CHECK(local.year == 2026 && local.month == 11 && local.day == 6 && local.hour == 9 && local.minute == 12);

    // Central Europe: the last Sunday of March and of October.
    CHECK(st::parse_zone("CET-1CEST,M3.5.0,M10.5.0/3", zone));
    CHECK(st::offset_at(zone, at(2026, 3, 29, 0, 59, 59)) == 3600);
    CHECK(st::offset_at(zone, at(2026, 3, 29, 1, 0, 0)) == 7200);
    CHECK(st::offset_at(zone, at(2026, 10, 25, 0, 59, 59)) == 7200);
    CHECK(st::offset_at(zone, at(2026, 10, 25, 1, 0, 0)) == 3600);
    CHECK(st::offset_at(zone, at(2027, 3, 28, 1, 0, 0)) == 7200);  // 2027's last Sunday of March

    // Sydney saves daylight across the new year.
    CHECK(st::parse_zone("AEST-10AEDT,M10.1.0,M4.1.0/3", zone));
    CHECK(st::offset_at(zone, at(2026, 1, 15, 0, 0, 0)) == 11 * 3600);
    CHECK(st::offset_at(zone, at(2026, 4, 4, 15, 59, 59)) == 11 * 3600);
    CHECK(st::offset_at(zone, at(2026, 4, 4, 16, 0, 0)) == 10 * 3600);
    CHECK(st::offset_at(zone, at(2026, 6, 1, 0, 0, 0)) == 10 * 3600);
    CHECK(st::offset_at(zone, at(2026, 10, 3, 15, 59, 59)) == 10 * 3600);
    CHECK(st::offset_at(zone, at(2026, 10, 3, 16, 0, 0)) == 11 * 3600);
    CHECK(st::offset_at(zone, at(2026, 12, 31, 23, 0, 0)) == 11 * 3600);

    // Fixed offsets, quoted names, minutes.
    CHECK(st::parse_zone("<+0530>-5:30", zone) && !zone.has_dst && st::offset_at(zone, 0) == 19800);
    CHECK(st::parse_zone("<-03>3", zone) && zone.std_offset_s == -3 * 3600);
    CHECK(st::parse_zone("UTC0", zone) && zone.std_offset_s == 0);
    CHECK(st::parse_zone("STD-5:45", zone) && zone.std_offset_s == 5 * 3600 + 45 * 60);
    CHECK(st::parse_zone("STD+3DST,M3.5.0/-2,M10.5.0/25", zone) && zone.dst_offset_s == -2 * 3600);
    CHECK(zone.start.time_s == -2 * 3600 && zone.end.time_s == 25 * 3600);

    // Refused: anything malformed, DST without dates, other date forms.
    for (const char *bad : {"", "EST", "ES5", "EST5EDT", "EST5EDT,M3.2.0", "EST5EDT,J60,J300", "EST5EDT,60,300",
                            "EST25", "EST5:60", "EST5EDT,M13.2.0,M11.1.0", "EST5EDT,M3.6.0,M11.1.0",
                            "EST5EDT,M3.2.7,M11.1.0", "EST5EDT,M3.2.0,M11.1.0x", "EST5EDT,M3.2.0,M11.1.0/168",
                            "<AB>5", "<ABC5", "EST5 ", "EST5EDT4,M3.2.0,M11.1.0,", "EST0005",
                            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA5"}) {
        st::Zone untouched;
        untouched.std_offset_s = 77;
        CHECK(!st::parse_zone(bad, untouched) && untouched.std_offset_s == 77);
    }
    CHECK(!st::parse_zone(nullptr, zone));
    CHECK(st::offset_at(st::fixed_zone(-18000), 1793974340) == -18000);

    char text[16];
    st::format_clock({2026, 1, 1, 21, 5, 0}, false, text, sizeof(text));
    CHECK(std::strcmp(text, "21:05") == 0);
    st::format_clock({2026, 1, 1, 21, 5, 0}, true, text, sizeof(text));
    CHECK(std::strcmp(text, "9:05 pm") == 0);
    st::format_clock({2026, 1, 1, 0, 30, 0}, true, text, sizeof(text));
    CHECK(std::strcmp(text, "12:30 am") == 0);
    st::format_clock({2026, 1, 1, 12, 0, 0}, true, text, sizeof(text));
    CHECK(std::strcmp(text, "12:00 pm") == 0);
    st::format_clock({2026, 1, 1, 7, 9, 0}, false, text, sizeof(text));
    CHECK(std::strcmp(text, "07:09") == 0);
    st::format_hour(0, true, text, sizeof(text));
    CHECK(std::strcmp(text, "12 am") == 0);
    st::format_hour(18, true, text, sizeof(text));
    CHECK(std::strcmp(text, "6 pm") == 0);
    st::format_hour(6, false, text, sizeof(text));
    CHECK(std::strcmp(text, "06:00") == 0);
    st::format_offset(0, text, sizeof(text));
    CHECK(std::strcmp(text, "UTC") == 0);
    st::format_offset(-18000, text, sizeof(text));
    CHECK(std::strcmp(text, "UTC-5") == 0);
    st::format_offset(19800, text, sizeof(text));
    CHECK(std::strcmp(text, "UTC+5:30") == 0);
    st::format_offset(-12600, text, sizeof(text));
    CHECK(std::strcmp(text, "UTC-3:30") == 0);
}

void test_history()
{
    namespace env = pip::env;
    using H = env::History;
    H history;
    env::clear(history);
    const int64_t base = 1793974340;  // 2026-11-06 14:12:20 UTC
    const auto reading = [](float c, float h) {
        env::Indoor r;
        r.valid = true;
        r.celsius = c;
        r.humidity = h;
        return r;
    };
    env::Indoor out;
    CHECK(env::wants_reading(history, base));
    CHECK(!env::reading_at(history, env::slot_of(base), out));
    CHECK(env::seconds_to_next_slot(base) == 1800 - (14 * 3600 + 12 * 60 + 20) % 1800);
    CHECK(env::seconds_to_next_slot(env::slot_of(base) * H::kSlotS) == 1800);

    // The first reading of each half hour counts.
    CHECK(env::record(history, base, reading(21.34f, 45.6f)));
    CHECK(!env::wants_reading(history, base + 60));
    CHECK(!env::record(history, base + 60, reading(25, 50)));
    CHECK(env::reading_at(history, env::slot_of(base), out) && out.valid);
    CHECK(std::fabs(out.celsius - 21.3f) < 0.001f && out.humidity == 46);
    CHECK(env::wants_reading(history, base + 1800));

    // Invalid or implausible readings and unknown clocks are skipped.
    env::Indoor invalid;
    CHECK(!env::record(history, base + 1800, invalid));
    CHECK(!env::record(history, base + 1800, reading(200, 50)));
    CHECK(!env::record(history, base + 1800, reading(20, 101)));
    CHECK(!env::record(history, base + 1800, reading(NAN, 50)));
    CHECK(!env::record(history, 0, reading(20, 50)));
    CHECK(!env::wants_reading(history, 0));

    // A gap of three hours leaves those half hours empty.
    CHECK(env::record(history, base + 6 * 1800, reading(19.0f, 50)));
    for (int i = 1; i < 6; ++i) {
        CHECK(!env::reading_at(history, env::slot_of(base) + i, out));
    }

    // The clock put back two hours: what's dated after now goes, the rest stays.
    CHECK(env::wants_reading(history, base + 2 * 1800));
    CHECK(env::record(history, base + 2 * 1800, reading(20.0f, 48)));
    CHECK(history.newest == env::slot_of(base) + 2 && !env::wants_reading(history, base + 2 * 1800));
    CHECK(env::reading_at(history, env::slot_of(base) + 2, out) && std::fabs(out.celsius - 20.0f) < 0.001f);
    CHECK(env::reading_at(history, env::slot_of(base), out));
    CHECK(env::record(history, base + 6 * 1800, reading(19.0f, 50)));
    CHECK(!env::reading_at(history, env::slot_of(base) + 5, out));
    // Back by seconds, into a half hour that has its reading: this one counts.
    CHECK(env::record(history, base + 7 * 1800, reading(19.5f, 50)));
    CHECK(env::record(history, base + 6 * 1800, reading(19.2f, 50)));
    CHECK(env::reading_at(history, env::slot_of(base) + 6, out) && std::fabs(out.celsius - 19.2f) < 0.001f);
    CHECK(!env::reading_at(history, env::slot_of(base) + 7, out));

    // A day later the old readings have rolled out of the window.
    CHECK(env::record(history, base + 48 * 1800, reading(-5.5f, 0)));
    CHECK(!env::reading_at(history, env::slot_of(base), out));
    CHECK(env::reading_at(history, env::slot_of(base) + 2, out));
    CHECK(env::reading_at(history, env::slot_of(base) + 48, out) && std::fabs(out.celsius + 5.5f) < 0.001f);

    // A clock a week ahead, put right: the history goes on from now, with
    // nothing left of the wrong week (it once stopped until that week was over).
    env::History ahead = history;
    CHECK(env::record(ahead, base + 7 * 48 * 1800, reading(25, 50)));
    CHECK(env::wants_reading(ahead, base + 49 * 1800));
    CHECK(env::record(ahead, base + 49 * 1800, reading(21.0f, 50)));
    CHECK(ahead.newest == env::slot_of(base) + 49 && !env::wants_reading(ahead, base + 49 * 1800));
    int of_the_day = 0;
    for (int64_t s = ahead.newest - H::kSlots + 1; s <= ahead.newest; ++s) {
        of_the_day += env::reading_at(ahead, s, out) ? 1 : 0;
    }
    CHECK(of_the_day == 1);
    CHECK(env::record(ahead, base + 50 * 1800, reading(21.5f, 50)));

    // A jump of more than a day clears everything before it.
    CHECK(env::record(history, base + 200 * 1800, reading(22, 40)));
    int kept = 0;
    for (int64_t s = history.newest - H::kSlots + 1; s <= history.newest; ++s) {
        kept += env::reading_at(history, s, out) ? 1 : 0;
    }
    CHECK(kept == 1);

    // The file copy round-trips and refuses damage.
    CHECK(env::record(history, base + 199 * 1800, reading(21.5f, 41)));
    env::History copy;
    CHECK(env::from_json(env::to_json(history), copy));
    CHECK(copy.newest == history.newest);
    for (int64_t s = history.newest - H::kSlots + 1; s <= history.newest; ++s) {
        env::Indoor a;
        env::Indoor b;
        const bool has_a = env::reading_at(history, s, a);
        CHECK(has_a == env::reading_at(copy, s, b));
        CHECK(!has_a || (a.celsius == b.celsius && a.humidity == b.humidity));
    }
    env::History empty;
    env::clear(empty);
    CHECK(env::from_json(env::to_json(empty), copy) && copy.newest == 0);
    CHECK(env::wants_reading(copy, base));
    std::string json = env::to_json(history);
    CHECK(!env::from_json(json.substr(0, json.size() / 2), copy));
    CHECK(!env::from_json("{\"v\":2,\"newest\":5,\"t\":[],\"h\":[]}", copy));
    CHECK(!env::from_json("{\"v\":1,\"newest\":5,\"t\":[1],\"h\":[1]}", copy));
    const size_t at = json.find("215");
    CHECK(at != std::string::npos);
    json.replace(at, 3, "9999");
    CHECK(!env::from_json(json, copy));
    CHECK(copy.newest == 0);  // a refused copy leaves the destination alone
}

void test_sudoku_solver()
{
    namespace sd = pip::sudoku;
    for (int cell = 0; cell < sd::kCells; ++cell) {
        const auto &peers = sd::peers(cell);
        std::set<int> distinct(peers.begin(), peers.end());
        CHECK(distinct.size() == 20 && distinct.count(cell) == 0);
        for (int peer : peers) {
            const auto &back = sd::peers(peer);
            CHECK(std::find(back.begin(), back.end(), cell) != back.end());
        }
    }

    // Wikipedia's example, and Arto Inkala's puzzle (one solution, beyond Pip's techniques).
    sd::Grid grid;
    sd::Grid solution;
    CHECK(sd::from_text("53..7....6..195....98....6.8...6...34..8.3..17...2...6.6....28....419..5....8..79", grid));
    CHECK(sd::count_solutions(grid, 2, &solution) == 1);
    CHECK(sd::to_text(solution) ==
          "534678912672195348198342567859761423426853791713924856961537284287419635345286179");
    CHECK(sd::grade(grid) == sd::Technique::NakedSingle && sd::givens(grid) == 30);
    CHECK(sd::from_text("8..........36......7..9.2...5...7.......457.....1...3...1....68..85...1..9....4..", grid));
    CHECK(sd::count_solutions(grid, 2, &solution) == 1);
    CHECK(sd::to_text(solution) ==
          "812753649943682175675491283154237896369845721287169534521974368438526917796318452");
    CHECK(sd::grade(grid) == sd::Technique::Unsolved);
    sd::Grid empty{};
    CHECK(sd::count_solutions(empty, 2) == 2 && sd::grade(empty) == sd::Technique::Unsolved);
    sd::Grid clash{};
    clash[0] = 5;
    clash[8] = 5;  // the same row
    CHECK(!sd::consistent(clash) && sd::count_solutions(clash, 2) == 0 && sd::grade(clash) == sd::Technique::Unsolved);
    CHECK(!sd::from_text(std::string(80, '.'), grid) && !sd::from_text(std::string(80, '.') + "x", grid));
    CHECK(sd::from_text(std::string(81, '0'), grid) && sd::givens(grid) == 0);

    // Generated puzzles: from a full, consistent grid; symmetric; one solution.
    std::mt19937 rng(7);
    for (int i = 0; i < 20; ++i) {
        const sd::Grid full = sd::random_solution(rng);
        CHECK(sd::givens(full) == 81 && sd::consistent(full));
        const sd::Grid puzzle = sd::make_puzzle(full, i % 2 ? 0 : 36, rng);
        CHECK(sd::count_solutions(puzzle, 2) == 1);
        for (int cell = 0; cell < sd::kCells; ++cell) {
            CHECK(puzzle[cell] == 0 || puzzle[cell] == full[cell]);
            CHECK((puzzle[cell] == 0) == (puzzle[80 - cell] == 0));
        }
        CHECK(i % 2 || sd::givens(puzzle) >= 35);
    }

    // The packs: 100 per level, each fits its level, no puzzle twice.
    std::set<std::string> seen;
    for (int l = 0; l < sd::kLevels; ++l) {
        const auto level = static_cast<sd::Level>(l);
        CHECK(sd::pack_size(level) == 100);
        for (int i = 0; i < sd::pack_size(level); ++i) {
            const sd::Grid puzzle = sd::pack_puzzle(level, i);
            CHECK(sd::fits_level(puzzle, level));
            CHECK(seen.insert(sd::to_text(puzzle)).second);
        }
        CHECK(sd::pack_puzzle(level, 100) == sd::pack_puzzle(level, 0));  // wraps
    }
    CHECK(!sd::fits_level(grid, sd::Level::Hard));  // Inkala's needs more than Pip knows
}

void test_sudoku_game()
{
    namespace sd = pip::sudoku;
    sd::Game game;
    CHECK(!game.active);
    sd::start(game, sd::Level::Easy);
    CHECK(game.active && game.index == 0 && game.next[0] == 1 && !game.solved);
    CHECK(game.givens == sd::pack_puzzle(sd::Level::Easy, 0));
    CHECK(sd::count_solutions(game.givens, 2) == 1);

    int given = -1;
    int empty = -1;
    for (int cell = 0; cell < sd::kCells; ++cell) {
        if (game.givens[cell] != 0 && given < 0) {
            given = cell;
        }
        if (game.givens[cell] == 0 && empty < 0) {
            empty = cell;
        }
    }
    CHECK(given >= 0 && empty >= 0);
    sd::Move move;
    CHECK(!sd::set_digit(game, given, 1, move) && move.empty());
    CHECK(!sd::toggle_mark(game, given, 1, move));
    CHECK(!sd::erase(game, given, move));

    // Pencil marks, then a digit that clears its own marks from the cells it sees.
    const int digit = game.solution[empty];
    const int peer = sd::peers(empty)[0];
    const bool peer_open = !sd::is_given(game, peer);
    if (peer_open) {
        CHECK(sd::toggle_mark(game, peer, digit, move));
    }
    CHECK(sd::toggle_mark(game, empty, 3, move) && game.marks[empty] == (1 << 3));
    move.clear();
    CHECK(sd::set_digit(game, empty, digit, move));
    CHECK(sd::digit_at(game, empty) == digit && game.marks[empty] == 0);
    CHECK(!peer_open || (game.marks[peer] & (1 << digit)) == 0);
    CHECK(!sd::set_digit(game, empty, digit, move));  // the same digit: nothing changes
    CHECK(!sd::toggle_mark(game, empty, 4, move));    // a filled cell takes no marks
    sd::undo(game, move);
    CHECK(game.entries[empty] == 0 && game.marks[empty] == (1 << 3));
    CHECK(!peer_open || (game.marks[peer] & (1 << digit)) != 0);
    move.clear();
    CHECK(sd::erase(game, empty, move) && game.marks[empty] == 0);
    CHECK(!sd::erase(game, empty, move));

    // A wrong digit shows as a conflict with the given it repeats.
    int row_given = -1;
    for (int c = 0; c < 9; ++c) {
        const int cell = (empty / 9) * 9 + c;
        if (sd::is_given(game, cell)) {
            row_given = cell;
            break;
        }
    }
    CHECK(row_given >= 0);
    move.clear();
    CHECK(sd::set_digit(game, empty, game.givens[row_given], move));
    const auto clash = sd::conflicts(game);
    CHECK(clash.test(empty) && clash.test(row_given) && clash.count() >= 2);
    CHECK(sd::placed(game, game.givens[row_given]) >= 2);
    sd::undo(game, move);
    CHECK(sd::conflicts(game).none());

    // Solving: the last digit counts the win, once.
    for (int cell = 0; cell < sd::kCells; ++cell) {
        if (!sd::is_given(game, cell)) {
            move.clear();
            sd::set_digit(game, cell, game.solution[cell], move);
        }
    }
    CHECK(sd::placed(game, 5) == 9);
    CHECK(sd::take_solved(game) && game.solved && game.wins[0] == 1);
    CHECK(!sd::take_solved(game) && game.wins[0] == 1);

    // The save file round-trips and refuses damage.
    game.seq = 7;
    game.played_s = 754;
    game.marks[empty] = 0;
    sd::Game copy;
    CHECK(sd::from_json(sd::to_json(game), copy));
    CHECK(copy.active && copy.seq == 7 && copy.level == sd::Level::Easy && copy.index == 0);
    CHECK(copy.givens == game.givens && copy.entries == game.entries && copy.marks == game.marks);
    CHECK(copy.solution == game.solution && copy.solved && copy.played_s == 754);
    CHECK(copy.next == game.next && copy.wins == game.wins);
    std::string json = sd::to_json(game);
    CHECK(!sd::from_json(json.substr(0, json.size() - 3), copy));
    CHECK(!sd::from_json("{\"v\":2}", copy));
    // Givens that no longer make a puzzle: the file loads, the board doesn't.
    sd::Game broken = game;
    broken.givens = {};
    CHECK(sd::from_json(sd::to_json(broken), copy) && !copy.active && copy.wins == game.wins);
    // An entry on a given's cell or a stray mark bit is dropped on loading.
    sd::Game tampered = game;
    tampered.entries[given] = 9;
    tampered.marks[empty] = 0xFFFF;
    CHECK(sd::from_json(sd::to_json(tampered), copy));
    CHECK(copy.entries[given] == 0 && copy.marks[empty] == 0x3FE);

    // The newest valid copy wins.
    sd::Game older = game;
    older.seq = 3;
    const std::vector<std::string> copies = {sd::to_json(older), "garbage", sd::to_json(game)};
    CHECK(sd::load_newest(copies, copy) == 2 && copy.seq == 7);
    CHECK(sd::load_newest({"", "{}"}, copy) == -1);

    // Each start moves through the pack and wraps at its end.
    game.next[2] = 99;
    sd::start(game, sd::Level::Hard);
    CHECK(game.index == 99 && game.next[2] == 0 && game.entries == sd::Grid{} && game.played_s == 0);
    sd::start(game, sd::Level::Hard);
    CHECK(game.index == 0 && game.next[2] == 1);
}

void test_backup()
{
    namespace bk = pip::backup;
    // Real records: Pip with a name and visits, a shopping list, a Sudoku under way.
    pip::state::PetState pet;
    pet.name = "Blip";
    pet.boots = 42;
    pet.seq = 9;
    pip::notes::Book book;
    pip::notes::Edit edit;
    CHECK(pip::notes::parse_edit("{\"op\":\"add_list\",\"title\":\"Shopping\"}", edit));
    uint32_t list = 0;
    CHECK(pip::notes::apply(book, edit, 1793974340, &list));
    CHECK(pip::notes::parse_edit("{\"op\":\"add_items\",\"entry\":" + std::to_string(list) + ",\"text\":\"milk\\neggs\"}",
                                 edit));
    CHECK(pip::notes::apply(book, edit, 1793974340));
    pip::sudoku::Game game;
    pip::sudoku::start(game, pip::sudoku::Level::Medium);
    game.seq = 4;

    bk::Bundle bundle;
    bundle.made_at = 1793974340;
    bundle.firmware = "test";
    bundle.records = {{"pet.json", pip::state::to_json(pet)},
                      {"notes.json", pip::notes::to_json(book)},
                      {"sudoku.json", pip::sudoku::to_json(game)}};
    bundle.has_settings = true;
    std::snprintf(bundle.settings.place, sizeof(bundle.settings.place), "Berlin, State of Berlin, Germany");
    bundle.settings.latitude = 52.5244;
    bundle.settings.longitude = 13.4105;
    bundle.settings.fahrenheit = true;
    std::snprintf(bundle.settings.zone_name, sizeof(bundle.settings.zone_name), "America/New_York");
    std::snprintf(bundle.settings.zone_rule, sizeof(bundle.settings.zone_rule), "STD+5DST+4,M3.2.0/2,M11.1.0/2");
    bundle.settings.twelve_hour = true;

    const std::string json = bk::to_json(bundle);
    CHECK(json.find("password") == std::string::npos && json.find("wifi") == std::string::npos &&
          json.find("openai") == std::string::npos);
    bk::Bundle back;
    std::string problem;
    CHECK(bk::from_json(json, back, problem));
    CHECK(back.made_at == 1793974340 && back.firmware == "test" && back.records.size() == 3);
    pip::state::PetState pet_back;
    CHECK(pip::state::from_json(back.records[0].second, pet_back) && pet_back.boots == 42 && pet_back.seq == 9);
    pip::notes::Book book_back;
    CHECK(pip::notes::from_json(back.records[1].second, book_back) && book_back.entries.size() == 1 &&
          book_back.entries[0].items.size() == 2);
    pip::sudoku::Game game_back;
    CHECK(pip::sudoku::from_json(back.records[2].second, game_back) && game_back.givens == game.givens &&
          game_back.level == pip::sudoku::Level::Medium);
    CHECK(back.has_settings && std::strcmp(back.settings.place, bundle.settings.place) == 0);
    CHECK(back.settings.latitude == 52.5244 && back.settings.fahrenheit && back.settings.twelve_hour);
    CHECK(std::strcmp(back.settings.zone_rule, bundle.settings.zone_rule) == 0);

    // Settings alone, or records alone, are fine; nothing at all isn't.
    bk::Bundle part = bundle;
    part.records.clear();
    CHECK(bk::from_json(bk::to_json(part), back, problem) && back.records.empty() && back.has_settings);
    part = bundle;
    part.has_settings = false;
    CHECK(bk::from_json(bk::to_json(part), back, problem) && !back.has_settings);
    part.records.clear();
    CHECK(!bk::from_json(bk::to_json(part), back, problem) && problem == "That backup is empty.");

    // The user's birthday (plan §3.11) goes along only when set; older backups have none.
    CHECK(json.find("birthday") == std::string::npos);
    CHECK(bk::from_json(json, back, problem) && back.settings.birthday_month == 0 && back.settings.birthday_day == 0);
    part = bundle;
    part.settings.birthday_month = 2;
    part.settings.birthday_day = 29;
    CHECK(bk::from_json(bk::to_json(part), back, problem) && back.settings.birthday_month == 2 &&
          back.settings.birthday_day == 29);
    part.settings.birthday_month = 4;
    part.settings.birthday_day = 30;
    const std::string with_birthday = bk::to_json(part);
    const auto changed_day = [&](const char *day) {
        std::string text = with_birthday;
        const size_t at = text.find("30", text.find("\"day\""));
        return text.replace(at, 2, day);
    };
    CHECK(bk::from_json(changed_day("12"), back, problem) && back.settings.birthday_day == 12);
    CHECK(pip::net::check_birthday(0, 0) && pip::net::check_birthday(2, 29) && pip::net::check_birthday(12, 31));
    CHECK(!pip::net::check_birthday(2, 30) && !pip::net::check_birthday(4, 31) && !pip::net::check_birthday(13, 1));
    CHECK(!pip::net::check_birthday(0, 5) && !pip::net::check_birthday(5, 0) && !pip::net::check_birthday(-1, -1));

    // Refusals, each leaving the destination alone.
    back.firmware = "untouched";
    const auto refused = [&](const std::string &text, const char *expected) {
        std::string why;
        const bool loaded = bk::from_json(text, back, why);
        CHECK(!loaded && back.firmware == "untouched");
        if (expected != nullptr) {
            CHECK(why == expected);
        }
        return !loaded;
    };
    refused("not json", "That isn't a Blip backup.");
    refused("{\"pip_backup\":2,\"records\":{}}", "That backup comes from a newer Blip. Update Blip first.");
    refused("{\"pip_backup\":1,\"records\":[]}", "That backup is damaged.");
    refused("{\"pip_backup\":1,\"records\":{\"evil.json\":{}}}", "That backup holds something Blip doesn't know.");
    refused("{\"pip_backup\":1,\"records\":{\"notes.json\":{\"v\":99}}}",
            "That backup's copy of the notes and lists is damaged. Nothing was changed.");
    refused("{\"pip_backup\":1,\"records\":{\"pet.json\":{\"v\":2},\"pet.json\":{\"v\":2}}}", nullptr);
    std::string bad = json;
    bad.replace(bad.find("52.5244"), 7, "152.524");
    refused(bad, "That backup's settings are damaged. Nothing was changed.");
    bad = json;
    bad.replace(bad.find("STD+5DST+4"), 10, "nonsense!!");
    refused(bad, "That backup's settings are damaged. Nothing was changed.");
    refused(json.substr(0, json.size() / 2), "That isn't a Blip backup.");
    refused(changed_day("31"), "That backup's settings are damaged. Nothing was changed.");  // April 31
    refused(changed_day("30.5"), "That backup's settings are damaged. Nothing was changed.");
    refused(changed_day("\"30\""), "That backup's settings are damaged. Nothing was changed.");

    // The newest valid copy is the one backed up.
    pip::state::PetState older = pet;
    older.seq = 3;
    const std::vector<std::string> copies = {pip::state::to_json(older), "garbage", pip::state::to_json(pet)};
    CHECK(bk::newest_copy("pet.json", copies) == copies[2]);
    CHECK(bk::newest_copy("pet.json", {"", "x", ""}).empty());
    CHECK(bk::newest_copy("focus.json", copies).empty());
    CHECK(!bk::valid_record("focus.json", copies[0]) && bk::valid_record("pet.json", copies[0]));

    // The Journal is backed up too, and checked like the rest.
    pip::state::Journal journal;
    pip::state::add_event(journal, {1793974340, pip::state::EventKind::FocusDone, 25, 0});
    bk::Bundle with_journal;
    with_journal.records = {{"journal.json", pip::state::to_json(journal)}};
    CHECK(bk::from_json(bk::to_json(with_journal), back, problem) && back.records[0].first == "journal.json");
    back.firmware = "untouched";
    refused("{\"pip_backup\":1,\"records\":{\"journal.json\":{\"v\":1,\"seq\":1,\"e\":[[1,99,0,0]]}}}",
            "That backup's copy of the Journal is damaged. Nothing was changed.");
    // The life counter's game and the Reader's places and bookmarks go along too (2026-11-19).
    pip::state::LifeGame life;
    pip::state::new_life_game(life, 3, 30);
    pip::state::change_life(life, 1, -7);
    pip::books::ReaderState places;
    pip::books::remember(places, "0123456789abcdef", 123456, 1250000);  // the place, in a 1.25 MB text
    pip::books::set_marks(places, "0123456789abcdef", {1000, 5000});
    bk::Bundle more;
    more.records = {{"life.json", pip::state::to_json(life)}, {"reader.json", pip::books::to_json(places)}};
    CHECK(bk::valid_record("life.json", more.records[0].second) && bk::valid_record("reader.json", more.records[1].second));
    CHECK(bk::from_json(bk::to_json(more), back, problem) && back.records.size() == 2);
    pip::state::LifeGame life_back;
    CHECK(pip::state::from_json(back.records[0].second, life_back) && life_back.players == 3 && life_back.life[1] == 23);
    pip::books::ReaderState places_back;
    CHECK(pip::books::from_json(back.records[1].second, places_back));
    CHECK(pip::books::marks_of(places_back, "0123456789abcdef").size() == 2);
    CHECK(bk::newest_copy("life.json", {"", more.records[0].second, ""}) == more.records[0].second);
    CHECK(!bk::valid_record("life.json", "{\"v\":1}") && !bk::valid_record("reader.json", "[1,2]"));
    back.firmware = "untouched";
    refused("{\"pip_backup\":1,\"records\":{\"life.json\":{\"v\":99}}}",
            "That backup's copy of the life counter's game is damaged. Nothing was changed.");
    // And the voice notes' settings.
    pip::voice::VoiceSettings voice_settings;
    voice_settings.keep_days = 30;
    CHECK(bk::valid_record("voice.json", pip::voice::to_json(voice_settings)));
    CHECK(!bk::valid_record("voice.json", "{\"v\":1,\"seq\":1,\"keep\":5,\"month\":0,\"seconds\":0}"));
    back.firmware = "untouched";
    refused("{\"pip_backup\":1,\"records\":{\"voice.json\":{\"v\":1}}}",
            "That backup's copy of the voice notes' settings is damaged. Nothing was changed.");
}

void test_wifi_qr()
{
    using pip::net::wifi_qr_payload;
    CHECK(wifi_qr_payload("Blip-ab3k", "abcd-efgh-jkmn") == "WIFI:T:WPA;S:Blip-ab3k;P:abcd-efgh-jkmn;;");
    CHECK(wifi_qr_payload("a;b,c:d", "p\\q\"r") == R"(WIFI:T:WPA;S:a\;b\,c\:d;P:p\\q\"r;;)");
    Frame f;
    f.canvas.clear(Gray::White);
    const int side = pip::ui::draw_qr(f.canvas, 10, 10, 230, wifi_qr_payload("Blip-ab3k", "abcd-efgh-jkmn").c_str());
    CHECK(side > 0 && side <= 230 && side % 37 == 0);  // version 3: 29 modules plus the quiet zone
    CHECK(f.canvas.pixel(10, 10) == Gray::White);       // the quiet zone
    CHECK(f.canvas.pixel(10 + side / 37 * 4, 10 + side / 37 * 4) == Gray::Black);  // a finder pattern's corner
    CHECK(pip::ui::draw_qr(f.canvas, 0, 0, 40, "too small to draw") == 0);
    CHECK(pip::ui::draw_qr(f.canvas, 0, 0, 400, std::string(400, 'x').c_str()) == 0);  // more than version 10 holds
}

void test_voice()
{
    namespace vc = pip::voice;
    // The header: a 512-byte RIFF/WAVE with a JUNK pad, sizes from the data.
    uint8_t header[vc::kHeaderBytes];
    vc::make_header(header, 32000);
    CHECK(std::memcmp(header, "RIFF", 4) == 0 && std::memcmp(header + 8, "WAVEfmt ", 8) == 0);
    CHECK(header[4] == ((512 - 8 + 32000) & 0xFF) && header[5] == (((512 - 8 + 32000) >> 8) & 0xFF));
    CHECK(header[24] == 0x80 && header[25] == 0x3E);  // 16000 Hz
    CHECK(std::memcmp(header + 36, "JUNK", 4) == 0 && std::memcmp(header + 504, "data", 4) == 0);
    CHECK(header[508] == 0x00 && header[509] == 0x7D);  // 32000 bytes of data
    CHECK(vc::data_bytes(512 + 32001) == 32000 && vc::data_bytes(100) == 0 && vc::data_bytes(512) == 0);
    CHECK(vc::duration_ms(32000) == 1000 && vc::duration_ms(48000) == 1500);

    // The cleaner: DC goes away, a speech-band tone gains 24 dB, nothing wraps.
    vc::Cleaner cleaner;
    std::vector<int16_t> dc(16000, 1500);
    cleaner.process(dc.data(), dc.size());
    CHECK(std::abs(dc.back()) < 5);
    cleaner.reset();
    std::vector<int16_t> tone(16000);
    for (size_t i = 0; i < tone.size(); ++i) {
        tone[i] = static_cast<int16_t>(1000 + 300 * std::sin(2 * M_PI * 1000 * i / 16000.0));  // offset + 1 kHz
    }
    cleaner.process(tone.data(), tone.size());
    int peak = 0;
    for (size_t i = 8000; i < tone.size(); ++i) {
        peak = std::max(peak, std::abs(static_cast<int>(tone[i])));
    }
    CHECK(peak > 4300 && peak < 4900);  // 300 x 15.85, the offset gone
    cleaner.reset();
    std::vector<int16_t> loud(1600);
    for (size_t i = 0; i < loud.size(); ++i) {
        loud[i] = static_cast<int16_t>(i % 16 < 8 ? 20000 : -20000);
    }
    cleaner.process(loud.data(), loud.size());
    CHECK(*std::max_element(loud.begin(), loud.end()) == 32767 && *std::min_element(loud.begin(), loud.end()) == -32768);

    // Names: the time recorded, or a number when the clock was unknown; nothing else passes.
    int64_t epoch = 0;
    CHECK(vc::file_name(1793978193, 7) == "v1793978193.wav" && vc::file_name(0, 7) == "u7.wav");
    CHECK(vc::parse_name("v1793978193.wav", epoch) && epoch == 1793978193);
    CHECK(vc::parse_name("u7.wav", epoch) && epoch == 0);
    for (const char *bad : {"v0.wav", "x12.wav", "v12.mp3", "v.wav", "v12a.wav", "../v12.wav", "v12.wav/..",
                            "v1234567890123.wav", "V12.wav", "v12.WAV", ""}) {
        CHECK(!vc::parse_name(bad, epoch));
    }

    // Newest first, unknown times last; the list as JSON for the phone page.
    std::vector<vc::Note> notes = {voice_note(0, 900, nullptr, false, "u3.wav"), voice_note(100, 1000),
                                   voice_note(300, 2000), voice_note(0, 500, nullptr, false, "u9.wav"),
                                   voice_note(200, 1500, "Buy \"oat\" milk", true)};
    vc::sort_newest_first(notes);
    CHECK(notes[0].name == "v300.wav" && notes[1].name == "v200.wav" && notes[2].name == "v100.wav");
    CHECK(notes[3].name == "u9.wav" && notes[4].name == "u3.wav");
    const std::string json = vc::to_json(notes);
    CHECK(json.rfind("[{\"name\":\"v300.wav\",\"created_at\":300,\"duration_ms\":2000,\"noted\":false},"
                     "{\"name\":\"v200.wav\",\"created_at\":200,\"duration_ms\":1500,\"text\":\"Buy \\\"oat\\\" milk\","
                     "\"noted\":true,\"suggest\":{\"list\":\"Shopping\",\"new\":true,\"items\":[\"\\\"oat\\\" milk\"]}}",
                     0) == 0);
    // With the lists Pip has; once added, the note says where instead.
    CHECK(vc::to_json(notes, {"Groceries"}).find("\"suggest\":{\"list\":\"Groceries\",\"new\":false") !=
          std::string::npos);
    notes[1].added_to = "Groceries";
    CHECK(vc::to_json(notes, {"Groceries"}).find("\"noted\":true,\"added\":\"Groceries\"}") != std::string::npos);
    CHECK(vc::to_json(notes, {"Groceries"}).find("suggest") == std::string::npos);
    CHECK(vc::to_json(std::vector<vc::Note>{}) == "[]");
    CHECK(vc::waiting(notes) == 4);

    // Transcripts beside the notes.
    CHECK(vc::transcript_name("v1793978193.wav") == "v1793978193.json" && vc::transcript_name("u7.wav") == "u7.json");
    vc::Transcript transcript;
    transcript.text = "Add milk, eggs and bread.\nAnd \"tea\" \xE2\x98\x95";
    transcript.noted = true;
    transcript.added_to = "Shopping";
    vc::Transcript back;
    CHECK(vc::from_json(vc::to_json(transcript), back) && back.text == transcript.text && back.noted &&
          back.added_to == "Shopping");
    CHECK(vc::from_json("{\"v\":1,\"text\":\"x\",\"added\":7}", back) == false);
    CHECK(vc::from_json("{\"v\":1,\"text\":\"\"}", back) && back.text.empty() && !back.noted);
    for (const char *bad : {"", "{}", "{\"v\":2,\"text\":\"x\"}", "{\"v\":1,\"text\":7}", "{\"v\":1}",
                            "{\"v\":1,\"text\":\"x\",\"noted\":\"yes\"}", "[1]"}) {
        CHECK(!vc::from_json(bad, back));
    }
    // Overlong text is cut at a character boundary: 7999 bytes, then a 3-byte character.
    transcript.text = std::string(vc::kMaxTextBytes - 1, 'a') + "\xE2\x98\x95" + "tail";
    CHECK(vc::from_json(vc::to_json(transcript), back) && back.text == std::string(vc::kMaxTextBytes - 1, 'a'));

    // A title for Notes from the text's first words.
    CHECK(vc::note_title("Buy milk.", 40) == "Buy milk.");
    CHECK(vc::note_title("", 40) == "Voice note" && vc::note_title("   ", 40) == "Voice note");
    CHECK(vc::note_title("First line\nsecond line", 40) == "First line");
    CHECK(vc::note_title("Add milk, eggs, and bread to the shopping list.", 40) ==
          "Add milk, eggs, and bread to the\xE2\x80\xA6");
    CHECK(vc::note_title(std::string(50, 'x'), 40) == std::string(37, 'x') + "\xE2\x80\xA6");
    const std::string accented = std::string(36, 'x') + "\xC3\xA9\xC3\xA9\xC3\xA9";
    CHECK(vc::note_title(accented, 40) == std::string(36, 'x') + "\xE2\x80\xA6");  // never half an é
    CHECK(vc::note_title(std::string(41, 'x'), 40).size() <= 40);
}

void test_voice_keeping()
{
    namespace v = pip::voice;
    // When a note's text was accepted rides along in its transcript; older files load as 0.
    v::Transcript t;
    t.text = "milk and eggs";
    t.noted = true;
    t.accepted_at = 1795000000;
    v::Transcript back;
    CHECK(v::from_json(v::to_json(t), back) && back.noted && back.accepted_at == 1795000000);
    CHECK(v::from_json("{\"v\":1,\"text\":\"hi\",\"noted\":true}", back) && back.accepted_at == 0);
    CHECK(!v::from_json("{\"v\":1,\"text\":\"hi\",\"accepted_at\":-5}", back));
    CHECK(v::accepted(t) && !v::accepted(v::Transcript{}));

    // The settings: keep Always by default, cycling Always, 30 days, 7 days.
    v::VoiceSettings settings;
    CHECK(settings.keep_days == 0);
    CHECK(v::next_keep_days(0) == 30 && v::next_keep_days(30) == 7 && v::next_keep_days(7) == 0);
    CHECK(v::next_keep_days(12) == 0);
    // Minutes transcribed: counted per month, starting afresh in a new one.
    v::add_usage(settings, 202611, 30);
    v::add_usage(settings, 202611, 45);
    CHECK(v::usage_in(settings, 202611) == 75 && v::usage_in(settings, 202612) == 0);
    v::add_usage(settings, 0, 99);  // no clock: not counted
    CHECK(v::usage_in(settings, 202611) == 75);
    v::add_usage(settings, 202612, 10);
    CHECK(v::usage_in(settings, 202612) == 10 && v::usage_in(settings, 202611) == 0);
    settings.keep_days = 7;
    settings.seq = 4;
    v::VoiceSettings loaded;
    CHECK(v::from_json(v::to_json(settings), loaded) && loaded.keep_days == 7 && loaded.usage_month == 202612 &&
          loaded.usage_seconds == 10 && loaded.seq == 4);
    CHECK(!v::from_json("{\"v\":1,\"seq\":1,\"keep\":3,\"month\":0,\"seconds\":0}", loaded));  // not a choice
    v::VoiceSettings older = settings;
    older.seq = 2;
    older.keep_days = 30;
    CHECK(v::load_newest({v::to_json(older), "", v::to_json(settings)}, loaded) == 2 && loaded.keep_days == 7);
    CHECK(v::load_newest({"", "junk", ""}, loaded) == -1);

    // Which recordings have been kept long enough.
    v::Note note;
    note.has_text = true;
    note.noted = true;
    note.accepted_at = 1795000000;
    const int64_t day = 86400;
    CHECK(!v::expired(note, 0, 1795000000 + 400 * day));      // Always
    CHECK(!v::expired(note, 7, 1795000000 + 7 * day - 1));
    CHECK(v::expired(note, 7, 1795000000 + 7 * day));
    CHECK(!v::expired(note, 30, 1795000000 + 29 * day));
    CHECK(!v::expired(note, 7, 0));                            // no clock
    v::Note waiting = note;
    waiting.noted = false;
    CHECK(!v::expired(waiting, 7, 1795000000 + 400 * day));   // text never used: kept
    waiting.added_to = "Shopping";
    CHECK(v::expired(waiting, 7, 1795000000 + 400 * day));    // items added counts as used
    v::Note unknown = note;
    unknown.accepted_at = 0;
    CHECK(!v::expired(unknown, 7, 1795000000 + 400 * day));   // when isn't known yet: kept
}

void test_shell_voice_page()
{
    namespace ui = pip::ui;
    using pip::gfx::Turn;
    for (bool portrait : {false, true}) {
        pip::state::PetState pet;
        pip::pet::Engine engine(pet);
        pip::focus::Timer timer;
        ui::Shell shell(engine, timer);
        shell.set_wall_clock(1795000000, true);  // 2026-11-18 UTC
        pip::state::ScreenPrefs prefs;
        prefs.portrait = portrait;
        shell.set_screen(prefs);
        pip::voice::VoiceSettings settings;
        pip::voice::add_usage(settings, shell.month_at(0), 12 * 60 + 20);
        shell.set_voice_settings(settings);
        CHECK(shell.month_at(0) == 202611);
        const Turn turn = portrait ? Turn::PortraitClockwise : Turn::Landscape;
        Frame f;
        std::string problem;
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetTabBase + 2, turn), 100);  // Settings
        shell.render(f.canvas);
        CHECK(shell.targets().index_of(ui::kTargetVoicePage) >= 0);
        CHECK(targets_fit(shell.targets(), f.canvas, &problem));
        shell.handle(tap_target(shell, ui::kTargetVoicePage, turn), 200);  // the voice line
        shell.render(f.canvas);
        CHECK(shell.targets().index_of(ui::kTargetKeep7) >= 0 && shell.targets().index_of(ui::kTargetVoicePage) < 0);
        CHECK(targets_fit(shell.targets(), f.canvas, &problem));
        if (!problem.empty()) {
            std::printf("  voice page (%s): %s\n", portrait ? "portrait" : "landscape", problem.c_str());
        }
        CHECK(!shell.take_voice_settings_changed());
        shell.handle(tap_target(shell, ui::kTargetKeep7, turn), 300);
        CHECK(shell.take_voice_settings_changed() && shell.voice_settings().keep_days == 7);
        CHECK(shell.voice_settings().usage_seconds == 740);  // the count rides along untouched
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetKeep7, turn), 400);  // the same choice again: nothing to save
        CHECK(!shell.take_voice_settings_changed());
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetVoicePageBack, turn), 500);
        shell.render(f.canvas);
        CHECK(shell.targets().index_of(ui::kTargetVoicePage) >= 0);  // the overview again
    }
    // No clock: no month to count in.
    pip::state::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    CHECK(shell.month_at(0) == 0);
}

void test_voice_suggest()
{
    namespace vc = pip::voice;
    const std::vector<std::string> lists = {"Shopping", "Hardware store", "Books to read", "Grocery"};
    const auto check = [&](const char *text, const char *list, bool new_list, std::vector<std::string> items) {
        const vc::Suggestion got = vc::suggest(text, lists);
        const bool ok = got.list == list && got.new_list == new_list && got.items == items;
        if (!ok) {
            std::printf("suggest(\"%s\") gave \"%s\"%s:", text, got.list.c_str(), got.new_list ? " (new)" : "");
            for (const std::string &item : got.items) {
                std::printf(" [%s]", item.c_str());
            }
            std::printf("\n");
        }
        CHECK(ok);
    };
    const auto none = [&](const char *text) {
        const vc::Suggestion got = vc::suggest(text, lists);
        if (!got.items.empty()) {
            std::printf("suggest(\"%s\") found %u items for \"%s\"\n", text,
                        static_cast<unsigned>(got.items.size()), got.list.c_str());
        }
        CHECK(got.items.empty());
    };

    // The shapes people say, as Whisper writes them.
    check("Add milk, eggs, and bread to the shopping list.", "Shopping", false, {"milk", "eggs", "bread"});
    check("Add milk, eggs and bread to the shopping list", "Shopping", false, {"milk", "eggs", "bread"});
    check("Put batteries on the hardware store list.", "Hardware store", false, {"batteries"});
    check("Add AA batteries and a hammer to the hardware list.", "Hardware store", false,
          {"AA batteries", "hammer"});
    check("Add to my shopping list: oat milk and coffee.", "Shopping", false, {"oat milk", "coffee"});
    check("Add Cheerios to the shopping list.", "Shopping", false, {"Cheerios"});
    check("Add to the shopping list milk.", "Shopping", false, {"milk"});
    check("Shopping list: Milk, eggs, bread.", "Shopping", false, {"milk", "eggs", "bread"});
    check("Shopping list, milk, eggs.", "Shopping", false, {"milk", "eggs"});
    check("Add milk to shopping.", "Shopping", false, {"milk"});
    check("Add rice to the groceries list.", "Grocery", false, {"rice"});
    check("We need milk and eggs.", "Shopping", false, {"milk", "eggs"});
    check("Buy coffee.", "Shopping", false, {"coffee"});
    check("Pick up the dry cleaning.", "Shopping", false, {"dry cleaning"});
    check("We're out of olive oil.", "Shopping", false, {"olive oil"});
    // Fillers before the request, and more than one sentence for the same list.
    check("Hey Blip, please add tomatoes to the shopping list. Also add basil to the shopping list.", "Shopping", false,
          {"tomatoes", "basil"});
    check("Hey Pip, add tomatoes to the shopping list.", "Shopping", false, {"tomatoes"});  // its old name still works
    check("Okay, add Dune to the books to read list. Thanks.", "Books to read", false, {"Dune"});
    // A list Pip doesn't have yet becomes a new one.
    check("Add tent pegs and a lantern to the camping list.", "Camping", true, {"tent pegs", "lantern"});
    check("Add tea to drink to the things to do list.", "Things to do", true, {"tea to drink"});
    check("Add tea to drink to the shopping list.", "Shopping", false, {"tea to drink"});
    check("Gift ideas list: a scarf, a mug.", "Gift ideas", true, {"scarf", "mug"});
    // Another list in a later sentence stays in the text; repeats count once.
    check("Add milk to the shopping list. Add nails to the hardware store list. Add Milk to the shopping list.",
          "Shopping", false, {"milk"});
    // Numbers keep their dots.
    check("Add 1.5 litres of milk to the shopping list.", "Shopping", false, {"1.5 litres of milk"});

    // Plain notes.
    none("Mic check. 1, 2, 3. Hi there, Blip.");
    none("Call the dentist about moving Tuesday's appointment.");
    none("I need to call the dentist.");
    none("Add a reminder to call mom.");
    none("Put the kettle on.");
    none("I made a list, but I lost it.");
    none("Add milk to the list.");  // which list? Pip has four
    none("");
    none("Add to the shopping list.");  // no items
    none("Add the thing we talked about yesterday at the market near the station to the shopping list.");

    // "the list" when Pip has only one.
    CHECK(vc::suggest("Add milk to the list.", {"Shopping"}).list == "Shopping");
    // Matching names.
    CHECK(vc::match_list("the shopping list", lists) == 0 && vc::match_list("my Shopping", lists) == 0);
    CHECK(vc::match_list("groceries", lists) == 3 && vc::match_list("hardware", lists) == 1);
    CHECK(vc::match_list("books", lists) == 2 && vc::match_list("camping", lists) == -1);
    CHECK(vc::match_list("the list", lists) == -1);
    // At most kMaxSuggestedItems items, each cut to the item limit.
    std::string many = "Shopping list:";
    for (int i = 0; i < 40; ++i) {
        many += " item" + std::to_string(i) + ",";
    }
    CHECK(vc::suggest(many, lists).items.size() == vc::kMaxSuggestedItems);
}

void test_transcription_wire()
{
    namespace pn = pip::net;
    char base[96];
    // Addresses as people type them.
    const struct {
        const char *typed;
        const char *base;
    } good[] = {
        {"http://192.168.1.10:8178", "http://192.168.1.10:8178"},
        {"  192.168.1.10:8178/ ", "http://192.168.1.10:8178"},
        {"HTTP://bridge.local:8178/v1", "http://bridge.local:8178"},
        {"https://bridge.example/v1/", "https://bridge.example"},
        {"http://pip-bridge", "http://pip-bridge"},
        {"", ""},
    };
    for (const auto &entry : good) {
        CHECK(pn::check_service(entry.typed, base, sizeof(base)) == nullptr && std::strcmp(base, entry.base) == 0);
    }
    for (const char *bad : {"ftp://x:21", "http://", "http://:8178", "http://a b:8178", "http://host:0",
                            "http://host:65536", "http://host:80x", "http://host/path", "http://host:8178/v2",
                            "http://user@host", "http://-host", "http://[::1]:8178"}) {
        CHECK(pn::check_service(bad, base, sizeof(base)) != nullptr && base[0] == '\0');
    }
    char tiny[12];
    CHECK(pn::check_service("http://192.168.1.10:8178", tiny, sizeof(tiny)) != nullptr);

    char label[48];
    pn::service_label("http://192.168.1.10:8178", label, sizeof(label));
    CHECK(std::strcmp(label, "192.168.1.10:8178") == 0);
    pn::service_label(pn::kOpenAiBase, label, sizeof(label));
    CHECK(std::strcmp(label, "OpenAI") == 0);
    CHECK(pn::is_openai(pn::kOpenAiBase) && !pn::is_openai("http://192.168.1.10:8178"));
    CHECK(std::strcmp(pn::transcription_model(pn::kOpenAiBase), "gpt-4o-mini-transcribe") == 0);
    CHECK(std::strcmp(pn::transcription_model("http://192.168.1.10:8178"), "whisper-1") == 0);

    // The request around the WAV, byte for byte (the bridge's tests parse the same shape).
    CHECK(pn::multipart_head("b0", "whisper-1", "v1.wav") ==
          "--b0\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nwhisper-1\r\n"
          "--b0\r\nContent-Disposition: form-data; name=\"file\"; filename=\"v1.wav\"\r\n"
          "Content-Type: audio/wav\r\n\r\n");
    CHECK(pn::multipart_tail("b0") == "\r\n--b0--\r\n");

    std::string text;
    CHECK(pn::parse_transcript("{\"text\": \"Mic check. 1, 2, 3.\"}", text) && text == "Mic check. 1, 2, 3.");
    CHECK(pn::parse_transcript("{\"text\":\"\"}", text) && text.empty());
    for (const char *bad : {"", "Mic check", "{\"error\":{\"message\":\"no\"}}", "{\"text\":3}", "[\"text\"]"}) {
        CHECK(!pn::parse_transcript(bad, text));
    }
}

void test_journal_store()
{
    namespace st = pip::state;
    st::Journal journal;
    CHECK(!st::has_event(journal, st::EventKind::Hatched));
    st::add_event(journal, {1793811709, st::EventKind::Hatched, 0, 0});
    st::add_event(journal, {1793974340, st::EventKind::FocusDone, 25, 0});
    st::add_event(journal, {1793975000, st::EventKind::SudokuSolved, 1, 12});
    st::add_event(journal, {0, st::EventKind::VoiceNote, 7, 0});
    CHECK(st::has_event(journal, st::EventKind::Hatched) && journal.events.size() == 4);
    journal.seq = 5;
    st::Journal back;
    CHECK(st::from_json(st::to_json(journal), back));
    CHECK(back.seq == 5 && back.events.size() == 4);
    CHECK(back.events[2].kind == st::EventKind::SudokuSolved && back.events[2].value == 1 && back.events[2].extra == 12);
    CHECK(back.events[3].at == 0 && back.events[3].value == 7);

    // Only the newest kMaxEvents are kept.
    st::Journal full;
    for (int i = 0; i < static_cast<int>(st::Journal::kMaxEvents) + 25; ++i) {
        st::add_event(full, {1000 + i, st::EventKind::NetworksMet, i, 0});
    }
    CHECK(full.events.size() == st::Journal::kMaxEvents && full.events.front().value == 25);
    CHECK(st::from_json(st::to_json(full), back) && back.events.size() == st::Journal::kMaxEvents);

    // Damage is refused; the newest valid copy wins.
    back.seq = 99;
    for (const char *bad : {"{\"v\":2,\"seq\":1,\"e\":[]}", "{\"v\":1,\"seq\":1,\"e\":[[1,9,0,0]]}",
                            "{\"v\":1,\"seq\":1,\"e\":[[1,1,0]]}", "{\"v\":1,\"seq\":1,\"e\":[[-5,1,0,0]]}", "nope"}) {
        CHECK(!st::from_json(bad, back) && back.seq == 99);
    }
    st::Journal older = journal;
    older.seq = 2;
    CHECK(st::load_newest({st::to_json(older), "x", st::to_json(journal)}, back) == 2 && back.seq == 5);
    CHECK(st::load_newest({"", "{}"}, back) == -1);
}

// The everyday screens (2026-12-22): Companion's clock and Continue reading,
// what the Tools tiles say, the Journal's upright rows and the Wi-Fi tool's
// scan line beside its button.
// Pip's name, as typed on a phone (plan §3.17).
void test_pet_name()
{
    namespace st = pip::state;
    CHECK(st::clean_name("  Mochi ") == "Mochi");
    CHECK(st::clean_name("Sir   Beep\tBoop\n") == "Sir Beep Boop");
    CHECK(st::clean_name("Zo\xC3\xAB") == "Zo\xC3\xAB");
    CHECK(st::clean_name("a\x01""b\x7F""c\xC2\x85""d") == "abcd");  // controls, C1 too
    CHECK(st::clean_name("x\xFF\xC3y\xE2\x82") == "xy");             // stray and cut-off bytes
    CHECK(st::clean_name("\xED\xA0\x80\xF4\x90\x80\x80\xE0\x80\x80").empty());  // a surrogate, too high, overlong
    CHECK(st::clean_name(" \n ").empty() && st::clean_name("").empty());
    CHECK(st::clean_name("Bartholomew the Great") == "Bartholomew the");  // 16 characters, no space left at the end
    CHECK(st::clean_name("ABCDEFGHIJKLMNOPQ") == "ABCDEFGHIJKLMNOP");
    std::string wide;  // three-byte letters: the 32 bytes run out first, between letters
    for (int i = 0; i < 16; ++i) {
        wide += "\xE2\x82\xAC";
    }
    CHECK(st::clean_name(wide).size() == 30);
    CHECK(st::can_draw_name("Mochi") && st::can_draw_name("Zo\xC3\xAB") && st::can_draw_name("O\xE2\x80\x99Pip"));
    // A backup edited by hand: a name Pip can't draw becomes Pip, and the rest loads.
    for (const auto &[typed, name] : std::vector<std::pair<std::string, std::string>>{
             {"Mochi", "Mochi"}, {"\xC5\x81ukasz", "Blip"}, {" Mo  chi ", "Mo chi"}, {"\xF0\x9F\x90\xB8", "Blip"}}) {
        st::PetState edited;
        edited.name = typed;
        edited.boots = 41;
        st::PetState loaded;
        CHECK(st::from_json(st::to_json(edited), loaded) && loaded.name == name && loaded.boots == 41);
    }
    CHECK(!st::can_draw_name("\xC5\x81ukasz") && !st::can_draw_name("\xF0\x9F\x90\xB8") && !st::can_draw_name("\n"));
    // What it lets through, every screen font has.
    for (uint32_t code = 0x20; code < 0x100; ++code) {
        if (code >= 0x7F && code < 0xA0) {
            continue;
        }
        const pip::gfx::Glyph *glyph = pip::gfx::find_glyph(pip::gfx::fonts::ui_sans_bold_40, code);
        CHECK(glyph != nullptr && glyph->codepoint == code);
    }
    for (const uint32_t code : {0x2018u, 0x2019u, 0x2013u}) {
        CHECK(pip::gfx::find_glyph(pip::gfx::fonts::ui_sans_20, code)->codepoint == code);
    }

    st::PetState pet;
    pip::pet::Engine engine(pet);
    engine.wake(0, 7);
    engine.take_changed();
    CHECK(!engine.rename("Blip") && !engine.rename("  ") && !engine.rename("\xF0\x9F\x90\xB8") && !engine.take_changed());
    CHECK(engine.rename(" Bean ") && pet.name == "Bean" && engine.take_changed());
    CHECK(std::string(engine.line()) == "Nice to meet you! I'm Bean.");

    // The welcome's step is kept; a Pip from before it has none.
    st::PetState loaded;
    pet.welcome = st::WelcomeStep::Wifi;
    CHECK(st::from_json(st::to_json(pet), loaded) && loaded.welcome == st::WelcomeStep::Wifi && loaded.name == "Bean");
    pet.welcome = st::WelcomeStep::Done;
    const std::string json = st::to_json(pet);
    CHECK(json.find("welcome") == std::string::npos);
    CHECK(st::from_json(json, loaded) && loaded.welcome == st::WelcomeStep::Done);
    const std::string open = json.substr(0, json.size() - 1);
    CHECK(st::from_json(open + ",\"welcome\":9}", loaded) && loaded.welcome == st::WelcomeStep::Done);  // a later version's
    CHECK(!st::from_json(open + ",\"welcome\":\"x\"}", loaded) && !st::from_json(open + ",\"welcome\":-1}", loaded));

    CHECK(pip::net::error_json("Those are on \"Tom's\" \\ list already.") ==
          "{\"error\":\"Those are on \\\"Tom's\\\" \\\\ list already.\"}");
    CHECK(pip::net::html_escape("<b>\"Tom & 'Jerry'\"</b>") ==
          "&lt;b&gt;&quot;Tom &amp; &#39;Jerry&#39;&quot;&lt;/b&gt;");
}

// The welcome a new Pip gives (plan §3.17), by touch, by buttons, both ways up.
void test_welcome()
{
    namespace ui = pip::ui;
    namespace st = pip::state;
    namespace env = pip::env;
    using pip::gfx::Turn;
    using Step = st::WelcomeStep;
    using NetRequest = ui::Shell::NetRequest;
    using Hint = ui::RefreshHint;
    Frame f;
    std::string problem;
    for (const bool portrait : {true, false}) {
        st::PetState pet;
        pet.welcome = Step::Name;
        pip::pet::Engine engine(pet);
        engine.wake(0, 7);
        pip::focus::Timer timer;
        ui::Shell shell(engine, timer);
        st::ScreenPrefs prefs = st::fresh_screen();
        prefs.portrait = portrait;
        shell.set_screen(prefs);
        ui::NetView net;
        net.revision = 1;
        net.ready = true;
        shell.set_net(net);
        uint32_t at = 100;
        Turn turn = Turn::Landscape;
        const auto draw = [&]() {
            turn = shell.render(f.canvas);
            const bool fits = targets_fit(shell.targets(), f.canvas, &problem);
            if (!fits) {
                std::printf("  welcome step %d: %s\n", static_cast<int>(pet.welcome), problem.c_str());
            }
            CHECK(fits);
        };
        const auto tap = [&](int id) {
            shell.handle(tap_target(shell, id, turn), ++at);
            const Hint hint = shell.pending_hint();
            draw();
            return hint;
        };
        const auto has = [&](int id) { return shell.targets().index_of(id) >= 0; };
        const auto net_is = [&](pip::net::Activity activity, pip::net::SetupState setup) {
            ++net.revision;
            net.activity = activity;
            net.setup = setup;
            shell.set_net(net);
            const Hint hint = shell.pending_hint();
            draw();
            return hint;
        };
        draw();
        CHECK(shell.welcoming());
        CHECK((f.canvas.height() > f.canvas.width()) == portrait);
        CHECK(!has(ui::kTargetTabBase) && !has(ui::kTargetBack));  // no tabs, and nothing to go back to
        CHECK(std::string(shell.status().job) == "1 of 4");
        CHECK(shell.ms_until_next_tick(at) > ui::Shell::kBlinkIntervalMs);  // no blinking

        // A name: tapped, and one typed on the phone.
        for (int i = ui::kWelcomeNameCount - 1; i >= 0; --i) {
            CHECK(tap(ui::kTargetWelcomeName + i) == Hint::Small);
            CHECK(pet.name == ui::kWelcomeNames[i]);
        }
        CHECK(tap(ui::kTargetWelcomeName) == Hint::None);  // Pip already
        CHECK(engine.rename("WWWWWWWWWWWWWWWW"));  // the widest name there is still fits
        shell.renamed();
        CHECK(shell.pending_hint() == Hint::Small);
        draw();
        engine.rename("Mochi");

        // Held one way, then the other, then turned around.
        CHECK(tap(ui::kTargetWelcomeNext) == Hint::Page && pet.welcome == Step::Hold);
        CHECK(has(ui::kTargetBack));
        CHECK(tap(portrait ? ui::kTargetWelcomeUpright : ui::kTargetWelcomeSideways) == Hint::None);
        shell.take_screen_changed();
        CHECK(tap(portrait ? ui::kTargetWelcomeSideways : ui::kTargetWelcomeUpright) == Hint::Page);
        CHECK(shell.screen().portrait != portrait && shell.take_screen_changed());
        CHECK((f.canvas.height() > f.canvas.width()) != portrait);
        tap(portrait ? ui::kTargetWelcomeUpright : ui::kTargetWelcomeSideways);
        CHECK(shell.screen().portrait == portrait);
        const Turn before = turn;
        CHECK(tap(ui::kTargetWelcomeTurn) == Hint::Page && turn != before && shell.take_screen_changed());
        tap(ui::kTargetWelcomeTurn);
        CHECK(turn == before);

        // Wi-Fi put off, then back to it: the strip's Back, and Up held.
        CHECK(tap(ui::kTargetWelcomeNext) == Hint::Page && pet.welcome == Step::Wifi);
        tap(ui::kTargetWelcomeNext);  // Later
        CHECK(pet.welcome == Step::Buttons && shell.take_net_request() == NetRequest::None);
        tap(ui::kTargetBack);
        CHECK(pet.welcome == Step::Wifi);
        shell.handle(hold(pip::input::Button::Up), ++at);
        draw();
        CHECK(pet.welcome == Step::Hold);
        tap(ui::kTargetWelcomeNext);

        // Storage that didn't open offers no setup.
        net.ready = false;
        net_is(pip::net::Activity::Off, pip::net::SetupState::Waiting);
        CHECK(!has(ui::kTargetWelcomeWifi) && has(ui::kTargetWelcomeNext));
        net.ready = true;
        net_is(pip::net::Activity::Off, pip::net::SetupState::Waiting);

        // Refused for a low battery, then the hotspot.
        tap(ui::kTargetWelcomeWifi);
        CHECK(shell.take_net_request() == NetRequest::StartSetup);
        CHECK(tap(ui::kTargetWelcomeWifi) == Hint::None && shell.take_net_request() == NetRequest::None);  // under way
        shell.radio_refused(at);
        draw();
        CHECK(std::string(shell.status().job) == "Charge me first");
        at += ui::Shell::kNoticeMs + 1;
        shell.tick(at);
        draw();
        tap(ui::kTargetWelcomeWifi);
        CHECK(shell.take_net_request() == NetRequest::StartSetup);
        std::snprintf(net.hotspot, sizeof(net.hotspot), "Blip-wmwm");
        std::snprintf(net.passphrase, sizeof(net.passphrase), "wmwm-wmwm-wmwm");
        std::snprintf(net.pin, sizeof(net.pin), "888888");
        CHECK(net_is(pip::net::Activity::Setup, pip::net::SetupState::Waiting) == Hint::Page);
        CHECK(!has(ui::kTargetWelcomeWifi) && !has(ui::kTargetSetupCancel) && has(ui::kTargetWelcomeNext));
        CHECK(!ui::welcome_online(net));
        // Online, but the town wasn't found: the page takes another try, and Next moves on.
        net.wifi_saved = true;
        std::snprintf(net.networks[0], sizeof(net.networks[0]), "Willow Lane");
        std::snprintf(net.setup_line, sizeof(net.setup_line), "Online, but the town didn't work. See the page.");
        CHECK(net_is(pip::net::Activity::Setup, pip::net::SetupState::Partly) == Hint::Page);
        CHECK(!ui::welcome_online(net));
        // Then everything: what Pip has now, with the hotspot still closing.
        std::snprintf(net.zone_rule, sizeof(net.zone_rule), "STD+5DST+4,M3.2.0/2,M11.1.0/2");
        std::snprintf(net.place, sizeof(net.place), "Llanfairpwllgwyngyllgogerychwyrndrobwll, Wales, United Kingdom");
        CHECK(net_is(pip::net::Activity::Setup, pip::net::SetupState::Done) == Hint::Page);
        CHECK(ui::welcome_online(net) && !has(ui::kTargetWelcomeWifi));
        const auto no_clock = f.bytes;
        shell.set_wall_clock(1793913000, true);
        CHECK(shell.pending_hint() == Hint::Small);
        draw();
        CHECK(f.bytes != no_clock);
        env::Weather weather;
        CHECK(env::parse_forecast(kForecastBerlin, env::Units::Celsius, 1793913000, weather));
        shell.set_weather(weather);
        CHECK(shell.pending_hint() == Hint::Small);
        draw();
        CHECK(net_is(pip::net::Activity::Off, pip::net::SetupState::Done) == Hint::Page);
        CHECK(has(ui::kTargetWelcomeWifi));  // Set up again
        tap(ui::kTargetWelcomeNext);
        CHECK(pet.welcome == Step::Buttons && shell.take_net_request() == NetRequest::None);
        CHECK(shell.pending_hint() == Hint::None);

        // Mid-hotspot, Later closes it.
        tap(ui::kTargetBack);
        net_is(pip::net::Activity::Setup, pip::net::SetupState::Waiting);
        tap(ui::kTargetWelcomeNext);
        CHECK(pet.welcome == Step::Buttons && shell.take_net_request() == NetRequest::StopSetup);
        net_is(pip::net::Activity::Off, pip::net::SetupState::Waiting);

        // Buttons alone: OK points out the way on, then takes it. No swipe or
        // stray hold leaves the welcome, and both buttons still sleep.
        for (const auto kind : {pip::input::Kind::SwipeLeft, pip::input::Kind::SwipeRight, pip::input::Kind::LongTouch}) {
            Event event;
            event.kind = kind;
            event.x = 300;
            event.y = 200;
            shell.handle(event, ++at);
            CHECK(shell.welcoming() && shell.pending_hint() == Hint::None);
        }
        Event both;
        both.kind = pip::input::Kind::ButtonsBoth;
        shell.handle(both, ++at);
        CHECK(shell.take_sleep_request() && pet.welcome == Step::Buttons);
        shell.handle(click(pip::input::Button::Ok), ++at);
        CHECK(shell.focused_target() == ui::kTargetWelcomeNext && shell.welcoming());
        draw();
        shell.handle(click(pip::input::Button::Ok), ++at);
        CHECK(!shell.welcoming() && shell.tab() == ui::Tab::Companion);
        draw();
        CHECK(has(ui::kTargetTabBase) && std::string(shell.speech()).find("happy") != std::string::npos);

        // About shows it again: skipped at once, or ended by trying the talk button.
        tap(ui::kTargetTabBase + 2);
        tap(ui::kTargetAboutPage);
        tap(ui::kTargetWelcomeAgain);
        CHECK(pet.welcome == Step::Name);
        tap(ui::kTargetWelcomeSkip);
        CHECK(!shell.welcoming() && shell.tab() == ui::Tab::Companion);
        engine.set_welcome(Step::Name);
        shell.handle(hold(pip::input::Button::Ok), ++at);
        CHECK(shell.welcoming() && shell.take_voice_request() == ui::Shell::VoiceRequest::None);
        engine.set_welcome(Step::Buttons);
        draw();
        shell.handle(hold(pip::input::Button::Ok), ++at);
        CHECK(!shell.welcoming() && shell.take_voice_request() == ui::Shell::VoiceRequest::Start);

        // No tune over the welcome, even on a holiday; it plays afterwards.
        engine.set_welcome(Step::Name);
        shell.voice_stopped(false, "", ++at);
        shell.set_wall_clock(st::to_epoch({2026, 12, 25, 17, 0, 0}) - at / 1000, true);
        shell.tick(at += 10000);
        CHECK(shell.take_chime() == ui::Shell::Chime::None);
        engine.set_welcome(Step::Done);
        shell.tick(++at);
        CHECK(shell.take_chime() == ui::Shell::Chime::Holiday);
    }
}

void test_everyday_screens()
{
    namespace ui = pip::ui;
    namespace st = pip::state;
    namespace notes = pip::notes;
    namespace fonts = pip::gfx::fonts;
    using pip::gfx::Turn;
    using Request = ui::ReaderScreen::Request;
    Frame f;
    std::string problem;
    st::PetState pet;
    pet.networks_met = 142;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    st::ScreenPrefs prefs;
    const int64_t now = st::to_epoch({2026, 11, 11, 19, 5, 0});  // a plain Wednesday, 2:05 pm in New York
    const auto text = [&shell](int tool) { return std::string(shell.tool_status().line[tool]); };

    // The clock shows under Pip only with a time zone known, as asleep.
    const auto page = [&]() {
        shell.render(f.canvas);
        return f.bytes;
    };
    const auto no_clock = page();
    shell.set_wall_clock(now, true);
    shell.tick(0);
    CHECK(page() == no_clock);
    ui::NetView net;
    net.revision = 1;
    net.ready = true;
    net.twelve_hour = true;
    net.fahrenheit = true;
    std::snprintf(net.zone_name, sizeof(net.zone_name), "America/New_York");
    std::snprintf(net.zone_rule, sizeof(net.zone_rule), "STD+5DST+4,M3.2.0/2,M11.1.0/2");
    shell.set_net(net);
    const auto clock = page();
    CHECK(clock != no_clock);
    shell.tick(60 * 1000);
    shell.tick(61 * 1000);  // any blink is over
    CHECK(page() != clock);  // a minute later

    // No Reader, or no book: no button. A book: the button, on every layout.
    shell.set_last_book("Moby Dick; Or, The Whale", 34);
    shell.render(f.canvas);
    CHECK(shell.targets().index_of(ui::kTargetContinue) < 0);
    shell.attach_reader();
    for (const bool portrait : {false, true}) {
        prefs.portrait = portrait;
        shell.set_screen(prefs);
        for (const char *title : {"", "Moby Dick; Or, The Whale", "A title that goes on for a good deal longer than any button"}) {
            shell.set_last_book(title, 34);
            CHECK(shell.pending_hint() != ui::RefreshHint::None);
            shell.render(f.canvas);
            CHECK(shell.targets().index_of(ui::kTargetContinue) >= 0);
            CHECK(targets_fit(shell.targets(), f.canvas, &problem));
            shell.set_last_book(title, 34);  // nothing new: no refresh
            CHECK(shell.pending_hint() == ui::RefreshHint::None);
        }
        for (const int percent : {-1, 99, 100}) {  // none, or finished
            shell.set_last_book("Moby Dick; Or, The Whale", percent);
            shell.render(f.canvas);
            CHECK(shell.targets().index_of(ui::kTargetContinue) < 0);
            CHECK(targets_fit(shell.targets(), f.canvas, &problem));
        }
        shell.set_last_book("Moby Dick; Or, The Whale", 0);
        shell.render(f.canvas);
        CHECK(shell.targets().index_of(ui::kTargetContinue) >= 0);  // just begun
    }
    CHECK(problem.empty());
    if (!problem.empty()) {
        std::printf("  %s\n", problem.c_str());
    }

    // Tapping it opens the Reader and asks for the book, once.
    shell.handle(tap_target(shell, ui::kTargetContinue, Turn::PortraitClockwise), 62000);
    CHECK(shell.tool() == ui::Shell::Tool::Reader && shell.take_reader_request() == Request::Resume);
    CHECK(shell.take_reader_request() == Request::None);
    // The tile still opens the library.
    shell.reader()->failed("");
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetTabBase + 1, Turn::PortraitClockwise), 62010);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolReader, Turn::PortraitClockwise), 62020);
    CHECK(shell.take_reader_request() == Request::Library);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetTabBase + 1, Turn::PortraitClockwise), 62030);

    // The tiles, bare: tools not attached aren't ready.
    shell.set_last_book("", -1);
    shell.render(f.canvas);
    CHECK(!shell.tool_status().ready[ui::kToolNotes] && !shell.tool_status().ready[ui::kToolSudoku]);
    CHECK(text(ui::kToolReader) == "No book yet" && text(ui::kToolFocus) == "25 minutes");
    CHECK(text(ui::kToolEnvironment) == "Air and weather" && text(ui::kToolJournal) == "Nothing yet");
    CHECK(text(ui::kToolWifi) == "142 networks met" && text(ui::kToolNearby) == "Nobody yet");

    // And with everything there.
    notes::Book book;
    const auto add = [&book](notes::Op op, const char *title) {
        notes::Edit edit;
        edit.op = op;
        edit.title = title;
        CHECK(notes::apply(book, edit, 0));
    };
    shell.attach_notes(book);
    shell.render(f.canvas);
    CHECK(text(ui::kToolNotes) == "Nothing yet");
    add(notes::Op::AddList, "Shopping");
    shell.notes_updated();
    shell.render(f.canvas);
    CHECK(text(ui::kToolNotes) == "1 list");
    add(notes::Op::AddNote, "Weekend");
    add(notes::Op::AddNote, "Ideas");
    shell.render(f.canvas);
    CHECK(text(ui::kToolNotes) == "1 list, 2 notes");
    pip::sudoku::Game puzzle;
    shell.attach_sudoku(puzzle);
    st::LifeGame life;
    shell.attach_life(life);
    shell.attach_images();
    st::Journal journal;
    st::add_event(journal, {now - 3 * 24 * 3600, st::EventKind::Hatched, 0, 0});
    shell.attach_journal(journal);
    pip::env::Indoor indoor;
    indoor.valid = true;
    indoor.celsius = 20.1f;
    indoor.humidity = 40;
    shell.set_indoor(indoor);
    shell.render(f.canvas);
    CHECK(text(ui::kToolSudoku) == "Pick a puzzle" && text(ui::kToolLife) == "2 to 4 players");
    CHECK(text(ui::kToolImages) == "Asleep: Blip" && text(ui::kToolEnvironment) == "68° inside");
    CHECK(text(ui::kToolJournal) == "1 entry");
    st::add_event(journal, {now - 14 * 3600, st::EventKind::FocusDone, 25, 0});  // 12:05 am in New York
    st::add_event(journal, {now - 15 * 3600, st::EventKind::FocusDone, 25, 0});  // and 11:05 pm the day before
    pip::sudoku::start(puzzle, pip::sudoku::Level::Medium);
    st::new_life_game(life, 2, 20);
    st::change_life(life, 1, -6);
    timer.start_work(now + 61);
    shell.tick(62040);
    shell.set_last_book("Moby Dick; Or, The Whale", 34);
    shell.render(f.canvas);
    CHECK(text(ui::kToolJournal) == "1 today" && text(ui::kToolLife) == "20 / 14" && text(ui::kToolReader) == "34% read");
    CHECK(text(ui::kToolFocus) == "25 min left");
    int empty = 0;
    for (int cell = 0; cell < pip::sudoku::kCells; ++cell) {
        empty += pip::sudoku::digit_at(puzzle, cell) == 0 ? 1 : 0;
    }
    CHECK(empty > 0 && text(ui::kToolSudoku) == "Medium, " + std::to_string(empty) + " to go");
    // Nothing on a tile is cut, either way up, with big numbers too.
    st::new_life_game(life, 4, 40);
    st::change_life(life, 2, -19);
    pip::social::Encounters met;
    for (int i = 0; i < 64; ++i) {
        met.note(pip::social::PeerKind::Pip, 100 + i, "", -60, now);
    }
    shell.attach_social(met);
    shell.set_social(1, true, false, 0);
    prefs.sleep = st::SleepShow::Picture;
    for (const bool portrait : {false, true}) {
        prefs.portrait = portrait;
        shell.set_screen(prefs);
        shell.render(f.canvas);
        CHECK(targets_fit(shell.targets(), f.canvas, &problem));
        for (int i = 0; i < ui::kToolCount; ++i) {
            const int at = shell.targets().index_of(ui::kTargetToolBase + i);
            CHECK(at >= 0);
            const int width = pip::gfx::text_width(fonts::ui_sans_20, text(i).c_str());
            CHECK(width > 0 && width <= shell.targets().at(at).rect.w - 16);
            if (width > shell.targets().at(at).rect.w - 16) {
                std::printf("  tile %d is cut: %s\n", i, text(i).c_str());
            }
        }
        CHECK(text(ui::kToolLife) == "40/40/21/40" && text(ui::kToolNearby) == "Visible, 64 met");
        CHECK(text(ui::kToolWifi) == (portrait ? "142 networks met" : "142 met"));
    }

    // The Journal upright: every row in the short wording, none cut (324 px
    // beside the widest time).
    const st::Event events[] = {
        {now, st::EventKind::Hatched, 0, 0},       {now, st::EventKind::FocusDone, 120, 0},
        {now, st::EventKind::SudokuSolved, 1, 112}, {now, st::EventKind::NetworksMet, 188, 0},
        {now, st::EventKind::VoiceNote, 59, 0},    {now, st::EventKind::VoiceNote, 120, 0},
        {now, st::EventKind::MetPip, 12, 0},       {now, st::EventKind::MetPwnagotchi, 12, 0},
    };
    for (const st::Event &event : events) {
        char line[96];
        ui::describe_event(event, line, sizeof(line), true);
        CHECK(pip::gfx::text_width(fonts::ui_sans_20, line) <= 324);
    }
    CHECK(pip::gfx::text_width(fonts::ui_sans_20, "12:56 am") <= 132 - 24 - 8);
    char line[96];
    ui::describe_event({0, st::EventKind::SudokuSolved, 1, 12}, line, sizeof(line), true);
    CHECK(std::strcmp(line, "Medium Sudoku in 12 min.") == 0);
    ui::describe_event({0, st::EventKind::VoiceNote, 83, 0}, line, sizeof(line), true);
    CHECK(std::strcmp(line, "Voice note, 1:23.") == 0);

    // The scan's result keeps clear of Scan again: inside the button's box
    // there's only the button.
    pip::net::Survey survey;
    survey.revision = 1;
    survey.ok = true;
    survey.found = 188;
    survey.count = 0;
    shell.set_survey(survey, nullptr, 112, now - 999 * 60, 62050);
    prefs.portrait = true;
    shell.set_screen(prefs);
    shell.render(f.canvas);
    shell.handle(tap_target(shell, ui::kTargetToolBase + ui::kToolWifi, Turn::PortraitClockwise), 62060);
    shell.render(f.canvas);
    const int scan = shell.targets().index_of(ui::kTargetWifiScan);
    CHECK(scan >= 0);
    if (scan >= 0) {
        const pip::gfx::Rect target = shell.targets().at(scan).rect;
        const pip::gfx::Rect box = {target.x + 4, target.y + 6, target.w - 8, target.h - 12};
        Frame alone;
        Canvas button(480, 800, alone.bytes.data());
        button.clear(Gray::White);
        ui::draw_button(button, box, "Scan again", true);
        bool same = true;
        for (int y = target.y; y < target.bottom(); ++y) {
            for (int x = target.x; x < target.right(); ++x) {
                same = same && f.canvas.pixel(x, y) == button.pixel(x, y);
            }
        }
        CHECK(same);
    }
}

// Settings' Sound and sleep: silence, and how long Pip stays awake.
void test_sound_and_sleep()
{
    namespace ui = pip::ui;
    namespace st = pip::state;
    using Chime = ui::Shell::Chime;
    using pip::gfx::Turn;

    // screen.json: both optional, so older files keep sound and 3 minutes.
    st::ScreenPrefs prefs;
    CHECK(prefs.sound && prefs.sleep_minutes == 3 && st::fresh_screen().sound);
    st::ScreenPrefs read;
    read.sound = false;
    read.sleep_minutes = 10;
    CHECK(st::from_json(R"({"v":2,"seq":4,"portrait":true,"turned":false,"sleep":"pip","picture":""})", read));
    CHECK(read.sound && read.sleep_minutes == 3);
    for (const int minutes : st::kSleepMinutes) {
        prefs.sound = !prefs.sound;
        prefs.sleep_minutes = minutes;
        CHECK(st::from_json(st::to_json(prefs), read));
        CHECK(read.sound == prefs.sound && read.sleep_minutes == minutes);
    }
    for (const char *odd : {"0", "2", "-1", "1e9", "\"10\"", "null"}) {  // never a length Settings doesn't offer
        const std::string json = std::string(R"({"v":2,"seq":4,"portrait":true,"turned":false,"sleep":"pip","picture":"",)") +
                                 "\"sleep_after\":" + odd + "}";
        CHECK(st::from_json(json, read) && read.sleep_minutes == 3);
    }

    Frame f;
    std::string problem;
    st::PetState pet;
    pip::pet::Engine engine(pet);
    pip::focus::Timer timer;
    ui::Shell shell(engine, timer);
    const int64_t halloween = st::to_epoch({2026, 10, 31, 12, 0, 0});
    shell.set_wall_clock(halloween, true);
    for (const bool portrait : {false, true}) {
        const Turn turn = portrait ? Turn::PortraitClockwise : Turn::Landscape;
        st::ScreenPrefs start;
        start.portrait = portrait;
        shell.set_screen(start);
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetTabBase + 2, turn), 10);
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetSoundPage, turn), 20);
        CHECK(shell.settings_page() == ui::SettingsPage::Sound);
        shell.render(f.canvas);
        CHECK(targets_fit(shell.targets(), f.canvas, &problem));
        shell.handle(tap_target(shell, ui::kTargetSleepAfter + 1, turn), 30);  // already 3 minutes
        CHECK(!shell.take_screen_changed());
        shell.handle(tap_target(shell, ui::kTargetSleepAfter + 2, turn), 40);
        CHECK(shell.take_screen_changed() && shell.screen().sleep_minutes == 10);
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetSleepAfter, turn), 50);
        CHECK(shell.take_screen_changed() && shell.screen().sleep_minutes == 1);
        shell.render(f.canvas);
        shell.handle(tap_target(shell, ui::kTargetSound, turn), 60);
        CHECK(shell.take_screen_changed() && !shell.screen().sound);
        shell.render(f.canvas);
        CHECK(targets_fit(shell.targets(), f.canvas, &problem));
        shell.handle(tap_target(shell, ui::kTargetSoundBack, turn), 70);
        CHECK(shell.settings_page() == ui::SettingsPage::List);
    }
    CHECK(problem.empty());

    // Silent: a focus session ends without a chime, and Halloween's tune waits.
    shell.tick(100);
    CHECK(shell.take_chime() == Chime::None && pet.tune_day == 0);
    timer.start_work(halloween);
    shell.set_wall_clock(halloween + 25 * 60, true);
    shell.tick(200);
    CHECK(timer.phase() == pip::focus::Phase::Done && shell.take_chime() == Chime::None);
    // Sound back on: nothing late from the session, then the day's tune.
    st::ScreenPrefs loud = shell.screen();
    loud.sound = true;
    shell.set_screen(loud);
    CHECK(shell.take_chime() == Chime::None);
    shell.tick(300);
    CHECK(shell.take_chime() == Chime::Holiday && pet.tune_day == 20261031);
}

int main()
{
    test_pixels_and_clipping();
    test_shapes();
    test_frame_conversion();
    test_conversion_matches_reference();
    test_turned_packing();
    test_refresh_policy();
    test_utf8_and_fonts();
    test_wrapping();
    test_button_tracker();
    test_button_pad();
    test_touch_tracker();
    test_multi_touch();
    test_touch_mapping();
    test_shell();
    test_pet_state_json();
    test_shell_counts_tickles();
    test_clock();
    test_pet_state_migration();
    test_pet_engine();
    test_focus_timer();
    test_focus_after_flat_battery();
    test_setup_window();
    test_setup_units();
    test_pin_guard();
    test_large_notes();
    test_shell_focus_flow();
    test_pwnagotchi_reference_frame();
    test_pwnagotchi_stock_advert();
    test_pwnagotchi_chunks_and_text();
    test_pwnagotchi_rejects();
    test_pwnagotchi_pwngrid_frame();
    test_pwn_identity_id();
    test_dns_reply();
    test_setup_form();
    test_shell_settings();
    test_settings_pages();
    test_fresh_screen();
    test_phone_page_routes();
    test_notes_text();
    test_notes_edits();
    test_notes_json();
    test_notes_parse_edit();
    test_notes_pin();
    test_glance();
    test_shell_notes();
    test_shell_pin();
    test_glance_sleep_screen();
    test_weather();
    test_shell_environment();
    test_zone();
    test_history();
    test_shell_local_time();
    test_sudoku_solver();
    test_sudoku_game();
    test_shell_sudoku();
    test_backup();
    test_survey_helpers();
    test_shell_wifi();
    test_listen_tally();
    test_stage1_payload();
    test_encounters();
    test_shell_networks_met();
    test_hop_order();
    test_target_ids();
    test_outfit_dates();
    test_occasion_extras();
    test_shell_ok_home();
    test_shell_outfits();
    test_battery_level();
    test_shell_power();
    test_shell_nearby();
    test_pcap();
    test_shell_listen();
    test_wifi_qr();
    test_voice();
    test_voice_suggest();
    test_voice_keeping();
    test_shell_voice_page();
    test_transcription_wire();
    test_shell_voice();
    test_shell_life();
    test_journal_store();
    test_life_game();
    test_rotate_180();
    test_journal_timeline();
    test_shell_orientation();
    test_portrait_tools();
    test_everyday_screens();
    test_sound_and_sleep();
    test_pet_name();
    test_welcome();
    test_images_tool();
    test_picture_turns();
    test_gray_images();
    test_book_sleep();
    test_shell_journal();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
