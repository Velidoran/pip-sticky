#pragma once

#include "pip/gfx/canvas.h"
#include "pip/ui/hit.h"
#include "pip/ui/pip_art.h"

namespace pip::ui {

// Target ids on the Companion home content.
inline constexpr int kTargetPip = 1;
inline constexpr int kTargetPrimary = 2;
inline constexpr int kTargetSecondary = 3;
inline constexpr int kTargetContinue = 4;  // open the book read last, where it was left

struct HomeModel {
    const char *pet_name = "Blip";
    Expression expression = Expression::Neutral;
    const char *headline = "";
    const char *speech = "";
    const char *primary_action = "";
    const char *secondary_action = "";
    // Around a holiday (plan §3.11): what Pip wears, and the scene around it.
    Outfit outfit = Outfit::None;
    pet::Occasion occasion = pet::Occasion::None;
    // The local time and date under Pip ("11:56 am", "Tuesday, December 22");
    // empty without a clock and a time zone. date_short is for a narrow stage.
    const char *time = "";
    const char *date = "";
    const char *date_short = "";
    // The book to go on with (plan §4.4): how far in, 0-100, or -1 for none.
    int book_percent = -1;
    const char *book_title = "";  // "" when only the place is known
};

// Draws the Companion content area (between status strip and tabs) and
// records its targets in focus order.
void draw_home_content(gfx::Canvas &canvas, const HomeModel &model, HitList &targets);

// Content for tabs whose tools don't exist yet.
void draw_placeholder_content(gfx::Canvas &canvas, const char *title, const char *body);

}  // namespace pip::ui
