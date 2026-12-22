/** One typed playback path for fluent calls and declarative animations. */
#include "animation-builder.h"

#include "affine-interpolation.h"
#include "animation-values.h"
#include "view/attr/attributes.h"
#include "view/base/element.h"

#include <charconv>
#include <cmath>
#include <numbers>

namespace XOS::UI {
namespace {
constexpr auto kSpace = " \t\r\n\f";

std::string_view Trim(std::string_view text) noexcept {
    const auto first = text.find_first_not_of(kSpace);
    return first == text.npos ? std::string_view{} :
        text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

std::optional<int> ReadCount(std::string_view text) noexcept {
    if (text.empty()) return {};
    int value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value < 0) return {};
    return value;
}
}

AnimationBuilder& AnimationBuilder::Ease(std::string_view name) noexcept {
    if (name == "linear") return Ease(Easing{});
    if (name == "ease") return Ease(Easing::Ease());
    if (name == "in") return Ease(Easing::EaseIn());
    if (name == "out") return Ease(Easing::EaseOut());
    if (name == "in-out") return Ease(Easing::EaseInOut());
    if (name == "outCubic") return Ease(*Easing::CubicBezier(1. / 3, 1, 2. / 3, 1));
    if (name == "spring") return Spring();
    valid_ = false;
    return *this;
}

AnimationBuilder& AnimationBuilder::OnUpdate(std::function<void(double)> callback) {
    if (!callback) update_ = {};
    else update_ = [fn = std::move(callback)](Element&, double t) { fn(t); };
    return *this;
}

AnimationBuilder& AnimationBuilder::Value(
    double from, double to, std::function<void(double)> callback) {
    if (!std::isfinite(from) || !std::isfinite(to) || !callback) {
        valid_ = false;
        return *this;
    }
    update_ = [from, to, fn = std::move(callback)](Element&, double t) {
        fn(std::lerp(from, to, t));
    };
    return *this;
}

AnimationHandle AnimationBuilder::Play() const {
    auto target = target_.lock();
    if (!target || !valid_ || (scale_ && (!std::isfinite(*scale_) || *scale_ < 0)) ||
        (rotation_ && !std::isfinite(*rotation_))) return {};
    AnimationValues values;
    values.opacity_ = opacity_;
    values.width_ = width_;
    values.height_ = height_;
    std::optional<double> rotation;
    if (x_ || y_ || scale_ || rotation_) {
        auto transform = target->GetBaseTransform();
        if (rotation_) rotation = *rotation_ * (std::numbers::pi / 180.);
        if (rotation || scale_) {
            transform = Detail::AffineInterpolation::WithComponents(transform, scale_, rotation);
        }
        if (x_) transform.setTranslateX(*x_);
        if (y_) transform.setTranslateY(*y_);
        values.transform_ = transform;
    }
    const bool properties = opacity_ || width_ || height_ || values.transform_;
    if (properties ? !values.IsValid() : !update_) return {};
    Element::AnimationStep update;
    if (update_) {
        update = [fn = update_](Element& owner, double progress) {
            fn(owner, progress);
            owner.Invalidate();
        };
    }
    std::function<void(Element&)> done;
    if (complete_) done = [callback = complete_](Element&) { callback(); };
    const auto id = properties
        ? target->AnimateValues(values, options_, std::move(done), rotation, std::move(update))
        : target->Animate(options_, std::move(update), std::move(done));
    AnimationHandle handle(target_, id);
    if (state_) handle.OnState(state_);
    return handle;
}

bool AnimationBuilder::Parse(std::string_view text) noexcept {
    // Parse the whole declaration before acquiring an animation channel.
    text = Trim(text);
    while (!text.empty()) {
        const auto open = text.find('(');
        if (open == text.npos || !open) return false;
        const auto name = text.substr(0, open);
        text.remove_prefix(open + 1);
        const auto close = text.find(')');
        if (close == text.npos) return false;
        auto value = Trim(text.substr(0, close));
        text = Trim(text.substr(close + 1));
        if (name == "ease") {
            Ease(value);
        } else if (name == "alternate") {
            if (!value.empty()) return false;
            Alternate();
        } else if (name == "loop") {
            if (value.empty()) Loop();
            else if (const auto n = ReadCount(value)) Loop(*n);
            else return false;
        } else if (name == "duration" || name == "delay") {
            if (value.ends_with("ms")) value.remove_suffix(2);
            const auto ms = ReadCount(value);
            if (!ms) return false;
            if (name == "duration") Duration(*ms);
            else Delay(*ms);
        } else {
            const auto number = Detail::ParseNumber(value);
            if (!number) return false;
            if (name == "x") X(*number);
            else if (name == "y") Y(*number);
            else if (name == "opacity") Opacity(*number);
            else if (name == "scale") Scale(*number);
            else if (name == "rotate") Rotate(*number);
            else if (name == "width") Width(*number);
            else if (name == "height") Height(*number);
            else return false;
        }
        if (!valid_) return false;
    }
    return true;
}

AnimationHandle Element::Animate(std::string_view declaration) {
    auto group = Animate();
    return group.Parse(declaration) ? group.Play() : AnimationHandle{};
}

AnimationHandle Element::FadeIn(int ms) {
    // A fresh, opaque view fades from zero. On interruption continue from its current opacity.
    AnimationValues values;
    values.opacity_ = 1;
    if (opacity_ == 1) values.from_opacity_ = 0;
    if (weak_from_this().expired()) return {};
    const auto id = AnimateValues(values, {.duration_ = std::chrono::milliseconds(ms)}, {});
    if (HasAnimation(id) && values.from_opacity_) SetOpacity(0);
    return AnimationHandle(weak_from_this(), id);
}

}
