/** @file paint.cc
 *  @brief Draw one ruler and only the rows intersecting the visible time window.
 */
#include "v.h"
#include "../base/base.h"
#include "components/ui/view/attr/attributes.h"
#include "components/ui/backend/system-fonts.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/core/SkTypeface.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace XOS::Sr3d::Detail {
namespace {
SkColor Blend(SkColor a, SkColor b, float t) {
    return SkColorSetRGB(
        std::lerp(float(SkColorGetR(a)), float(SkColorGetR(b)), t),
        std::lerp(float(SkColorGetG(a)), float(SkColorGetG(b)), t),
        std::lerp(float(SkColorGetB(a)), float(SkColorGetB(b)), t));
}

/** @brief A rounded fill and stroke provide soft corners at fractional device scales. */
void Glyph(
    SkCanvas&                      c,
    std::initializer_list<SkPoint> points,
    float                          width,
    SkColor                        color,
    bool                           solid = false) {
    SkPathBuilder b;
    b.moveTo(*points.begin());
    for (auto it = points.begin() + 1; it != points.end(); ++it) {
        b.lineTo(*it);
    }
    if (solid) {
        b.close();
    }
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(color);
    p.setStyle(solid ? SkPaint::kStrokeAndFill_Style : SkPaint::kStroke_Style);
    p.setStrokeJoin(SkPaint::kRound_Join);
    p.setStrokeCap(SkPaint::kRound_Cap);
    p.setStrokeWidth(width);
    c.drawPath(b.detach(), p);
}

void Transport(
    SkCanvas& c,
    float     center,
    int       index,
    bool      running,
    float     heat,
    bool      pressed,
    float     pulse,
    SkColor   fill,
    SkColor   kInk) {
    const float x        = center + (index - 2.5f) * 19;
    SkVector    radii[4] = {};
    if (!index) {
        radii[0] = radii[3] = {3, 3};
    }
    if (index == 5) {
        radii[1] = radii[2] = {3, 3};
    }
    SkRRect rect;
    rect.setRectRadii(SkRect::MakeXYWH(x - 9, 5, 18, 16), radii);
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(fill);
    c.drawRRect(rect, p);
    c.save();
    c.translate(x, 13);
    const float s = pressed ? .84f : 1.f + .065f * heat + .09f * pulse;
    c.scale(index < 3 ? -s : s, s);
    if (running) {
        Glyph(
            c,
            {
                {-2, -2.8f},
                {-2,  2.8f}
        },
            2.4f,
            SK_ColorWHITE);
        Glyph(
            c,
            {
                {2, -2.8f},
                {2,  2.8f}
        },
            2.4f,
            SK_ColorWHITE);
    } else if (index == 2 || index == 3) {
        Glyph(
            c,
            {
                {-2.2f, -3},
                { 2.9f,  0},
                {-2.2f,  3}
        },
            1.9f,
            kInk,
            true);
    } else if (index == 1 || index == 4) {
        Glyph(
            c,
            {
                {2.55f, -2},
                {4.75f,  0},
                {2.55f,  2}
        },
            1.2f,
            kInk,
            true);
        Glyph(
            c,
            {
                {   -2, -2.6f},
                {  .6f,     0},
                {   -2,  2.6f},
                {-4.6f,     0}
        },
            1.2f,
            kInk,
            true);
    } else {
        Glyph(
            c,
            {
                {-3.5f, -2.6f},
                { .35f,     0},
                {-3.5f,  2.6f}
        },
            1.5f,
            kInk,
            true);
        Glyph(
            c,
            {
                {3.1f, -3},
                {3.1f,  3}
        },
            1.55f,
            kInk);
    }
    c.restore();
}
}

