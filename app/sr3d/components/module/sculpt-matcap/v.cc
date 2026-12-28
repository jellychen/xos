/**
 * @file v.cc
 * @brief Preview the same material captures used by the sculpt renderer.
 */
#include "v.h"
#include "../section/v.h"
#include "components/ui/backend/key-event.h"
#include "app/sr3d/model/surface/inspection-map.h"
#include "include/core/SkBitmap.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include <algorithm>
#include <chrono>

namespace XOS::Sr3d::Detail {
namespace {
std::string Name(int index) {
    return index < 0 ? Translate("@renderNormal") : Translate("@matcap" + std::to_string(index));
}

sk_sp<SkImage> Thumbnail(int index) {
    if (index < int(kMatcaps.size())) {
        return LoadMatcap(index);
    }
    static thread_local std::array<sk_sp<SkImage>, kSurfaceMatcaps> images;
    auto&                                                           image = images[index];
    if (!image) {
        constexpr int side = 96;
        const auto    map  = InspectionMap(index, side);
        SkBitmap      bitmap;
        if (!bitmap.tryAllocPixels(
                SkImageInfo::Make(side, side, kRGBA_8888_SkColorType, kOpaque_SkAlphaType))) {
            return {};
        }
        for (int i = 0; i < side; ++i) {
            std::copy_n(
                map.pixels_.data() + 4 * i * side,
                4 * side,
                static_cast<uint8_t*>(bitmap.getAddr(0, i)));
        }
        bitmap.setImmutable();
        image = bitmap.asImage();
    }
    return image;
}

/** @brief Keep preview requests transient. Only a completed click changes document state. */
template <bool surface>
class Swatches final : public UI::Element {
    static constexpr int kCount   = surface ? kSurfaceMatcaps : int(kMatcaps.size());
    static constexpr int kColumns = surface ? 4 : kCount;
    static constexpr int kRows    = kCount / kColumns;

public:

    /**
     * @brief Keep material previews separate from committed selections.
     * @param choice Current material index.
     * @param send Window action sink.
     * @param animate Enable the short hover transition when motion is allowed.
     */
    Swatches(int choice, Dispatch send, bool animate)
        : selected_(choice), send_(std::move(send)), animate_(animate) {
        SetSize("100%", "100%");
        SetFocusable(true);
        SetCursorStyle("pointer");
        SetAttribute(
            "accessibility-label",
            Translate(surface ? "@surfaceShading" : "@sculptMaterial") + " · " + Name(choice));
        for (int i = 0; i < kCount; ++i) {
            images_[i] = Thumbnail(i);
        }
    }

    void BindCaption(UI::Element& label) {
        caption_ = label.weak_from_this();
    }

private:

    using Clock = UI::Window::Clock;

    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        SkPaint ring;
        ring.setAntiAlias(true);
        ring.setStyle(SkPaint::kStroke_Style);
        const float step = bounds.width() / kColumns;
        const float row  = bounds.height() / kRows;
        for (int i = 0; i < kCount; ++i) {
            const float x      = bounds.left() + step * (i % kColumns + .5f);
            const float y      = bounds.top() + row * (i / kColumns + .5f);
            const float r      = std::clamp((std::min(step, row) - 8) * .5f, 1.f, 18.f);
            const float size   = r + lift_[i] * 1.3f - (pressed_ == i && hover_ == i ? 1.25f : 0.f);
            const auto  target = SkRect::MakeLTRB(x - size, y - size, x + size, y + size);
            if (images_[i]) {
                canvas.save();
                canvas.clipRRect(SkRRect::MakeOval(target), true);
                canvas.drawImageRect(
                    images_[i], target, SkSamplingOptions(SkFilterMode::kLinear), nullptr);
                canvas.restore();
            }
            if (i == selected_ || lift_[i] > 0) {
                ring.setColor(
                    i == selected_
                        ? 0xff4898ff
                        : SkColorSetA(SK_ColorWHITE, static_cast<U8CPU>(179 * lift_[i])));
                ring.setStrokeWidth(i == selected_ ? 2.f : 1.f);
                canvas.drawCircle(x, y, r + 3, ring);
            }
        }
    }

    void Preview(int index) {
        if (preview_ == index) {
            return;
        }
        preview_ = index;
        if (auto caption = caption_.lock()) {
            caption->SetTextContent(
                index < 0 ? Name(selected_) : Name(index) + " · " + Translate("@matcapHover"));
        }
        send_(Command::MATCAP_PREVIEW, index);
    }

    /**
     * @brief Start from the current presentation even if another ball is still settling.
     * @param index New hovered ball, or -1 on leave.
     */
    void Hover(int index) noexcept {
        hover_    = index;
        start_    = lift_;
        onset_    = Clock::now();
        deadline_ = index < 0 ? onset_ : onset_ + std::chrono::milliseconds(90);
        if (!animate_) {
            lift_.fill(0);
            if (index >= 0) {
                lift_[index] = 1;
            }
        }
        SetFrameUpdatesEnabled(true);
        Invalidate();
    }

    /**
     * @brief Ease only the swatches. Delay costly scene previews until the pointer rests.
     * @param now Current frame time.
     * @return Whether another frame is needed.
     */
    bool OnFrame(Clock::time_point now) override {
        const float phase =
            animate_
                ? std::clamp(std::chrono::duration<float>(now - onset_).count() / .125f, 0.f, 1.f)
                : 1.f;
        if (animate_) {
            const float tail = 1.f - phase;
            for (int i = 0; i < kCount; ++i) {
                const float end = hover_ == i ? 1.f : 0.f;
                lift_[i]        = end + (start_[i] - end) * tail * tail * tail;
            }
            Invalidate();
        }
        if (now >= deadline_) {
            Preview(hover_ == selected_ ? -1 : hover_);
        }
        const bool running = now < deadline_ || phase < 1;
        if (!running) {
            SetFrameUpdatesEnabled(false);
        }
        return running;
    }

