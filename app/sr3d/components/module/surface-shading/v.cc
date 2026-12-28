/**
 * @file v.cc
 * @brief Switch between face normals and angle-limited corner normals without changing topology.
 */

#include "v.h"

#include "../button/v.h"
#include "../inspector-reveal/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include "../section-header/v.h"
#include "../transform-field/v.h"
#include "app/sr3d/event/shading-preview.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the two choices visible even while the angle editor is closed.
 * @param state Current mesh selection and per-object values.
 * @param send Window action publisher.
 * @return The section for the property rail.
 */
Node ShadingCell(const State& state, const Dispatch& send) {
    const auto shading   = state.objects_[state.active_].shading_;
    const bool enabled   = state.CanShadeSelection();
    bool       sameMode  = true;
    bool       sameAngle = true;
    for (int i : state.selected_objects_) {
        const auto& other = state.objects_[i].shading_;
        sameMode &= other.automatic_ == shading.automatic_;
        sameAngle &= other.angle_ == shading.angle_;
    }
    const auto option = [&](bool automatic) {
        const bool selected = sameMode && automatic == shading.automatic_;
        const auto title    = automatic ? "@shadeAuto" : "@shadeFlat";
        const auto tip      = Translate(automatic ? "@shadeAutoTip" : "@shadeFlatTip");
        return Button(
                   title,
                   Bind(send, Command::SHADE_MODE, int(automatic)),
                   automatic ? "shade-auto" : "shade-flat",
                   selected ? kBlue : "transparent")
            .Id(automatic ? "shade-auto" : "shade-flat")
            .Height(24)
            .Radius(5)
            .FontSize(kCaptionSize)
            .IconSize(14)
            .IconGap(4)
            .PaddingHorizontal(7)
            .Attr("accessibility-label", Translate(title) + " · " + tip)
            .Enabled(enabled);
    };
    auto panel = SectionSurface().Id("surface-shading");
    panel.Children(Row(4).Height(42).Children(
        SectionHeader("@surfaceShading", "shade-surface"),
        Row(2)
            .Padding(2)
            .Radius(7)
            .Background(Tone("#19191b", "#eef0f3"))
            .Children(option(false), option(true))));
    panel.Children(RevealBody(
        "shade-angle", Build::If(sameMode && shading.automatic_, [&] {
            return Build::Column().Children(
                SectionRule(),
                Build::Column()
                    .Attr("padding-top", 8)
                    .Attr("padding-bottom", 10)
                    .Children(Row(7).Height(28).Children(
                        Label(sameAngle ? "@shadeLimit" : "@shadeMixed", kBodySize, kMuted),
                        Build::Column()
                            .Height(28)
                            .Grow(1)
                            .Attr("flex-basis", 0)
                            .OnCreate<UI::ElementGroup>([angle = shading.angle_, send, enabled](
                                                            UI::ElementGroup& host) {
                                auto field = std::make_shared<TransformField>(
                                    "shade-angle", Translate("@shadeLimit"));
                                host.AddChild(field);
                                field->BindInteger(
                                    angle,
                                    0,
                                    SurfaceShading::kMaximum,
                                    "°",
                                    [send](float next) { send(Command::SHADE_ANGLE, int(next)); },
                                    10);
                                field->SetEnabled(enabled);
                            }),
                        Glyph(
                            "rotate-ccw",
                            "@reset",
                            Bind(send, Command::SHADE_ANGLE, SurfaceShading::kDefault))
                            .Id("shade-reset")
                            .Width(24)
                            .Height(26)
                            .IconSize(14)
                            .Enabled(
                                enabled &&
                                (!sameAngle || shading.angle_ != SurfaceShading::kDefault)))));
        })));
    return panel;
}

/**
 * @brief Hold only a weak publisher. Rebuilding the panel releases its preview callback.
 * @param root Mounted view hierarchy.
 * @param state Snapshot used to identify stale gestures.
 * @param events Owning document's publisher.
 */
void BindShading(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events) {
    const auto field = std::dynamic_pointer_cast<TransformField>(root.FindViewById("shade-angle"));
    if (field && field->IsEnabled()) {
        field->SetScalarPreview(
            [active = state.active_, weak = std::weak_ptr(events)](std::optional<int> value) {
                if (auto bus = weak.lock()) {
                    bus->Publish(ShadingPreview{active, value});
                }
            });
    }
}

}