void Timeline::OnDraw(SkCanvas& c, const SkRect& bounds) {
    if (sheet_) {
        sheet_->Draw(c, bounds);
        return;
    }
    // Read theme tokens at paint time. The same timeline survives appearance changes.
    const auto    kInk        = UI::Detail::ParseColor(kText).value();
    const auto    kSub        = UI::Detail::ParseColor(kMuted).value();
    const auto    kKey        = UI::Detail::ParseColor(kAccent).value();
    const auto    kBarFill    = UI::Detail::ParseColor(kPanel).value();
    const auto    kChip       = UI::Detail::ParseColor(kField).value();
    const auto    kEdge       = UI::Detail::ParseColor(kChrome).value();
    const auto    kHead       = UI::Detail::ParseColor(kBlue).value();
    const auto    headHover   = UI::Detail::ParseColor(kBlueHover).value();
    const auto    headPressed = UI::Detail::ParseColor(kBluePressed).value();
    const auto    kOver       = PaintTone(0xff414247, 0xffdce4ee);
    const auto    kPressed    = PaintTone(0xff293443, 0xffc7dff6);
    const auto    kRule       = PaintTone(0xff39393d, 0xffdfe3e9);
    const auto    kConflict   = PaintTone(0xfffa8989, 0xffb92438);
    const SkColor kAxes[]     = {
        PaintTone(0xffee7b7b, 0xffc03a46),
        PaintTone(0xff81d9a2, 0xff168451),
        PaintTone(0xff78afff, 0xff246cce)};
    const auto          w = bounds.width(), h = std::min(bounds.height(), LaneBottom());
    static const SkFont font(
        UI::GetSystemFontManager()->matchFamilyStyleCharacter(
            nullptr, SkFontStyle(), nullptr, 0, '0'),
        kCaptionSize);
    static const SkFont localized(
        UI::GetSystemFontManager()->matchFamilyStyleCharacter(
            nullptr, SkFontStyle(), nullptr, 0, 0x65f6),
        kCaptionSize);
    SkPaint pen;
    pen.setAntiAlias(true);
    auto box = [&](float x, float y, float width, float height, float radius, SkColor color) {
        if (width <= 0 || height <= 0) {
            return;
        }
        pen.setColor(color);
        c.drawRoundRect(SkRect::MakeXYWH(x, y, width, height), radius, radius, pen);
    };
    auto text = [&](std::string_view str, float x, float y, SkColor color) {
        if (str.empty()) {
            return;
        }
        const auto& face   = static_cast<unsigned char>(str.front()) >= 128 ? localized : font;
        float       length = face.measureText(str.data(), str.size(), SkTextEncoding::kUTF8);
        pen.setColor(color);
        c.drawSimpleText(
            str.data(), str.size(), SkTextEncoding::kUTF8, x - length * .5f, y + 3.8f, face, pen);
    };
    auto diamond = [&](float x, float y, float r, SkColor ink, bool solid = true) {
        Glyph(
            c,
            {
                {    x, y - r},
                {x + r,     y},
                {    x, y + r},
                {x - r,     y},
                {    x, y - r}
        },
            1.25f,
            ink,
            solid);
    };
    auto over  = [&](Target t) { return hover_ == t || pressed_ == t; };
    auto heat  = [&](Target t) { return pressed_ == t ? 1.f : heat_[size_t(t)]; };
    auto pulse = [&](Target t) {
        return pulse_target_ == t && progress_ < 1 ? std::sin(progress_ * 3.141593f) : 0.f;
    };
    box(0, 0, w, bounds.height(), 0, kBarFill);
    const float hintStart = AutoLeft(w) + (ShowAuto(w) ? 28 : 0);
    const float available = w / 2 - 64 - hintStart;
    if (blocked_ && available >= 92) {
        text(Translate("@timeConflict"), hintStart + available / 2, 13, kConflict);
    } else if (prepared_ < 1 && available >= 92) {
        text(
            Translate("@timePreparing") + " " + std::to_string(int(prepared_ * 100)) + "%",
            hintStart + available / 2,
            13,
            kKey);
    } else if (pressed_ == Target::KEY && Channel() >= 0 && available >= 93 && !AxisLocked()) {
        const auto hint = constraint_ == Constraint::TIME    ? "@timeTimeOnly"
                          : constraint_ == Constraint::VALUE ? "@timeValueOnly"
                                                             : "@timeConstrain";
        if (constraint_ != Constraint::FREE || available >= 142) {
            text(Translate(hint), hintStart + available / 2, 13, kKey);
        }
    } else if (available >= 80 && hint_alpha_ > 0 && pressed_ == Target::NONE) {
        const auto hint = Translate(Hint());
        if (!hint.empty()) {
            const auto& face = static_cast<unsigned char>(hint.front()) >= 128 ? localized : font;
            if (face.measureText(hint.data(), hint.size(), SkTextEncoding::kUTF8) < available) {
                text(
                    hint, hintStart + available / 2, 13, SkColorSetA(kSub, int(255 * hint_alpha_)));
            }
        }
    }
    if (h > kBar) {
        box(0, kBar - .5f, w, .5f, 0, kRule);
    }
    if (heat(Target::RESIZE) > 0) {
        box(0, 0, w, 1.5f, 0, SkColorSetA(kHead, int(255 * heat(Target::RESIZE))));
    }
    box(4, 3, 24, 20, 4, SkColorSetA(kChip, int(255 * heat_[size_t(Target::VIEW)])));
    for (int j = 0; j < 3; ++j) {
        const auto ink = Summary() ? kSub : kKey;
        box(10, 8 + j * 4, 2, 1.5f, .7f, ink);
        box(14, 8 + j * 4, j == 1 ? 5 : 7, 1.5f, .7f, ink);
    }
    const auto number = [&](Target t, int value) {
        return editing_ == t && !digits_.empty() ? digits_ : std::to_string(value);
    };
    box(33,
        4,
        42,
        18,
        4,
        editing_ == Target::FRAME ? kHead : Blend(kChip, kOver, heat(Target::FRAME)));
    text(number(Target::FRAME, frame_), 54, 13, editing_ == Target::FRAME ? SK_ColorWHITE : kInk);
    const bool keyed =
        Channel() >= 0 ? Curve(focus_axis_).contains(frame_) : selected_marks_[frame_];
    if (pulse(Target::INSERT) > 0) {
        diamond(89, 13, 5 + 4 * progress_, SkColorSetA(kKey, int(165 * (1 - progress_))), false);
    }
    diamond(
        89,
        13,
        4.1f + .7f * pulse(Target::INSERT) + .4f * heat(Target::INSERT),
        !insertable_ || AxisLocked() ? 0xff71717a
                                     : Blend(keyed ? kKey : kSub, kInk, heat(Target::INSERT)),
        keyed);
    if (!Summary() && !folded_) {
        box(108, 4, 57, 18, 4, Blend(kChip, kOver, heat(Target::MODE)));
        if (view_ == View::TRACKS) {
            Glyph(
                c,
                {
                    {113, 16},
                    {116, 11},
                    {119, 14},
                    {122,  9}
            },
                1.3f,
                kInk);
        } else {
            for (int j = 0; j < 3; ++j) {
                box(113, 9 + j * 3.3f, 9, 1.3f, .6f, kInk);
            }
        }
        text(Translate(view_ == View::TRACKS ? "@timeCurves" : "@timeTracks"), 143, 13, kInk);
    }
    if (ShowPhysics(w)) {
        const auto  target = Target::PHYSICS;
        const auto  x      = PhysicsLeft();
        const float hover  = heat(target);
        const bool  active = pinned_ || trial_ >= 0;
        const auto  ink    = Blend(active ? kKey : kSub, kInk, hover);
        box(x,
            4,
            PhysicsWidth(w),
            18,
            4,
            pressed_ == target ? kPressed
                               : Blend(
                                     active ? PaintTone(0xff304c6d, 0xffd7e8ff) : kChip,
                                     active ? PaintTone(0xff3b5b7d, 0xffc4defe) : kOver,
                                     hover));
        const auto  label = Translate("@timePhysics");
        const auto& face  = static_cast<unsigned char>(label.front()) >= 128 ? localized : font;
        const float half =
            face.measureText(label.data(), label.size(), SkTextEncoding::kUTF8) * .5f;
        const bool compact = PhysicsWidth(w) < 60;
        if (!compact) {
            text(label, x + 37, 13, active ? PaintTone(0xffdeedff, 0xff174780) : kInk);
        }
        // Two falling arcs share a contact point. A thin line tracks trial progress.
        const float center = compact ? x + 12 : x + 23 - half;
        c.save();
        c.translate(center, 13);
        const float s = pressed_ == target ? .89f : 1.f + .1f * pulse(target);
        c.scale(s, s);
        SkPathBuilder arcs;
        arcs.moveTo(-5, -4).quadTo(-4, -4, -2, 3.5f).quadTo(1, -8, 4.6f, 3.5f);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(1.25f);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        pen.setStrokeJoin(SkPaint::kRound_Join);
        pen.setColor(ink);
        c.drawPath(arcs.detach(), pen);
        pen.setStyle(SkPaint::kFill_Style);
        c.restore();
        if (trial_ >= 0) {
            box(x + 2, 20.5f, (PhysicsWidth(w) - 4) * drop_tick_ / 120.f, 1.5f, .75f, kKey);
        }
    }
    if (ShowAuto(w)) {
        const float x = AutoLeft(w) + 12;
        box(x - 11,
            4,
            22,
            18,
            4,
            auto_key_ ? PaintTone(0xff613139, 0xffffe3e6)
                      : Blend(kBarFill, kOver, heat(Target::AUTO_KEY)));
        pen.setColor(
            auto_key_ ? PaintTone(0xffff9398, 0xffbc3043)
                      : Blend(kSub, PaintTone(0xffff9398, 0xffbc3043), heat(Target::AUTO_KEY)));
        pen.setStrokeWidth(1.25f);
        pen.setStyle(SkPaint::kStroke_Style);
        c.drawCircle(x, 13, 4.35f + .6f * pulse(Target::AUTO_KEY), pen);
        pen.setStyle(SkPaint::kFill_Style);
        c.drawCircle(x, 13, auto_key_ ? 2.65f : 1.75f, pen);
    }
    for (int i = 0; i < 6; ++i) {
        const auto  t       = Target(int(Target::FIRST) + i);
        const bool  running = (i == 2 && direction_ < 0) || (i == 3 && direction_ > 0);
        const bool  pressed = pressed_ == t;
        const float amount  = heat_[size_t(t)];
        const auto  fill    = running ? (pressed ? headPressed : Blend(kHead, headHover, amount))
                                      : (pressed ? kPressed : Blend(kChip, kOver, amount));
        Transport(c, w / 2, i, running, amount, pressed, pulse(t), fill, kInk);
    }
    for (int i = 0; i < 2; ++i) {
        const float x = w - 150 + 62 * i;
        const auto  t = i ? Target::END : Target::START;
        box(x, 4, 60, 18, 3, SkColorSetA(kChip, int(255 * heat(t))));
        text(Translate(i ? "@timeEnd" : "@timeStart"), x + 17, 13, kSub);
        if (editing_ == t) {
            box(x + 30, 4, 31, 18, 3, kHead);
        }
        text(number(t, i ? end_ : start_), x + 45, 13, editing_ == t ? SK_ColorWHITE : kInk);
    }
    box(w - 24, 3, 21, 20, 4, SkColorSetA(kChip, int(255 * heat(Target::FOLD))));
    float sign = folded_ ? -1 : 1;
    if (transitioning_ && (to_ == kBar || from_ == kBar)) {
        sign = 2 * std::clamp((height_ - kBar) / (std::max(to_, from_) - kBar), 0.f, 1.f) - 1;
    }
    Glyph(
        c,
        {
            {w - 17, 13 - sign * 1.8f},
            {w - 13, 13 + sign * 1.8f},
            { w - 9, 13 - sign * 1.8f}
    },
        1.5f,
        kInk);
    if (prepared_ < 1) {
        box(0, kBar - 1.5f, w * prepared_, 1.5f, 0, kKey);
    }
    if (h <= kBar) {
        return;
    }

    const float gutter    = Summary() ? 0 : Left() - 10;
    const float displayed = frame_ + subframe_;
    if (bounds.height() > LaneBottom()) {
        const float center = LaneBottom() + kNavigator / 2;
        const float x0 = OverviewX(left_), x1 = OverviewX(left_ + span_);
        const float emphasis =
            std::max({heat(Target::NAV_LEFT), heat(Target::NAV_RIGHT), heat(Target::NAV_PAN)});
        const float thickness = 6 + 2 * emphasis;
        const float y         = center - thickness / 2;
        box(Left(), y, TimeWidth(), thickness, 2, kEdge);
        box(x0,
            y,
            x1 - x0,
            thickness,
            2,
            Blend(kRule, PaintTone(0xff435166, 0xffb9d5ef), emphasis));
        if (span_ < extent_) {
            for (int f = 0; f <= extent_; ++f) {
                if (marks_[f]) {
                    box(OverviewX(f) - .5f, center - 1.5f, 1, 3, .5f, SkColorSetA(kSub, 130));
                }
            }
            box(OverviewX(displayed) - 1, center - 3, 2, 6, 1, kKey);
        }
        for (int j = 0; j < 2; ++j) {
            const auto  target = j == 0 ? Target::NAV_LEFT : Target::NAV_RIGHT;
            const float x      = j == 0 ? x0 + 5 : x1 - 5;
            const auto  ink    = Blend(0xff94959e, kKey, heat(target));
            for (float offset : {-1.5f, 1.5f}) {
                box(x + offset - .5f, y + 1, 1, thickness - 2, .5f, ink);
            }
        }
    }
    if (!Summary()) {
        box(0, kBar, gutter, h - kBar, 0, kBarFill);
        const auto rateInk = over(Target::FPS) ? kInk : kSub;
        for (int j = 0; j < 3; ++j) {
            box(6 + j * 3, 38 - j * 2, 1.6f, 3 + j * 2, .7f, rateInk);
        }
        text(std::to_string(fps_) + " fps", 36, 37, rateInk);
        const auto repeatInk = over(Target::LOOP) ? kInk : kSub;
        Glyph(
            c,
            {
                {60, 37},
                {60, 34},
                {68, 34},
                {66, 32}
        },
            1.1f,
            repeatInk);
        Glyph(
            c,
            {
                {68, 37},
                {68, 40},
                {60, 40},
                {62, 42}
        },
            1.1f,
            repeatInk);
        text(Translate(loop_ ? "@timeLoop" : "@timeOnce"), 86, 37, repeatInk);
        const auto trash = chosen_.empty() ? 0xff717175 : over(Target::ERASE) ? 0xfffa8989 : kSub;
        Glyph(
            c,
            {
                {113, 34},
                {121, 34}
        },
            1.2f,
            trash);
        Glyph(
            c,
            {
                {116, 32},
                {118, 32}
        },
            1.3f,
            trash);
        Glyph(
            c,
            {
                {   114, 36},
                {114.5f, 41},
                {119.5f, 41},
                {   120, 36}
        },
            1.2f,
            trash);
        box(gutter - 1, kBar, 1, h - kBar, 0, kEdge);
    }
    c.save();
    c.clipRect(SkRect::MakeLTRB(gutter, kBar, w, h));
    box(gutter, kBar, X(start_) - gutter, h - kBar, 0, SkColorSetA(kEdge, 150));
    box(X(end_), kBar, w - X(end_), h - kBar, 0, SkColorSetA(kEdge, 150));
    const float px      = TimeWidth() / span_;
    const float spacing = extent_ > 999 ? 46.f : 36.f;
    int         step    = 1;
    for (int scale = 1; px * step < spacing; scale *= 10) {
        step = px * scale * 2 >= spacing   ? scale * 2
               : px * scale * 5 >= spacing ? scale * 5
                                           : scale * 10;
    }
    const int   minor        = px >= 3 ? 1 : std::max(1, step / 5);
    const int   firstVisible = Frame(gutter - 8), lastVisible = Frame(w + 8);
    const float head      = X(displayed);
    const bool  moving    = IsKeyDrag(pressed_) && delta_;
    const auto  dragColor = blocked_ ? kConflict : kKey;
    const int   label     = moving ? Moved(frame_) : frame_;
    const float tip       = moving ? X(label) : head;
    const bool  guide     = hover_ == Target::RULER && !direction_ && pressed_ == Target::NONE;
    const int   near      = Frame(cursor_.x());
    for (int i = firstVisible / minor * minor; i <= lastVisible; i += minor) {
        const auto x = X(i);
        if (x < gutter || x > w) {
            continue;
        }
        if (i % step == 0) {
            if (std::abs(x - tip) > 26 && (!guide || std::abs(x - X(near)) > 23)) {
                text(std::to_string(i), x, 36, i < start_ || i > end_ ? 0xff82828b : kSub);
            }
            box(x - .4f, 42, .8f, 5, 0, 0xff65656b);
            box(x - .4f, kRows, .8f, h - kRows, 0, SkColorSetA(kRule, 180));
        } else {
            box(x - .35f, 44, .7f, 3, 0, PaintTone(0xff515157, 0xffbfc7d3));
        }
    }
    const float halfGuide = near >= 1000 ? 17.f : 12.f;
    const float guideX =
        std::clamp(X(near), gutter + halfGuide, std::max(gutter + halfGuide, w - halfGuide));
    if (guide && std::abs(guideX - head) > halfGuide + (label >= 1000 ? 19 : 14)) {
        const float x     = X(near);
        const float alpha = heat(Target::RULER);
        box(guideX - halfGuide, 28, 2 * halfGuide, 16, 3, SkColorSetA(kOver, int(210 * alpha)));
        text(std::to_string(near), guideX, 36, SkColorSetA(kInk, int(255 * alpha)));
        box(x - .5f, 44, 1, h - 44, 0, SkColorSetA(kSub, int(150 * alpha)));
    }
    if (tip >= gutter && tip <= w) {
        const float halfWidth = label >= 1000 ? 17.f : 13.f;
        const float center =
            std::clamp(tip, gutter + halfWidth, std::max(gutter + halfWidth, w - halfWidth));
        const auto color = moving ? dragColor : pressed_ == Target::RULER ? headHover : kHead;
        box(tip - .75f, 42, 1.5f, h - 42, 0, color);
        box(center - halfWidth, 28, 2 * halfWidth, 16, 3, color);
        const float stem = std::clamp(tip, center - 7, center + 7);
        Glyph(
            c,
            {
                {stem - 3, 43},
                {stem + 3, 43},
                {     tip, 47}
        },
            1,
            color,
            true);
        text(std::to_string(label), center, 36, moving ? kBarFill : SK_ColorWHITE);
    }
    if (snapped_ >= 0 && !blocked_) {
        box(X(snapped_) - .75f, 44, 1.5f, h - 44, .75f, PaintTone(0xff93ddba, 0xff168451));
    }
    int first, lastSelected;
    if (SelectionBounds(first, lastSelected)) {
        const float a = X(moving ? Moved(first) : first),
                    b = X(moving ? Moved(lastSelected) : lastSelected);
        if (b - a >= 16) {
            box(a, kRows - 3, b - a, 2, 1, SkColorSetA(dragColor, 115));
            for (int side = 0; side < 2; ++side) {
                const float x      = side ? b : a;
                const auto  target = side ? Target::SCALE_RIGHT : Target::SCALE_LEFT;
                box(x - 2, kRows - 7, 4, 7, 1.4f, Blend(dragColor, kInk, heat(target)));
            }
        }
    }
    const auto take = [&](int i, float y) {
        if (unsigned(i) >= objects_.size()) {
            return;
        }
        const auto& motion = std::as_const(objects_)[i].motion_;
        if (!motion.Baked()) {
            return;
        }
        const float begin = std::max(gutter, X(0));
        const float end   = std::min(w, X(motion.baked_->rbegin()->first));
        box(begin, y, end - begin, 2.5f, 1.2f, PaintTone(0xff82cbae, 0xff168451));
    };
    const int  hoveredKey = hover_ == Target::KEY && pressed_ == Target::NONE
                                ? NearestKey(cursor_.x(), cursor_.y(), 7, Summary())
                                : -1;
    const auto keyMarker  = [&](float x, float y, SkColor ink, bool selected, bool hot) {
        const float radius = 3.6f + (hot ? .75f * heat(Target::KEY) : 0) + (selected ? .5f : 0);
        if (hot || selected) {
            diamond(x, y, radius + 1.15f, kBarFill);
        }
        diamond(x, y, radius, selected && moving ? dragColor : hot ? kInk : ink);
        if (selected) {
            diamond(x, y, 1.2f, kBarFill);
        }
    };
    if (Summary()) {
        take(active_, LaneBottom() - 4);
        std::array<bool, kLastFrame + 1> selected{};
        for (auto [i, f] : chosen_) {
            selected[f] = true;
        }
        for (int f = firstVisible; f <= lastVisible; ++f) {
            if (marks_[f]) {
                // Draw the moving selection after its destination, regardless of drag direction.
                if (moving && selected[f]) {
                    diamond(X(f), SummaryY(), 3.5f, SkColorSetA(kSub, 140), false);
                    continue;
                }
                if (f == frame_ && pulse(Target::INSERT) > 0) {
                    diamond(
                        X(f),
                        SummaryY(),
                        5 + 4 * progress_,
                        SkColorSetA(kKey, int(190 * (1 - progress_))),
                        false);
                }
                keyMarker(
                    X(f),
                    SummaryY(),
                    selected[f] || f == frame_ ? kKey : kSub,
                    selected[f],
                    f == hoveredKey);
            }
        }
        if (moving) {
            for (int f = 0; f <= extent_; ++f) {
                if (selected[f]) {
                    keyMarker(X(Moved(f)), SummaryY(), dragColor, true, false);
                }
            }
        }
    }
    c.restore();
    if (Summary()) {
        return;
    }
    c.save();
    c.clipRect(SkRect::MakeLTRB(0, kRows, w, h));
    const auto& objects = objects_;
    if (view_ == View::TRACKS) {
        for (int r = int(scroll_ / kRow); r < int(rows_.size()) && Y(r) < h + kRow / 2; ++r) {
            const int   i = rows_[r];
            const float y = Y(r);
            if (selected_.contains(i)) {
                box(0, y - kRow / 2, w, kRow, 0, SkColorSetA(kHead, 48));
            }
            box(0, y + kRow / 2 - 1, w, 1, 0, SkColorSetA(kRule, 120));
            const auto& o = objects[i];
            auto        name =
                o.name_.empty()
                           ? Translate(o.kind_ >= 0 ? "@shape" + std::to_string(o.kind_) : "@dragon")
                           : o.name_;
            c.save();
            c.clipRect(SkRect::MakeLTRB(4, kRows, gutter - 4, h));
            text(name, gutter / 2, y, selected_.contains(i) ? kInk : kSub);
            c.restore();
            c.save();
            c.clipRect(SkRect::MakeLTRB(gutter, kRows, w, h));
            const auto& keys = Keys(i);
            if (keys.size() > 1) {
                box(X(keys.begin()->first),
                    y - .5f,
                    X(keys.rbegin()->first) - X(keys.begin()->first),
                    1,
                    0,
                    0xff515159);
            }
            take(i, y + 6);
            for (auto k = keys.lower_bound(firstVisible);
                 k != keys.end() && k->first <= lastVisible;
                 ++k) {
                const auto f        = k->first;
                const bool selected = chosen_.contains({i, f});
                if (moving && selected) {
                    diamond(X(f), y, 3.5f, SkColorSetA(kSub, 140), false);
                    continue;
                }
                keyMarker(
                    X(f),
                    y,
                    selected    ? kKey
                    : o.locked_ ? 0xff878791
                                : kSub,
                    selected,
                    f == hoveredKey && Row(cursor_.y()) == i);
            }
            if (moving) {
                for (auto it = chosen_.lower_bound({i, 0}); it != chosen_.end() && it->first == i;
                     ++it) {
                    keyMarker(X(Moved(it->second)), y, dragColor, true, false);
                }
            }
            c.restore();
        }
    } else {
        text(
            Translate(
                property_ == 0   ? "@timePosition"
                : property_ == 1 ? "@timeRotation"
                                 : "@timeScale"),
            gutter / 2,
            kRows + 12,
            kInk);
        Glyph(
            c,
            {
                {106, kRows + 10},
                {109, kRows + 13},
                {112, kRows + 10}
        },
            1.25f,
            kSub);
        const int focus = focus_axis_, f = PointFrame();
        for (int j = 0; j < 3; ++j) {
            const auto  target  = Target(int(Target::AXIS_X) + j);
            const float x       = 30 + j * 34;
            const bool  visible = solo_ < 0 || solo_ == j;
            const auto  tint    = kAxes[j];
            box(x - 15,
                kRows + 26,
                30,
                18,
                4,
                Blend(j == focus ? Blend(kChip, tint, .21f) : kChip, kOver, heat(target)));
            const auto ink = (visible || over(target)) && !AxisMuted(j) ? tint : kSub;
            diamond(x - 6, kRows + 35, 2.25f, ink, visible && !AxisMuted(j));
            text(std::string(1, "XYZ"[j]), x + 5, kRows + 35, ink);
            if (j == focus) {
                box(x - 6, kRows + 43, 12, 1.25f, .6f, tint);
            }
        }
        if (LaneBottom() >= kRows + 66) {
            const float y      = kRows + 57;
            const bool  narrow = Channel() >= 0;
            const bool  locked = AxisLocked();
            const bool  muted  = AxisMuted(focus);
            box(15, y - 9, narrow ? 59 : 100, 18, 4, Blend(kChip, kOver, heat(Target::EASING)));
            SkPathBuilder curve;
            curve.moveTo(20, y + 3).cubicTo(26, y + 3, 23, y - 3, 29, y - 3);
            pen.setColor(kSub);
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setStrokeWidth(1.25f);
            c.drawPath(curve.detach(), pen);
            pen.setStyle(SkPaint::kFill_Style);
            text(
                Translate(EasingLabel()),
                narrow ? 51 : 68,
                y,
                MovableKey(active_) && !locked ? kInk : kSub);
            if (!narrow) {
                Glyph(
                    c,
                    {
                        {102, y - 1},
                        {105, y + 1},
                        {108, y - 1}
                },
                    1.1f,
                    kSub);
            } else {
                const auto icon = [&](Target target,
                                      float  x,
                                      float  cy,
                                      bool   active,
                                      bool   enabled = true) {
                    c.save();
                    c.translate(x, cy);
                    const float t = heat(target);
                    box(-9,
                        -9,
                        18,
                        18,
                        4,
                        active ? Blend(kPressed, kHead, .30f + t * .24f) : Blend(kChip, kOver, t));
                    const auto  ink = active ? kKey : enabled ? Blend(kSub, kInk, t) : kRule;
                    const float scale =
                        pressed_ == target ? .9f : 1 + .05f * t + .08f * pulse(target);
                    c.scale(scale, scale);
                    pen.setStyle(SkPaint::kStroke_Style);
                    pen.setStrokeWidth(1.1f);
                    pen.setStrokeCap(SkPaint::kRound_Cap);
                    pen.setColor(ink);
                    SkPathBuilder path;
                    switch (target) {
                    case Target::LOCK:
                        c.drawRoundRect(SkRect::MakeXYWH(-3.2f, -.7f, 6.4f, 5), 1, 1, pen);
                        path.moveTo(-2.1f, -1)
                            .lineTo(-2.1f, -2.2f)
                            .cubicTo(-2.1f, -5.3f, 2.1f, -5.3f, 2.1f, -2.2f);
                        if (active) {
                            path.lineTo(2.1f, -1);
                        }
                        break;
                    case Target::MUTE:
                        path.moveTo(-4.7f, 0)
                            .cubicTo(-2, -4, 2, -4, 4.7f, 0)
                            .cubicTo(2, 4, -2, 4, -4.7f, 0);
                        c.drawCircle(0, 0, 1, pen);
                        if (active) {
                            path.moveTo(-4, 4).lineTo(4, -4);
                        }
                        break;
                    case Target::BEZIER:
                        path.moveTo(-4.5f, 2.8f).cubicTo(-2.5f, -4, 2.5f, -4, 4.5f, 2.8f);
                        path.moveTo(-3, -2.3f).lineTo(3, -2.3f);
                        diamond(0, -2.3f, 1, ink);
                        break;
                    case Target::LINK:
                        c.rotate(-40);
                        c.drawRoundRect(SkRect::MakeXYWH(-5, -1.9f, 4.6f, 3.8f), 1.7f, 1.7f, pen);
                        c.drawRoundRect(SkRect::MakeXYWH(.4f, -1.9f, 4.6f, 3.8f), 1.7f, 1.7f, pen);
                        path.moveTo(-1.8f, 0).lineTo(1.8f, 0);
                        break;
                    default: break;
                    }
                    c.drawPath(path.detach(), pen);
                    pen.setStyle(SkPaint::kFill_Style);
                    c.restore();
                };
                icon(Target::LOCK, 86, y, locked);
                icon(Target::MUTE, 107, y, muted);
                if (LaneBottom() >= kRows + 87) {
                    const float cy = y + 21;
                    icon(Target::BEZIER, 86, cy, false, !locked);
                    icon(Target::LINK, 107, cy, linked_);
                    if (f >= 0) {
                        const bool editing = editing_ == Target::VALUE;
                        box(15,
                            cy - 9,
                            59,
                            18,
                            4,
                            editing ? kHead : Blend(kChip, kOver, heat(Target::VALUE)));
                        const auto value =
                            (Curve(focus).at(f).value_ + (IsKeyDrag(pressed_) ? dy_ : 0)) *
                            UnitScale();
                        const char* unit = property_ == 0 ? " mm" : property_ == 1 ? "°" : "%";
                        char        str[40];
                        std::snprintf(str, sizeof str, "%.5g", value);
                        std::string label = str;
                        if (label.size() <= 5) {
                            label += unit;
                        }
                        if (editing) {
                            label = digits_.empty() ? "|" : digits_;
                        }
                        c.save();
                        c.clipRect(SkRect::MakeXYWH(16, cy - 9, 57, 18));
                        text(label, 44.5f, cy, editing ? SK_ColorWHITE : locked ? kSub : kInk);
                        c.restore();
                    } else {
                        text(Translate(locked ? "@timeLocked" : "@timePickKey"), 44.5f, cy, kSub);
                    }
                }
            }
        }
        c.save();
        c.clipRect(SkRect::MakeLTRB(gutter, kRows, w, h));
        const bool empty = solo_ >= 0 ? Curve(solo_).empty()
                                      : Curve(0).empty() && Curve(1).empty() && Curve(2).empty();
        if (empty && w - gutter > 210 && h - kRows >= 26) {
            const auto  hint = active_ < 0                            ? "@timeSelect"
                               : !graph_                              ? "@timeUnbakeHint"
                               : MovableKey(active_) && !AxisLocked() ? "@timeAddFirst"
                                                                      : "@timeLocked";
            const float mid  = (gutter + w) * .5f;
            box(mid - 97, (kRows + h) * .5f - 10, 194, 20, 4, kBarFill);
            text(Translate(hint), mid, (kRows + h) * .5f, kSub);
        }
        const int hotAxis = hoveredKey < 0 ? -1 : CurveAxis(cursor_.x(), cursor_.y());
        std::array<bool, kLastFrame + 1> projected{};
        if (IsKeyDrag(pressed_) && draft_) {
            for (auto [i, frame] : chosen_) {
                projected[Moved(frame)] = true;
            }
        }
        const auto paintCurve = [&](int j) {
            if (solo_ >= 0 && solo_ != j) {
                return;
            }
            const bool  preview = IsKeyDrag(pressed_) && j == focus && draft_.has_value();
            const auto& keys    = preview ? *draft_ : Curve(j);
            if (keys.empty()) {
                return;
            }
            const bool current  = j == focus || focus < 0;
            const bool muted    = AxisMuted(j);
            const auto color    = Blend(kBarFill, kAxes[j], muted ? .24f : current ? 1.f : .54f);
            const bool dragging = IsKeyDrag(pressed_) && current && !preview;
            auto       begin    = keys.lower_bound(dragging ? 0 : firstVisible);
            if (begin != keys.begin()) {
                --begin;
            }
            auto last = dragging ? keys.end() : keys.upper_bound(lastVisible);
            if (last != keys.end()) {
                ++last;
            }
            const auto pos = [&](auto it) {
                const bool move = dragging && chosen_.contains({active_, it->first});
                return SkPoint{
                    X(move ? Moved(it->first) : it->first),
                    CurveY(it->second.value_ + (move && axis_ == j ? dy_ : 0))};
            };
            SkPathBuilder path;
            auto          at = begin;
            auto          p  = pos(at);
            path.moveTo(p.x(), p.y());
            for (auto it = std::next(begin); it != last; ++it) {
                const auto q    = pos(it);
                const auto span = Segment(keys, at, TrackEasing());
                if (span.mode_ == Easing::HOLD) {
                    path.lineTo(q.x(), p.y()).lineTo(q.x(), q.y());
                } else if (span.mode_ == Easing::LINEAR) {
                    path.lineTo(q.x(), q.y());
                } else {
                    const float dx    = q.x() - p.x(),
                                scale = std::max(1.f, LaneBottom() - kRows - 20) / (high_ - low_);
                    path.cubicTo(
                        p.x() + dx * span.out_.weight_,
                        p.y() - span.out_.offset_ * scale,
                        q.x() - dx * span.in_.weight_,
                        q.y() - span.in_.offset_ * scale,
                        q.x(),
                        q.y());
                }
                at = it;
                p  = q;
            }
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setStrokeWidth(current ? 1.55f : 1.15f);
            pen.setColor(color);
            c.drawPath(path.detach(), pen);
            pen.setStyle(SkPaint::kFill_Style);
            if (j == focus && f >= 0 && !IsKeyDrag(pressed_)) {
                const SkPoint center{X(f), CurveY(keys.at(f).value_)};
                for (bool incoming : {true, false}) {
                    if (const auto grip = HandlePos(incoming)) {
                        const auto target = incoming ? Target::TANGENT_LEFT : Target::TANGENT_RIGHT;
                        const float radius = 3.1f + heat(target) * 1.1f;
                        Glyph(c, {center, *grip}, 1.1f, SkColorSetA(kInk, 170));
                        pen.setColor(kBarFill);
                        c.drawCircle(grip->x(), grip->y(), radius + 1.4f, pen);
                        pen.setColor(Blend(kInk, kKey, heat(target)));
                        c.drawCircle(grip->x(), grip->y(), radius, pen);
                        if (!over(target)) {
                            pen.setColor(kChip);
                            c.drawCircle(grip->x(), grip->y(), radius - 1.35f, pen);
                        }
                    }
                }
            }
            SkPoint previous{-1000, -1000};
            for (auto it = begin; it != last; ++it) {
                const auto q = pos(it);
                if (q.x() < gutter - 8 || q.x() > w + 8) {
                    continue;
                }
                const bool selected = preview ? projected[it->first]
                                              : current && chosen_.contains({active_, it->first});
                const bool hot      = it->first == hoveredKey && hotAxis == j;
                // Keep the full curve, but avoid stacking indistinguishable markers.
                if (!hot && !selected && it->first != frame_ && q.x() - previous.x() < 5 &&
                    std::abs(q.y() - previous.y()) < 5 && std::next(it) != last) {
                    continue;
                }
                previous = q;
                keyMarker(q.x(), q.y(), selected ? kKey : color, selected, hot);
            }
        };
        for (int j = 0; j < 3; ++j) {
            if (j != focus) {
                paintCurve(j);
            }
        }
        if (focus >= 0) {
            paintCurve(focus);
        }
        c.restore();
    }
    if (pressed_ == Target::BOX) {
        const auto rect =
            SkRect::MakeLTRB(down_.x(), down_.y(), cursor_.x(), cursor_.y()).makeSorted();
        pen.setColor(SkColorSetA(kHead, 64));
        c.drawRect(rect, pen);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(1);
        pen.setColor(kHead);
        c.drawRect(rect, pen);
    }
    c.restore();
}
}
