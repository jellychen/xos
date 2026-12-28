/** @file drop-chart.cc
 *  @brief Inspect the last two trials on one shared time and height scale.
 */
#include "v.h"
#include "common/format/format.h"
#include "components/ui/backend/system-fonts.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkTypeface.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
constexpr float   kHeight = 68, kInset = 4;
constexpr SkColor kLive = 0xff88bfff, kPrior = 0xffb4b5bc;
using Clock = UI::Window::Clock;

class DropChart final : public UI::Element {
public:

    explicit DropChart(bool animate) : animate_(animate) {
        SetAttribute("id", "physics-trace");
        SetAttribute("accessibility-label", Translate("@physicsTrace"));
        SetClipToOutline(true);
        SetSize("100%", "0");
        SetFrameUpdatesEnabled(false);
    }

    void Update(const DropTrace& trace) {
        const bool show = trace.current_.last_ >= 0;
        if (show) {
            trace_ = trace;
        }
        // Rebinding a slider or switching modes must not replay the opening animation.
        if (show != visible_) {
            visible_         = show;
            cursor_          = -1;
            start_           = Clock::now();
            from_            = reveal_;
            const bool tween = bound_ && animate_ && !GetWindowAppearance().reduced_motion_;
            SetFrameUpdatesEnabled(tween);
            if (!tween) {
                reveal_ = float(show);
            }
            // Empty elements do not receive native display callbacks.
            SetHeight(std::max(show ? 1.f : 0.f, reveal_ * kHeight));
        }
        bound_ = true;
        Invalidate();
    }

private:

    bool OnFrame(Clock::time_point now) override {
        const float age = std::chrono::duration<float>(now - start_).count();
        const float t   = std::clamp(age / (visible_ ? .18f : .13f), 0.f, 1.f);
        reveal_         = std::lerp(float(visible_), from_, (1 - t) * (1 - t) * (1 - t));
        SetHeight(t < 1 ? std::max(1.f, std::round(kHeight * reveal_)) : kHeight * reveal_);
        SetFrameUpdatesEnabled(t < 1);
        Invalidate();
        return t < 1;
    }

    bool OnPointer(const UI::PointerEvent& event) override {
        using Type = UI::PointerEvent::Type;
        if (!visible_ ||
            (event.type_ != Type::MOVE && event.type_ != Type::DOWN && event.type_ != Type::UP)) {
            return false;
        }
        const float w = std::max(1.f, GetBounds().width() - 2 * kInset);
        const int   next =
            int(std::round(std::clamp((event.x_ - kInset) / w, 0.f, 1.f) * DropCurve::kTicks));
        if (cursor_ != next) {
            cursor_ = next;
            Invalidate();
        }
        return true;
    }

    void OnPointerLeave() noexcept override {
        cursor_ = -1;
        Invalidate();
    }

    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const auto& current  = trace_.current_;
        const auto& previous = trace_.previous_;
        if (current.last_ < 0 || bounds.width() < 2 * kInset) {
            return;
        }
        // The full one-second domain remains fixed while samples arrive.
        const bool  compare = previous.last_ >= 0;
        const int   tick    = cursor_ < 0 ? current.last_ : std::min(cursor_, current.last_);
        const float width   = bounds.width();
        const auto x = [&](int i) { return kInset + (width - 2 * kInset) * i / DropCurve::kTicks; };
        float      low = 0, high = 0;
        for (const auto* curve : {&current, &previous}) {
            for (int i = 0; i <= curve->last_; ++i) {
                low  = std::min(low, curve->z_[i]);
                high = std::max(high, curve->z_[i]);
            }
        }
        const auto y = [&](float z) { return 63 - 38 * ((z - low) / std::max(.01f, high - low)); };

        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        pen.setStrokeJoin(SkPaint::kRound_Join);
        pen.setColor(0xff48494f);
        pen.setStrokeWidth(.7f);
        canvas.drawLine(kInset, y(0), width - kInset, y(0), pen);
        for (int j = 0; j <= 4; ++j) {
            float tx = x(j * DropCurve::kTicks / 4);
            canvas.drawLine(tx, 61, tx, 65, pen);
        }

