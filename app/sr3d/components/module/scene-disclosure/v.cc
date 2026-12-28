/**
 * @file v.cc
 * @brief Rotate one vector glyph without changing its hit box or moving the branch.
 */

#include "v.h"
#include "../action-layer/v.h"
#include "components/ui/view/controller/basic/svg.h"
#include <algorithm>
#include "../layout/v.h"

#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {

/** @brief The root reserves id zero. Folder ids survive renames and moves. */
std::string ArrowId(SceneId id) {
    return "scene-chevron-" + std::to_string(id);
}

SceneChevron::SceneChevron(SceneId id, bool expanded) : target_(expanded ? 90.f : 0.f) {
    SetSize("100%", "100%");
    SetAttribute("id", ArrowId(id));
    const auto color = id ? PaintTone(0xffb0b1b7, 0xff545b66) : CurrentPalette().glyph_;
    auto       icon  = std::make_shared<UI::SvgView>();
    icon->SetSize("100%", "100%");
    static_cast<void>(icon->SetSvg(LoadIconSource("chevron-right", color)));
    AddChild(std::move(icon));
    SetTransform(SkMatrix::RotateDeg(target_));
}

void SceneChevron::TurnFrom(float degrees) {
    const auto distance = std::abs(degrees - target_);
    if (distance < .1f) {
        return;
    }
    start_    = degrees;
    duration_ = std::chrono::duration<float>(.075f + .075f * distance / 90);
    began_    = Clock::now();
    SetTransform(SkMatrix::RotateDeg(start_));
    SetFrameUpdatesEnabled(true);
    Invalidate();
}

bool SceneChevron::OnFrame(Clock::time_point now) {
    if (duration_.count() <= 0) {
        return false;
    }
    const auto  time = std::chrono::duration<float>(now - began_);
    const float t =
        GetWindowAppearance().reduced_motion_ ? 1.f : std::clamp(time / duration_, 0.f, 1.f);
    const float tail = 1 - t;
    SetTransform(SkMatrix::RotateDeg(std::lerp(target_, start_, tail * tail * tail)));
    if (t >= 1) {
        duration_ = {};
        SetFrameUpdatesEnabled(false);
    }
    return t < 1;
}

/** @brief Declare the correct resting angle even when no motion is requested. */
Node SceneDisclosure(SceneId id, Key name, bool expanded, const Click& activate) {
    auto arrow = Build::Column().Width(12).Height(12).OnCreate<UI::ElementGroup>(
        [id, expanded](UI::ElementGroup& host) {
            host.AddChild(std::make_shared<SceneChevron>(id, expanded));
        });
    return Row(0)
        .Width(18)
        .Height(22)
        .Attr("justify-content", "center")
        .Children(
            std::move(arrow),
            ActionLayer(name, activate)
                .Id(id ? "tree-toggle-" + std::to_string(id) : "tree-toggle")
                .Radius(5));
}

/** @brief Rebind the new SVG at the outgoing angle before the first paint. */
void TurnDisclosure(const UI::Element& previous, UI::Element& current, bool animate) {
    if (!animate) {
        return;
    }
    const auto  pose = previous.GetTransform();
    const float angle =
        std::atan2(pose.getSkewY(), pose.getScaleX()) * 180.f / std::numbers::pi_v<float>;
    if (auto* arrow = dynamic_cast<SceneChevron*>(&current)) {
        arrow->TurnFrom(angle);
    }
}
}
