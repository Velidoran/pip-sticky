#pragma once

#include "pip/gfx/canvas.h"
#include "pip/net/status.h"
#include "pip/state/pet_state.h"
#include "pip/ui/hit.h"
#include "pip/ui/pip_art.h"

// The welcome a new Pip gives (plan §3.17): its name, how it's held, Wi-Fi
// with the clock and the weather, and its buttons. Four short screens in
// place of the tabs; every one can be passed by. Settings' About page shows
// them again.
namespace pip::ui {

// Names to tap; any other is typed on the phone.
inline constexpr const char *kWelcomeNames[] = {"Blip", "Bean", "Mochi", "Biscuit", "Pixel", "Noodle"};
inline constexpr int kWelcomeNameCount = 6;

inline constexpr int kTargetWelcomeNext = 1400;  // each step's way on
inline constexpr int kTargetWelcomeSkip = 1401;  // out of the welcome altogether
inline constexpr int kTargetWelcomeUpright = 1402;
inline constexpr int kTargetWelcomeSideways = 1403;
inline constexpr int kTargetWelcomeTurn = 1404;  // the other way up
inline constexpr int kTargetWelcomeWifi = 1405;  // open the setup hotspot
inline constexpr int kTargetWelcomeName = 1406;  // + index in kWelcomeNames

struct WelcomeView {
    state::WelcomeStep step = state::WelcomeStep::Name;
    const char *pet_name = "Blip";
    Expression face = Expression::Happy;
    bool fresh = true;     // just hatched, rather than asked for the welcome again
    bool portrait = true;  // how Pip is held now
    // The Wi-Fi step
    const net::Status *net = nullptr;
    bool starting_setup = false;   // asked for the hotspot; it isn't up yet
    const char *clock = "";        // "2:05 pm, Tue, December 22"; "" while the clock or the zone is unknown
    const char *weather = "";      // "50°"; "" with none
};

// Whether the Wi-Fi step has what it's for: a network saved, and no setup
// under way that still wants something.
bool welcome_online(const net::Status &net);

// The welcome's screen under the status strip, down to the canvas's bottom:
// there is no tab bar.
void draw_welcome(gfx::Canvas &canvas, const WelcomeView &view, HitList &targets);

}  // namespace pip::ui