    void OnPointerLeave() noexcept override {
        Hover(-1);
    }

    void Choose(int index) {
        if (index >= 0 && index < kCount && images_[index] && index != selected_) {
            send_(surface ? Command::SURFACE_MATCAP : Command::SCULPT_MATCAP, index);
        } else {
            Hover(-1);
            Preview(-1);
        }
    }

    bool OnPointer(const UI::PointerEvent& event) override {
        using Type = UI::PointerEvent::Type;
        if (event.type_ == Type::SCROLL) {
            return false;
        }
        if (event.type_ == Type::CANCEL) {
            pressed_ = -1;
            OnPointerLeave();
            return true;
        }
        const auto rect = SkRect::MakeWH(GetBounds().width(), GetBounds().height());
        const int  index =
            rect.contains(event.x_, event.y_)
                 ? std::min(kRows - 1, int(event.y_ * kRows / rect.height())) * kColumns +
                      std::min(kColumns - 1, int(event.x_ * kColumns / rect.width()))
                 : -1;
        if (index != hover_) {
            Hover(index >= 0 && images_[index] ? index : -1);
        }
        if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY) {
            pressed_ = index;
            Invalidate();
            return true;
        }
        if (event.type_ == Type::UP && pressed_ >= 0) {
            Invalidate();
            if (std::exchange(pressed_, -1) == index) {
                Choose(index);
            }
            return true;
        }
        return pressed_ >= 0;
    }

    bool OnKeyInput(const UI::KeyEvent& key) override {
        if (!key.pressed_) {
            return false;
        }
        if constexpr (surface) {
            if (key.symbol_ == 0xff52 || key.symbol_ == 0xf700 || key.symbol_ == 0xff54 ||
                key.symbol_ == 0xf701) {
                bool up = key.symbol_ == 0xff52 || key.symbol_ == 0xf700;
                Choose(
                    selected_ < 0 ? 0
                                  : (selected_ + kCount + (up ? -kColumns : kColumns)) % kCount);
                return true;
            }
        }
        switch (key.symbol_) {
        case 27:
        case 0xff1b: OnPointerLeave(); break;
        case 0xff51:
        case 0xf702: Choose(selected_ < 0 ? kCount - 1 : (selected_ + kCount - 1) % kCount); break;
        case 0xff53:
        case 0xf703: Choose((selected_ + 1) % kCount); break;
        case 0xff50:
        case 0xf729: Choose(0); break;
        case 0xff57:
        case 0xf72b: Choose(kCount - 1); break;
        default:     return false;
        }
        return true;
    }

    int                                selected_;
    Dispatch                           send_;
    std::weak_ptr<UI::Element>         caption_;
    std::array<sk_sp<SkImage>, kCount> images_;
    int                                hover_   = -1;
    int                                pressed_ = -1;
    int                                preview_ = -1;
    bool                               animate_;
    std::array<float, kCount>          start_{};
    std::array<float, kCount>          lift_{};
    Clock::time_point                  onset_{};
    Clock::time_point                  deadline_{};
};
}

Node SurfaceMatcaps(const State& state, const Dispatch& send) {
    const auto index    = state.surface_.view_.matcap_;
    auto       swatches = std::make_shared<Swatches<true>>(index, send, state.animate_);
    swatches->SetAttribute("id", "cad-matcaps");
    return Build::Column().Children(
        Build::Column().Height(126).OnCreate<UI::ElementGroup>(
            [swatches](UI::ElementGroup& parent) { parent.AddChild(swatches); }),
        Row(5).Height(28).Children(
            Label(Name(index), kCaptionSize)
                .Grow(1)
                .Attr("text-overflow", "ellipsis")
                .OnCreate<UI::Element>(
                    [swatches](UI::Element& label) { swatches->BindCaption(label); }),
            Label("@matcapScope", kCaptionSize, kMuted)
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis"),
            Glyph("rotate-ccw", "@reset", Bind(send, Command::SURFACE_MATCAP, -1))
                .Id("cad-matcap-reset")
                .Width(25)
                .Height(25)
                .IconSize(14)
                .Enabled(index >= 0)));
}

Node SculptMatcap(const State& state, const Dispatch& send) {
    auto swatches = std::make_shared<Swatches<false>>(state.matcap_, send, state.animate_);
    auto options  = Row(5).Children(
        Label("MatCap", kCaptionSize, kMuted),
        Glyph("rotate-ccw", "@matcapReset", Bind(send, Command::SCULPT_MATCAP, 0))
            .Width(25)
            .Height(25)
            .IconSize(14)
            .Enabled(state.matcap_ != 0));
    auto body = Build::Column().Children(
        Build::Column().Height(46).OnCreate<UI::ElementGroup>(
            [swatches](UI::ElementGroup& parent) { parent.AddChild(swatches); }),
        Row(5).Height(27).Children(
            Label(Name(state.matcap_), kCaptionSize)
                .OnCreate<UI::Element>(
                    [swatches](UI::Element& label) { swatches->BindCaption(label); }),
            Space(),
            Icon("eye", 13),
            Label("@matcapScope", kCaptionSize, kMuted)
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis")));
    return Section("@sculptMaterial", "sculpt-matcap", std::move(body), std::move(options))
        .Id("sculpt-matcap");
}
}
