#include "pip/ui/welcome.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "pip/gfx/fonts.h"
#include "pip/ui/chrome.h"
#include "pip/ui/settings.h"

namespace pip::ui {
namespace {

using gfx::Canvas;
using gfx::Gray;
using gfx::Rect;
namespace fonts = gfx::fonts;

constexpr int kButtonHeight = 60;

// The edges, and the two buttons along the bottom: the way on is on the right.
struct Layout {
    explicit Layout(const Canvas &canvas)
        : portrait(is_portrait(canvas)), left(portrait ? 32 : 48), right(canvas.width() - left), bottom(canvas.height())
    {
    }
    int width() const { return right - left; }
    Rect button(int slot) const
    {
        constexpr int kGap = 16;
        const int w = portrait ? (width() - kGap) / 2 : 220;
        const int from = portrait ? left : right - 2 * w - kGap;
        return {from + slot * (w + kGap), bottom - 28 - kButtonHeight, w, kButtonHeight};
    }

    bool portrait;
    int left;
    int right;
    int bottom;
};

void add_button(Canvas &canvas, HitList &targets, int id, const Rect &box, const char *label, bool filled)
{
    draw_button(canvas, box, label, filled);
    targets.add(id, {box.x - 6, box.y - 10, box.w + 12, box.h + 20});
}

void draw_name(Canvas &canvas, const WelcomeView &view, HitList &targets)
{
    const Layout at(canvas);
    // Pip, then its words and the names: below it upright, beside it sideways.
    const int pip_x = at.portrait ? canvas.width() / 2 : 196;
    const int pip_y = at.portrait ? kStatusHeight + 166 : kStatusHeight + 210;
    draw_pip(canvas, pip_x, pip_y, view.face);
    const int x = at.portrait ? at.left : 388;
    const int width = at.right - x;
    int y = at.portrait ? 404 : 108;
    const std::string hello = std::string("Hi! I'm ") + view.pet_name + ".";
    canvas.draw_text(x, y, fit_text(hello, fonts::ui_sans_bold_40, width).c_str(), fonts::ui_sans_bold_40, Gray::Black);
    y += 40;
    canvas.draw_wrapped(x, y, width, 2,
                        view.fresh ? "I just hatched. What would you like to call me?" : "What would you like to call me?",
                        fonts::ui_sans_26, Gray::Black);
    constexpr int kColumns = 3;
    constexpr int kGap = 12;
    const int cell_w = (width - (kColumns - 1) * kGap) / kColumns;
    const int cell_h = at.portrait ? 56 : 52;
    const int rows_y = y + (at.portrait ? 56 : 54);
    for (int i = 0; i < kWelcomeNameCount; ++i) {
        const Rect box = {x + (i % kColumns) * (cell_w + kGap), rows_y + (i / kColumns) * (cell_h + 20), cell_w, cell_h};
        add_button(canvas, targets, kTargetWelcomeName + i, box, kWelcomeNames[i],
                   std::strcmp(kWelcomeNames[i], view.pet_name) == 0);
    }
    canvas.draw_wrapped(x, rows_y + 2 * cell_h + 20 + 36, width, 2, "Or type one on your phone later.",
                        fonts::ui_sans_20, Gray::Black);
    add_button(canvas, targets, kTargetWelcomeSkip, at.button(0), "Skip all this", false);
    add_button(canvas, targets, kTargetWelcomeNext, at.button(1), "Next", true);
}

// A little Sticky held upright or sideways, Pip's face on its screen.
void draw_held(Canvas &canvas, int cx, int cy, int length, bool upright)
{
    const int across = length * 5 / 8;
    const int w = upright ? across : length;
    const int h = upright ? length : across;
    canvas.stroke_round_rect({cx - w / 2, cy - h / 2, w, h}, 12, 4, Gray::Black);
    canvas.stroke_round_rect({cx - w / 2 + 11, cy - h / 2 + 11, w - 22, h - 22}, 5, 2, Gray::Black);
    canvas.fill_circle(cx - 14, cy - 5, 5, Gray::Black);
    canvas.fill_circle(cx + 14, cy - 5, 5, Gray::Black);
    canvas.quad_curve({cx - 9, cy + 9}, {cx, cy + 18}, {cx + 9, cy + 9}, 3, Gray::Black);
}

void draw_hold(Canvas &canvas, const WelcomeView &view, HitList &targets)
{
    const Layout at(canvas);
    int y = at.portrait ? 124 : 104;
    canvas.draw_text(at.left, y, "Which way up?", fonts::ui_sans_bold_40, Gray::Black);
    y += 42;
    y += fonts::ui_sans_26.line_height * canvas.draw_wrapped(at.left, y, at.width(), 2,
                                                            "Tap one and I'll turn.", fonts::ui_sans_26,
                                                            Gray::Black);
    constexpr int kGap = 16;
    const int card_w = at.portrait ? (at.width() - kGap) / 2 : 212;
    const int card_h = at.portrait ? 260 : 196;
    const int card_y = at.portrait ? y + 12 : y - 14;
    for (int i = 0; i < 2; ++i) {
        const bool upright = i == 0;
        const Rect card = {at.left + i * (card_w + kGap), card_y, card_w, card_h};
        const bool chosen = upright == view.portrait;
        canvas.stroke_round_rect(card, 16, chosen ? 6 : 2, Gray::Black);
        draw_held(canvas, card.x + card.w / 2, card.y + (at.portrait ? 104 : 76), at.portrait ? 134 : 116, upright);
        const int text_y = card.bottom() - (at.portrait ? 26 : 22);
        const char *label = upright ? "Upright" : "Sideways";
        if (chosen) {
            const int text_w = gfx::text_width(fonts::ui_sans_bold_22, label);
            canvas.fill_round_rect({card.x + (card.w - text_w) / 2 - 16, text_y - 25, text_w + 32, 34}, 17, Gray::Black);
        }
        draw_text_centered(canvas, card, text_y, label, fonts::ui_sans_bold_22, chosen ? Gray::White : Gray::Black);
        targets.add(upright ? kTargetWelcomeUpright : kTargetWelcomeSideways, card);
    }
    const char *flip = "Am I upside down?";
    if (at.portrait) {
        const Rect turn = {at.left, card_y + card_h + 72, at.width(), kButtonHeight};
        canvas.draw_text(at.left, turn.y - 20, flip, fonts::ui_sans_26, Gray::Black);
        add_button(canvas, targets, kTargetWelcomeTurn, turn, "Turn around", false);
    } else {
        const int x = at.left + 2 * (card_w + kGap) + 8;
        const Rect turn = {x, card_y + 72, at.right - x, kButtonHeight};
        canvas.draw_text(x, turn.y - 24, flip, fonts::ui_sans_26, Gray::Black);
        add_button(canvas, targets, kTargetWelcomeTurn, turn, "Turn around", false);
    }
    add_button(canvas, targets, kTargetWelcomeNext, at.button(1), "Next", true);
}

// Pip above the buttons, upright, when the words leave it room.
void draw_company(Canvas &canvas, const Layout &at, int text_bottom, Expression face)
{
    const int cy = at.button(0).y - 24 - 112;
    if (at.portrait && text_bottom < cy - 164) {
        draw_pip(canvas, canvas.width() / 2, cy, face);
    }
}

// One line of what setup left Pip with: a bold label and its value.
int draw_fact(Canvas &canvas, const Layout &at, int y, const char *label, const char *value)
{
    const int label_w = 122;
    canvas.draw_text(at.left, y, label, fonts::ui_sans_bold_22, Gray::Black);
    const int lines = canvas.draw_wrapped(at.left + label_w, y, at.width() - label_w, 2, value, fonts::ui_sans_26,
                                          Gray::Black);
    return y + (lines > 1 ? lines : 1) * fonts::ui_sans_26.line_height + 18;
}

void draw_wifi(Canvas &canvas, const WelcomeView &view, HitList &targets)
{
    const net::Status &net = *view.net;
    const Layout at(canvas);
    if (net.activity == net::Activity::Setup && net.setup != net::SetupState::Done) {
        // The hotspot's name, code and PIN, as Settings shows them.
        draw_setup_content(canvas, net, targets, kTargetWelcomeNext,
                           net.setup == net::SetupState::Partly ? "Next" : "Later");
        return;
    }
    int y = at.portrait ? 124 : 108;
    if (welcome_online(net)) {
        canvas.draw_text(at.left, y, "I'm online!", fonts::ui_sans_bold_40, Gray::Black);
        y += 60;
        int saved = 0;
        for (const auto &name : net.networks) {
            saved += name[0] != '\0' ? 1 : 0;
        }
        char networks[40];
        std::snprintf(networks, sizeof(networks), saved == 1 ? "%d network saved" : "%d networks saved", saved);
        y = draw_fact(canvas, at, y, "Wi-Fi", networks);
        y = draw_fact(canvas, at, y, "Clock", view.clock[0] != '\0' ? view.clock : "not set yet");
        std::string weather = "no town yet";
        if (net.place[0] != '\0') {
            // "Springfield, Illinois, United States": enough to see it's the
            // right one, without the country.
            weather = net.place;
            const size_t last = weather.rfind(", ");
            if (last != std::string::npos && weather.find(", ") != last) {
                weather.resize(last);
            }
            if (view.weather[0] != '\0') {
                weather = std::string(view.weather) + " in " + weather;
            }
        }
        y = draw_fact(canvas, at, y, "Weather", weather.c_str());
        if (net.place[0] == '\0' || view.clock[0] == '\0') {
            y += fonts::ui_sans_20.line_height *
                 canvas.draw_wrapped(at.left, y + 4, at.width(), 3,
                                "Set the rest any time from your phone: Settings, then Phone page.", fonts::ui_sans_20,
                                Gray::Black);
        } else if (view.weather[0] != '\0') {
            y += fonts::ui_sans_20.line_height *
                 canvas.draw_wrapped(at.left, y + 4, at.width(), 2, "Weather: Open-Meteo.com, CC BY 4.0.",
                                fonts::ui_sans_20, Gray::Black);
        }
        draw_company(canvas, at, y - 12, Expression::Happy);
        if (net.activity != net::Activity::Setup) {
            add_button(canvas, targets, kTargetWelcomeWifi, at.button(0),
                       view.starting_setup ? "Starting..." : "Set up again", false);
        }
        add_button(canvas, targets, kTargetWelcomeNext, at.button(1), "Next", true);
        return;
    }
    canvas.draw_text(at.left, y, "Let's get online", fonts::ui_sans_bold_40, Gray::Black);
    y += 48;
    if (!net.ready) {
        canvas.draw_wrapped(at.left, y, at.width(), 4,
                            "My safe place for Wi-Fi details didn't open, so this has to wait. Everything else works.",
                            fonts::ui_sans_26, Gray::Black);
        add_button(canvas, targets, kTargetWelcomeNext, at.button(1), "Next", true);
        return;
    }
    const char *body = "Scan one code with your phone. That sets up Wi-Fi, my clock and your weather, all on one page.";
    y += fonts::ui_sans_26.line_height *
         canvas.draw_wrapped(at.left, y, at.width(), 5, body, fonts::ui_sans_26, Gray::Black);
    y += 20 + fonts::ui_sans_20.line_height *
         canvas.draw_wrapped(at.left, y + 20, at.width(), 4,
                        "Your Wi-Fi password stays on me, encrypted. I go online only for short jobs, then switch the "
                        "radio off.",
                        fonts::ui_sans_20, Gray::Black);
    draw_company(canvas, at, y - 12, Expression::Curious);
    add_button(canvas, targets, kTargetWelcomeNext, at.button(0), "Later", false);
    add_button(canvas, targets, kTargetWelcomeWifi, at.button(1), view.starting_setup ? "Starting..." : "Set up Wi-Fi",
               true);
}

// A button's name on a key cap, and what it does beside it.
int draw_key(Canvas &canvas, const Layout &at, int y, const char *key, const char *what)
{
    constexpr int kCapWidth = 156;
    const Rect cap = {at.left, y, kCapWidth, 46};
    canvas.stroke_round_rect(cap, 12, 3, Gray::Black);
    draw_text_centered(canvas, cap, cap.y + 31, key, fonts::ui_sans_bold_22, Gray::Black);
    const int x = cap.right() + 20;
    const int lines = canvas.draw_wrapped(x, y + 24, at.right - x, 4, what, fonts::ui_sans_20, Gray::Black);
    const int text = 24 + (lines - 1) * fonts::ui_sans_20.line_height + 10;
    return y + (text > cap.h ? text : cap.h) + (at.portrait ? 22 : 10);
}

void draw_buttons(Canvas &canvas, HitList &targets)
{
    const Layout at(canvas);
    int y = at.portrait ? 124 : 104;
    canvas.draw_text(at.left, y, "My buttons", fonts::ui_sans_bold_40, Gray::Black);
    y += at.portrait ? 40 : 24;
    y = draw_key(canvas, at, y, "OK", "Hold it to talk: I keep a voice note. Press it to choose, or to go home.");
    y = draw_key(canvas, at, y, "Up, Down", "Press to move around, or to turn a book's pages.");
    y = draw_key(canvas, at, y, "Up", "Hold it to go back.");
    y = draw_key(canvas, at, y, "Up + Down", "Hold both and I go to sleep. Any button wakes me.");
    if (at.portrait) {
        canvas.draw_wrapped(at.left, y + 26, at.width(), 3,
                            "Tapping the screen works too. This is all in Settings, under About, if you forget.",
                            fonts::ui_sans_20, Gray::Black);
    } else {
        canvas.draw_wrapped(at.left, at.button(1).y + 24, at.button(1).x - 24 - at.left, 2,
                            "Tapping the screen works too. This is all in Settings, under About.", fonts::ui_sans_20,
                            Gray::Black);
    }
    add_button(canvas, targets, kTargetWelcomeNext, at.button(1), "Let's go!", true);
}

}  // namespace

bool welcome_online(const net::Status &net)
{
    return net.wifi_saved && (net.activity != net::Activity::Setup || net.setup == net::SetupState::Done);
}

void draw_welcome(Canvas &canvas, const WelcomeView &view, HitList &targets)
{
    switch (view.step) {
    case state::WelcomeStep::Name:
        draw_name(canvas, view, targets);
        break;
    case state::WelcomeStep::Hold:
        draw_hold(canvas, view, targets);
        break;
    case state::WelcomeStep::Wifi:
        draw_wifi(canvas, view, targets);
        break;
    case state::WelcomeStep::Buttons:
        draw_buttons(canvas, targets);
        break;
    case state::WelcomeStep::Done:
        break;
    }
}

}  // namespace pip::ui
