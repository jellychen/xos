/**
 * @file v.cc
 * @brief Edit generator dimensions without scaling existing scene nodes.
 */

#include "v.h"
#include "../section/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "../primitive-diagram/v.h"
#include "../transform-field/v.h"
#include "app/sr3d/event/primitive.h"

namespace XOS::Sr3d::Detail {

namespace {

/**
 * @brief Add a native step button over either end of a subdivision input.
 * @param send Window command route.
 * @param slot Zero-based parameter index.
 * @param direction Positive for increment.
 * @param enabled Whether the value can move further.
 * @return An edge-aligned transparent button.
 */
Node Step(const Dispatch& send, int slot, int direction, bool enabled) {
    const bool up = direction > 0;
    return Glyph(
               up ? "chevron-right" : "chevron-left",
               up ? "+" : "−",
               Bind(send, Command::STEP_PARAMETER, direction * (slot + 1)))
        .Attr("position", "absolute")
        .Attr(up ? "right" : "left", 0)
        .Attr("top", 0)
        .IconSize(12)
        .Width(21)
        .Height(26)
        .Enabled(enabled);
}

/**
 * @brief Place units inside the readout and arrows only on integer controls.
 * @param item Selected generator.
 * @param slot Zero-based parameter index.
 * @param send Window command route.
 * @return One native scrub and text field.
 */
Node Input(const SceneObject& item, int slot, const Dispatch& send) {
    const auto& spec  = *item.generator_;
    const auto  id    = "parameter-" + std::to_string(slot);
    const bool  count = spec.IsCount(slot);
    auto        field = Build::Column().Height(26);
    field.Children(Build::Column().Height(26).OnCreate<UI::ElementGroup>(
        [id, count, name = Translate(spec.Label(slot))](UI::ElementGroup& host) {
            auto control = std::make_shared<TransformField>(id, name);
            control->SetAttribute("padding-left", count ? "19" : "6");
            control->SetAttribute("padding-right", count ? "19" : "23");
            control->SetAttribute("corner-radius", "5");
            host.AddChild(control);
        }));
    if (count) {
        field.Children(
            Step(send, slot, -1, !item.locked_ && spec.values_[slot] > 4),
            Step(send, slot, 1, !item.locked_ && spec.values_[slot] < 192));
    } else {
        field.Children(Label("mm", kCaptionSize, kMuted, "center")
                           .Attr("position", "absolute")
                           .Attr("right", 5)
                           .Attr("top", 3)
                           .Width(22));
    }
    return field;
}

}

/**
 * @brief Show a scaled reference and a consistent value column for each generator.
 * @param item Current parametric root.
 * @param send Event route of the owning window.
 * @return Rounded property section for one selected object.
 */
Node PrimitivePanel(const SceneObject& item, const Dispatch& send) {
    auto labels = Build::Column().Gap(6).Grow(1).Attr("flex-basis", 0).Attr("min-width", 58);
    auto inputs = Build::Column().Gap(6).Width("37%").Attr("min-width", 82).Attr("flex-shrink", 1);
    const auto& spec = *item.generator_;
    for (int i = 0; i < 3; ++i) {
        const auto label = spec.Label(i);
        if (!label.empty()) {
            labels.Children(
                Label(label, kBodySize, Tone("#d4d5d9", "#3e4754")).Height(26).Attr("text-overflow", "ellipsis"));
            inputs.Children(Input(item, i, send));
        }
    }
    const auto suffix   = std::to_string(item.kind_);
    auto       controls = Row(6).Children(
        Label("@parametric", kCaptionSize, kAccent, "center")
            .Height(19)
            .PaddingHorizontal(6)
            .Background(Tone("#28374a", "#dee9f9"))
            .Radius(5),
        Glyph("rotate-ccw", "@reset", Bind(send, Command::RESET_PRIMITIVE))
            .Id("reset-primitive")
            .Width(24)
            .Height(24)
            .IconSize(14)
            .Enabled(!item.locked_));
    return Section(
               "@shape" + suffix,
               "shape-" + suffix,
               Build::Column().Gap(7).Children(
                   Row(8).Height(98).Children(
                       PrimitiveDiagram(item.kind_), std::move(labels), std::move(inputs)),
                   Button("@convertMesh", Bind(send, Command::CONVERT_MESH), "mesh", kField)
                       .Id("convert-mesh")
                       .IconSize(14)
                       .Height(29)
                       .Enabled(!item.locked_)),
               std::move(controls))
        .Id("primitive");
}

/**
 * @brief Update only live readouts during a generation preview.
 * @param root Mounted UI tree.
 * @param state Active model snapshot.
 * @param events Document bus.
 * @return Subscription holding only weak field references.
 */
Subscriber::Subscription BindPrimitive(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events) {
    if (!state.Single()) {
        return {};
    }
    const auto& item = state.objects_[state.active_];
    if (!state.Single() || !item.generator_ || state.mode_ != Mode::OBJECT) {
        return {};
    }
    BindPrimitiveDiagram(root, state.active_, *events);
    std::array<std::weak_ptr<TransformField>, 3> cells;
    for (int i = 0; i < 3; ++i) {
        if (auto field = std::dynamic_pointer_cast<TransformField>(
                root.FindViewById("parameter-" + std::to_string(i)))) {
            field->Bind(events, TransformEdit::Property::SIZE, i, state.active_);
            field->Present(item.generator_->values_[i], true, item.locked_);
            cells[i] = field;
        }
    }
    return events->Subscribe<PrimitiveRebuilt>(
        [cells, index = state.active_](const PrimitiveRebuilt& change) {
            if (change.object_ != index) {
                return;
            }
            for (int i = 0; i < 3; ++i) {
                if (const auto cell = cells[i].lock()) {
                    cell->Present(change.parameters_.values_[i], true, false);
                }
            }
        });
}

}
