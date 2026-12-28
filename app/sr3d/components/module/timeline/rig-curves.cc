/** @file rig-curves.cc
 * @brief Interactive FK channels in the same coordinate system as the action sheet.
 */
#include "rig-sheet.h"
#include "../base/base.h"
#include "components/ui/backend/system-fonts.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkTypeface.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace XOS::Sr3d::Detail {
namespace {
constexpr std::array<SkColor, 3> darkAxis{0xfffa8494, 0xff94cf7c, 0xff72adff};
constexpr std::array<SkColor, 3> lightAxis{0xffbd3047, 0xff318040, 0xff1468d1};

std::string FormatNumber(double value) {
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.4g", value);
    return buffer;
}
}

void RigSheet::FitCurves() {
    if (!rig_->curves_) {
        return;
    }
    if (channel_ < 3 && rig_->Connected()) {
        channel_ = 3;
    }
    low_  = 1.e100;
    high_ = -low_;
    for (const auto& point : (*rig_->curves_)[channel_]) {
        low_  = std::min(low_, point.value_ + std::min({0., point.in_.y, point.out_.y}));
        high_ = std::max(high_, point.value_ + std::max({0., point.in_.y, point.out_.y}));
    }
    if (low_ > high_) {
        low_ = high_ = rig_->channels_[channel_];
    }
    double margin = std::max(channel_ >= 6 ? .1 : 1., (high_ - low_) * .22);
    low_ -= margin;
    high_ += margin;
}

float RigSheet::Y(double value) const {
    return lanes + 8 +
           float((high_ - value) / (high_ - low_)) * std::max(1.f, height_ - lanes - 16);
}

bool RigSheet::CurvePointer(const UI::PointerEvent& e) {
    using Type   = UI::PointerEvent::Type;
    using Button = UI::PointerEvent::Button;
    if (e.type_ == Type::SCROLL || drag_ == Drag::SEEK || drag_ == Drag::PAN ||
        drag_ == Drag::RANGE) {
        return false;
    }
    float x = e.x_, y = e.y_;
    auto& curve = (*rig_->curves_)[channel_];
    if (e.type_ == Type::DOWN) {
        if (e.button_ != Button::PRIMARY) {
            return false;
        }
        if (x < label_ && y >= lanes) {
            float size = (height_ - lanes) / float(rig_->Connected() ? 6 : 9);
            channel_   = std::clamp(int((y - lanes) / size) + (rig_->Connected() ? 3 : 0), 0, 8);
            knot_      = -1;
            FitCurves();
            return true;
        }
        if (y < lanes) {
            return false;
        }
        Cancel();
        float best     = 8;
        int   selected = -1;
        handle_        = 0;
        for (int i = 0; i < int(curve.size()); ++i) {
            const auto& p   = curve[i];
            auto        hit = [&](float px, float py, int side) {
                auto d = std::hypot(x - px, y - py);
                if (d < best) {
                    best     = d;
                    selected = i;
                    handle_  = side;
                }
            };
            float px = X(p.frame_);
            if (knot_ == p.frame_) {
                if (i > 0) {
                    hit(px + (X(curve[i - 1].frame_) - px) * p.in_.x, Y(p.value_ + p.in_.y), -1);
                }
                if (i + 1 < int(curve.size())) {
                    hit(px + (X(curve[i + 1].frame_) - px) * p.out_.x, Y(p.value_ + p.out_.y), 1);
                }
            }
            hit(px, Y(p.value_), 0);
        }
        if (selected < 0) {
            knot_ = -1;
            drag_ = Drag::SEEK;
            Send({RigOp::SEEK, Time(x)});
            return true;
        }
        anchor_  = selected;
        preview_ = curve[selected];
        knot_    = preview_.frame_;
        drag_    = Drag::CURVE;
        down_    = cursor_;
        if (!handle_) {
            Send({RigOp::SEEK, knot_});
        }
        return true;
    }
    if (drag_ != Drag::CURVE) {
        return true;
    }
    if (unsigned(anchor_) >= curve.size() || curve[anchor_].frame_ != knot_) {
        Cancel();
        return true;
    }
    if (e.type_ == Type::MOVE && (curve_changed_ || SkPoint::Distance(down_, cursor_) > 1)) {
        MoveCurve(e.extend_selection_);
    }
    if (e.type_ == Type::UP) {
        FinishCurve();
    }
    return true;
}