        const auto stroke = [&](const DropCurve& curve, SkColor color, bool ghost) {
            SkPathBuilder path;
            for (int i = 0; i <= curve.last_; ++i) {
                if (!i || (ghost && i % 4 == 0)) {
                    path.moveTo(x(i), y(curve.z_[i]));
                } else {
                    path.lineTo(x(i), y(curve.z_[i]));
                }
            }
            pen.setColor(color);
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setStrokeWidth(ghost ? 1.05f : 1.45f);
            canvas.drawPath(path.detach(), pen);
            pen.setStyle(SkPaint::kFill_Style);
        };
        if (compare) {
            stroke(previous, 0xff898b96, true);
        }
        stroke(current, kLive, false);
        if (cursor_ >= 0) {
            pen.setColor(0x80acb4c1);
            pen.setStrokeWidth(.8f);
            canvas.drawLine(x(tick), 22, x(tick), 65, pen);
        }
        const auto mark = [&](float height, SkColor color) {
            pen.setColor(0xff222224);
            canvas.drawCircle(x(tick), y(height), 3.4f, pen);
            pen.setColor(color);
            canvas.drawCircle(x(tick), y(height), 2.35f, pen);
        };
        if (compare && cursor_ >= 0) {
            mark(previous.z_[tick], kPrior);
        }
        mark(current.z_[tick], kLive);

        static const SkFont latin(
            UI::GetSystemFontManager()->matchFamilyStyleCharacter(
                nullptr, SkFontStyle(), nullptr, 0, '0'),
            kCaptionSize);
        static const SkFont cjk(
            UI::GetSystemFontManager()->matchFamilyStyleCharacter(
                nullptr, SkFontStyle(), nullptr, 0, 0x9ad8),
            kCaptionSize);
        const auto text =
            [&](const std::string& str, float left, SkColor color, bool alignRight = false) {
                const auto& face = static_cast<unsigned char>(str.front()) >= 128 ? cjk : latin;
                const float length =
                    face.measureText(str.data(), str.size(), SkTextEncoding::kUTF8);
                pen.setColor(color);
                canvas.drawSimpleText(
                    str.data(),
                    str.size(),
                    SkTextEncoding::kUTF8,
                    alignRight ? left - length : left,
                    15,
                    face,
                    pen);
                return length;
            };
        const auto  elapsed = Common::Format("{:.2f} s", float(tick) / DropCurve::kTicks);
        const float right   = width - text(elapsed, width, kPrior, true) - 7;
        const float column  = compare ? right / 2 : right;
        const auto  label   = [&](const auto& name, float z, float left, SkColor color) {
            const auto value =
                std::abs(z) < 10000.f ? Common::Format("{:.1f}", z) : Common::Format("{:.3g}", z);
            const float length =
                latin.measureText(value.data(), value.size(), SkTextEncoding::kUTF8);
            const auto& face  = static_cast<unsigned char>(name.front()) >= 128 ? cjk : latin;
            const float title = face.measureText(name.data(), name.size(), SkTextEncoding::kUTF8);
            const bool  full  = length + title + 31 < column;
            if (title + length + 7 < column) {
                left += text(name, left, color) + 5;
            } else {
                pen.setColor(color);
                canvas.drawCircle(left + 3, 11, 2, pen);
                left += 10;
            }
            text(full ? value + " mm" : value, left, color);
        };
        label(latest_, current.z_[tick], 0, kLive);
        if (compare) {
            label(prior_, previous.z_[tick], column, kPrior);
        }
    }

    DropTrace         trace_;
    const std::string latest_ = Translate("@physicsCurrent");
    const std::string prior_  = Translate("@physicsPrevious");
    bool              animate_, visible_ = false, bound_ = false;
    int               cursor_ = -1;
    float             reveal_ = 0, from_ = 0;
    Clock::time_point start_{};
};
}

Node DropChartView(bool animate) {
    return Build::Column().OnCreate<UI::ElementGroup>(
        [animate](UI::ElementGroup& host) { host.AddChild(std::make_shared<DropChart>(animate)); });
}

std::function<void(const DropTrace&)> BindDropChart(UI::ElementGroup& root) {
    std::weak_ptr<DropChart> weak =
        std::dynamic_pointer_cast<DropChart>(root.FindViewById("physics-trace"));
    if (weak.expired()) {
        return {};
    }
    return [weak](const DropTrace& trace) {
        if (auto chart = weak.lock()) {
            chart->Update(trace);
        }
    };
}
}
