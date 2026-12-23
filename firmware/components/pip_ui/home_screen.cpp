#include "pip/ui/home_screen.h"

#include <cstdio>
#include <string>

#include "pip/gfx/fonts.h"
#include "pip/ui/chrome.h"

namespace pip::ui {

using gfx::Canvas;
using gfx::Gray;
using gfx::Rect;
namespace fonts = gfx::fonts;

namespace {

// Pip's name and mood, with the time and date under them when they're known:
// centered in `area` on `baseline` (the lower line's).
void draw_caption(Canvas &canvas, const Rect &area, int baseline, const HomeModel &model)
{
    char caption[48];
    std::snprintf(caption, sizeof(caption), "%s · %s", model.pet_name, expression_name(model.expression));
    if (model.time[0] == '\0') {
        draw_text_centered(canvas, area, baseline, caption, fonts::ui_sans_20, Gray::Black);
        return;
    }
    draw_text_centered(canvas, area, baseline - 26, caption, fonts::ui_sans_20, Gray::Black);
    constexpr int kGap = 12;
    const int time_w = gfx::text_width(fonts::ui_sans_bold_22, model.time);
    const char *date = model.date;
    if (time_w + kGap + gfx::text_width(fonts::ui_sans_20, date) > area.w - 24) {
        date = model.date_short;
    }
    const int x = area.x + (area.w - time_w - kGap - gfx::text_width(fonts::ui_sans_20, date)) / 2;
    canvas.draw_text(x, baseline, model.time, fonts::ui_sans_bold_22, Gray::Black);
    canvas.draw_text(x + time_w + kGap, baseline, date, fonts::ui_sans_20, Gray::Black);
}

// Continue reading: one wide button with the book and how far in under it.
void draw_continue(Canvas &canvas, const Rect &box, const HomeModel &model, HitList &targets)
{
    canvas.stroke_round_rect(box, 16, 3, Gray::Black);
    draw_text_centered(canvas, box, box.y + box.h / 2 - 5, "Continue reading", fonts::ui_sans_bold_22, Gray::Black);
    char percent[24];
    std::snprintf(percent, sizeof(percent), model.book_title[0] != '\0' ? " · %d%%" : "%d%% read", model.book_percent);
    const int room = box.w - 32 - gfx::text_width(fonts::ui_sans_20, percent);
    const std::string line = fit_text(model.book_title, fonts::ui_sans_20, room) + percent;
    draw_text_centered(canvas, box, box.y + box.h / 2 + 19, line.c_str(), fonts::ui_sans_20, Gray::Black);
    targets.add(kTargetContinue, {box.x - 8, box.y - 6, box.w + 16, box.h + 12});
}

// Portrait (plan §3.16): Pip above, the conversation below.
void draw_home_portrait(Canvas &canvas, const HomeModel &model, HitList &targets)
{
    const Rect area = content_area(canvas);
    const int pip_x = canvas.width() / 2;
    const int pip_y = area.y + 168;
    draw_holiday_scene(canvas, pip_x, pip_y, area.y, model.occasion);
    draw_pip(canvas, pip_x, pip_y, model.expression, model.outfit);
    targets.add(kTargetPip, {pip_x - 120, pip_y - 110, 240, 210});
    draw_caption(canvas, area, area.y + 330, model);

    // With a book to go on with, the words sit a little higher to make room.
    const bool book = model.book_percent >= 0;
    constexpr int kSide = 32;
    const int text_w = canvas.width() - 2 * kSide;
    const int bottom = tab_top(canvas);
    canvas.draw_text(kSide, area.y + (book ? 390 : 404), fit_text(model.headline, fonts::ui_sans_bold_40, text_w).c_str(),
                     fonts::ui_sans_bold_40, Gray::Black);
    canvas.draw_wrapped(kSide, area.y + (book ? 430 : 448), text_w, 3, model.speech, fonts::ui_sans_26, Gray::Black);
    const int button_w = (text_w - 16) / 2;
    const Rect primary = {kSide, bottom - 28 - 64, button_w, 64};
    const Rect secondary = {kSide + button_w + 16, primary.y, button_w, 64};
    if (book) {
        draw_continue(canvas, {kSide, primary.y - 14 - 62, text_w, 62}, model, targets);
    }
    draw_button(canvas, primary, model.primary_action, true);
    draw_button(canvas, secondary, model.secondary_action, false);
    targets.add(kTargetPrimary, {primary.x - 8, primary.y - 8, primary.w + 16, primary.h + 20});
    targets.add(kTargetSecondary, {secondary.x - 8, secondary.y - 8, secondary.w + 16, secondary.h + 20});
}

}  // namespace

void draw_home_content(Canvas &canvas, const HomeModel &model, HitList &targets)
{
    if (is_portrait(canvas)) {
        draw_home_portrait(canvas, model, targets);
        return;
    }
    // Companion: Pip on the left, a caption beneath.
    const Rect stage = {0, kStatusHeight, 380, kTabTop - kStatusHeight};
    const int pip_x = stage.x + stage.w / 2;
    const int pip_y = stage.y + 182;
    draw_holiday_scene(canvas, pip_x, pip_y, kStatusHeight, model.occasion);
    draw_pip(canvas, pip_x, pip_y, model.expression, model.outfit);
    targets.add(kTargetPip, {pip_x - 120, pip_y - 110, 240, 210});
    draw_caption(canvas, stage, model.time[0] != '\0' ? kTabTop - 12 : kTabTop - 18, model);

    // Conversation on the right. With a book to go on with, the words and the
    // buttons move apart to make room for it.
    const bool book = model.book_percent >= 0;
    const int text_x = 404;
    const int text_w = canvas.width() - text_x - 28;
    canvas.draw_text(text_x, 128, fit_text(model.headline, fonts::ui_sans_bold_40, text_w).c_str(), fonts::ui_sans_bold_40,
                     Gray::Black);
    canvas.draw_wrapped(text_x, book ? 168 : 176, text_w, 3, model.speech, fonts::ui_sans_26, Gray::Black);
    const int buttons_y = book ? 322 : 298;
    const Rect primary = {text_x, buttons_y, 180, 64};
    const Rect secondary = {text_x + 196, buttons_y, 172, 64};
    if (book) {
        draw_continue(canvas, {text_x, 250, text_w, 58}, model, targets);
    }
    draw_button(canvas, primary, model.primary_action, true);
    draw_button(canvas, secondary, model.secondary_action, false);
    // A little slack around buttons for fingers; the gap between them stays split.
    targets.add(kTargetPrimary, {primary.x - 8, primary.y - 8, primary.w + 16, primary.h + 20});
    targets.add(kTargetSecondary, {secondary.x - 8, secondary.y - 8, secondary.w + 16, secondary.h + 20});
}

void draw_placeholder_content(Canvas &canvas, const char *title, const char *body)
{
    canvas.draw_text(48, kStatusHeight + 84, title, fonts::ui_sans_bold_40, Gray::Black);
    canvas.draw_wrapped(48, kStatusHeight + 140, canvas.width() - 96, 4, body, fonts::ui_sans_26, Gray::Black);
    canvas.draw_text(48, kTabTop - 32, "Swipe or use Up/Down + OK to move between tabs.", fonts::ui_sans_20,
                     Gray::Black);
}

}  // namespace pip::ui