void RigSheet::MoveCurve(bool precise) {
    auto&       curve    = rig_->curves_->at(channel_);
    const auto& original = curve[anchor_];
    preview_             = original;
    auto dx              = cursor_.x() - down_.x();
    auto dy = (down_.y() - cursor_.y()) * (high_ - low_) / std::max(1.f, height_ - lanes - 16);
    if (precise) {
        dy *= .1;
    }
    if (handle_ && unsigned(anchor_ + handle_) < curve.size()) {
        auto& h     = handle_ < 0 ? preview_.in_ : preview_.out_;
        auto  width = X(curve[anchor_ + handle_].frame_) - X(knot_);
        if (std::abs(width) > .001f) {
            h.x = std::clamp(h.x + dx / width, .01, .99);
        }
        h.y += dy;
        if (channel_ >= 6) {
            h.y = std::max(.001 - preview_.value_, h.y);
        }
        preview_.bezier_ = true;
        curve_changed_   = true;
        return;
    }
    int frame = Time(X(knot_) + dx);
    if (!number_.empty()) {
        double n = std::clamp(std::strtod(number_.c_str(), nullptr), -10000., 10000.);
        frame    = curve_axis_ == 1 ? knot_ : knot_ + int(std::round(n));
        dy       = curve_axis_ == 1 ? n : 0.;
    }
    if (curve_axis_ == 1) {
        frame = knot_;
    }
    if (curve_axis_ != 0) {
        preview_.value_ += dy;
    }
    if (channel_ >= 6) {
        preview_.value_ = std::max(.001, preview_.value_);
    }
    preview_.frame_ = std::clamp(frame, 0, rig_->end_);
    blocked_        = frame != preview_.frame_ || (duplicate_ && frame == knot_) ||
               (frame != knot_ && std::ranges::binary_search(curve, frame, {}, &RigKnot::frame_));
    curve_changed_ = frame != knot_ || preview_.value_ != original.value_;
}

void RigSheet::FinishCurve() {
    if (curve_changed_ && !blocked_) {
        RigRequest q{RigOp::EDIT_CURVE, knot_, preview_.value_};
        q.pivot_      = preview_.frame_;
        q.axis_       = channel_;
        q.modifier_   = duplicate_ ? 3 : 0;
        q.local_axis_ = preview_.bezier_;
        q.delta_      = {preview_.in_, 0};
        q.factors_    = {preview_.out_, 0};
        knot_         = preview_.frame_;
        Send(q);
    }
    Cancel();
}

void RigSheet::DrawCurves(SkCanvas& c) {
    const auto&         v      = *rig_;
    const bool          light  = CurrentPalette().light_;
    const auto&         colors = light ? lightAxis : darkAxis;
    const auto          accent = colors[channel_ % 3];
    const auto          text   = light ? 0xff465167 : 0xffc6cbd6;
    const auto          grid   = light ? 0x17000000 : 0x17ffffff;
    static const SkFont font(
        UI::GetSystemFontManager()->matchFamilyStyleCharacter(
            nullptr, SkFontStyle(), nullptr, 0, 0x9aa8),
        11);
    SkPaint pen;
    pen.setAntiAlias(true);
    auto label = [&](const std::string& s, float x, float y, SkColor color) {
        pen.setColor(color);
        c.drawString(s.c_str(), x, y, font, pen);
    };
    c.save();
    c.clipRect(SkRect::MakeLTRB(0, lanes, label_ - 1, height_));
    const int                        first  = v.Connected() ? 3 : 0;
    float                            size   = (height_ - lanes) / float(9 - first);
    const std::array<std::string, 3> titles = {
        Translate("@timePosition"), Translate("@timeRotation"), Translate("@timeScale")};
    int selected = drag_ == Drag::CURVE ? preview_.frame_ : knot_;
    for (int n = first; n < 9; ++n) {
        float top = lanes + size * (n - first), mid = top + size / 2;
        bool  active = channel_ == n;
        if (active) {
            pen.setColor(light ? 0x171376eb : 0x334577ba);
            c.drawRect(SkRect::MakeXYWH(0, top, label_, size), pen);
        }
        pen.setColor(colors[n % 3]);
        c.drawRoundRect(SkRect::MakeXYWH(7, mid - 4, 3, 8), 1, 1, pen);
        auto title = titles[n / 3] + " " + char('X' + n % 3);
        label(title, 15, mid + 4, active ? accent : text);
        if (label_ > 128) {
            label(
                FormatNumber(active && drag_ == Drag::CURVE ? preview_.value_ : v.channels_[n]),
                label_ - 45,
                mid + 4,
                active ? accent : text);
        }
    }
    c.restore();
    c.save();
    c.clipRect(SkRect::MakeLTRB(label_, lanes, width_, height_));
    float start = label_ + pad, end = width_ - pad;
    pen.setStrokeWidth(1);
    double desired = (high_ - low_) / 5;
    double base    = std::pow(10., std::floor(std::log10(desired)));
    double step    = base * (desired <= base       ? 1
                             : desired <= 2 * base ? 2
                             : desired <= 5 * base ? 5
                                                   : 10);
    for (int n = 0; n <= 6; ++n) {
        double value = (std::ceil(low_ / step) + n) * step;
        if (value > high_) {
            break;
        }
        float y = Y(value);
        pen.setColor(grid);
        c.drawLine(start, y, end, y, pen);
        label(FormatNumber(value), start + 6, y - 3, light ? 0x99717b89 : 0x998d9aad);
    }
    if (low_ < 0 && high_ > 0) {
        pen.setColor(light ? 0x38000000 : 0x38ffffff);
        c.drawLine(start, Y(0), end, Y(0), pen);
    }
    const auto& channel = (*v.curves_)[channel_];
    // Reorder only when the preview crosses a neighbour or creates a new key.
    std::vector<RigKnot> reordered;
    if (drag_ == Drag::CURVE &&
        (duplicate_ || (anchor_ > 0 && preview_.frame_ < channel[anchor_ - 1].frame_) ||
         (anchor_ + 1 < int(channel.size()) && preview_.frame_ > channel[anchor_ + 1].frame_))) {
        reordered = channel;
        if (!duplicate_) {
            reordered.erase(reordered.begin() + anchor_);
        }
        reordered.insert(
            std::ranges::lower_bound(reordered, preview_.frame_, {}, &RigKnot::frame_), preview_);
    }
    const auto& points = reordered.empty() ? channel : reordered;
    auto        get    = [&](size_t i) -> const RigKnot& {
        return reordered.empty() && drag_ == Drag::CURVE && int(i) == anchor_ ? preview_
                                                                                        : points[i];
    };
    if (points.empty()) {
        label(Translate("@timeInsert"), start + 64, Y((low_ + high_) * .5), text);
        c.restore();
        return;
    }
    SkPathBuilder path;
    path.moveTo(start, Y(get(0).value_));
    path.lineTo(X(get(0).frame_), Y(get(0).value_));
    for (size_t i = 1; i < points.size(); ++i) {
        const auto &a = get(i - 1), &b = get(i);
        float       x = X(a.frame_), x2 = X(b.frame_), d = x2 - x;
        if (a.mode_ == 1) {
            path.lineTo(x2, Y(a.value_));
            path.lineTo(x2, Y(b.value_));
        } else if (a.bezier_ || b.bezier_ || a.mode_ == 2) {
            auto slope = a.mode_ == 0 ? (b.value_ - a.value_) / 3 : 0.;
            path.cubicTo(
                x + a.out_.x * d,
                Y(a.value_ + (a.bezier_ ? a.out_.y : slope)),
                x2 - b.in_.x * d,
                Y(b.value_ + (b.bezier_ ? b.in_.y : -slope)),
                x2,
                Y(b.value_));
        } else {
            path.lineTo(x2, Y(b.value_));
        }
    }
    path.lineTo(end, Y(get(points.size() - 1).value_));
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.8);
    pen.setColor(blocked_ ? 0xffe34d62 : accent);
    c.drawPath(path.detach(), pen);
    pen.setStyle(SkPaint::kFill_Style);
    for (int i = 0; i < int(points.size()); ++i) {
        const auto& p = get(i);
        float       x = X(p.frame_), y = Y(p.value_);
        bool        hot = selected == p.frame_;
        if (hot) {
            for (int side : {-1, 1}) {
                if (unsigned(i + side) >= points.size()) {
                    continue;
                }
                auto  h  = side < 0 ? p.in_ : p.out_;
                float px = x + (X(get(i + side).frame_) - x) * h.x, py = Y(p.value_ + h.y);
                pen.setStrokeWidth(1);
                pen.setColor(text);
                c.drawLine(x, y, px, py, pen);
                c.drawCircle(px, py, 3.4f, pen);
            }
        }
        pen.setColor(light ? 0xffffffff : 0xff202125);
        c.drawCircle(x, y, hot ? 6.f : 4.7f, pen);
        pen.setColor(hot ? text : accent);
        c.drawCircle(x, y, hot ? 4.6f : 3.4f, pen);
    }
    c.restore();
}
}
