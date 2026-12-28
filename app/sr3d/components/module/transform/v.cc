/**
 * @file v.cc
 * @brief Organize transform values by axis.
 */

#include "v.h"
#include "../section/v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../transform-cell/v.h"
#include "components/ui/view/controller/basic/button.h"
#include "app/sr3d/event/transform.h"
#include "../transform-field/v.h"

namespace XOS::Sr3d::Detail {
namespace {
using Target = TransformReset::Target;
constexpr std::array<Key, 4> kResetLabels{
    "@resetPosition",
    "@resetRotation",
    "@resetScale",
    "@resetTransform"};
}

/**
 * @brief Organize transform values by axis.
 * @param state Selected document roots and their preferred orientation.
 * @param send Window command publisher.
 * @return A detached declaration owned by the caller.
 */
Node Transform(const State& state, const Dispatch& send) {
    const bool global = state.global_axes_ || state.selected_objects_.size() > 1;
    const auto option = [&](Key text, bool world) {
        return Button(
                   text,
                   Bind(send, Command::TRANSFORM_SPACE, world),
                   world ? "globe" : "cube",
                   global == world ? kBlue : "transparent")
            .FontSize(kCaptionSize)
            .IconSize(12)
            .IconGap(2)
            .PaddingHorizontal(3)
            .Radius(5)
            .Height(22)
            .Enabled(state.Single() || global == world);
    };

    /*
     * Keep the unit close to the axis labels so long localized titles leave room
     * for both coordinate-space options. Each label shares its field's track.
     */
    auto axes = Row(kTransformGap)
                    .Height(20)
                    .Children(Label("mm", kCaptionSize, kMuted).Width(kTransformCaption));
    const std::array colors{Tone("#ff9695", "#b82e45"), Tone("#93d4a7", "#14734b"),
                            Tone("#90bbff", "#1c62be")};
    for (int i = 0; i < 3; ++i) {
        axes.Children(Label(std::string(1, "XYZ"[i]), kCaptionSize, colors[i], "center")
                          .Grow(1)
                          .Attr("flex-basis", 0)
                          .Attr("text-vertical-align", "ink-center"));
    }
    axes.Children(Build::Column().Width(kTransformAction));
    const auto reset = [&](Target target) {
        const auto label = kResetLabels[static_cast<std::size_t>(target)];
        return Glyph(
                   "rotate-ccw",
                   label,
                   Bind(send, Command::TRANSFORM_RESET, static_cast<int>(target)))
            .Id("tip-" + std::string(label))
            .Width(kTransformAction)
            .Height(24)
            .Radius(5)
            .IconSize(target == Target::ALL ? 14 : 13)
            .Attr("disabled-opacity", .42f)
            .Enabled(false);
    };
    const auto lockHint = state.scale_linked_ ? "@unlinkScale" : "@linkScale";
    auto link = Glyph("link2", lockHint, Bind(send, Command::TRANSFORM_LINK), state.scale_linked_)
                    .Id("tip-" + std::string(lockHint))
                    .Width(kTransformAction)
                    .Height(24)
                    .IconSize(15)
                    .Radius(5)
                    .Enabled(state.ObjectReady() && state.Movable(state.active_));
    auto fields = Build::Column().Children(
        std::move(axes),
        TransformCell("@position", "move", "position", reset(Target::POSITION)),
        TransformCell("@rotation", "rotate3d", "rotation", reset(Target::ROTATION)),
        TransformCell("@size", "ruler", "size", std::move(link)),
        TransformCell("@scale", "scaling", "scale", reset(Target::SCALE)));
    return Section(
               "@transform",
               "transform-frame",
               std::move(fields),
               Row(kTransformGap)
                   .Children(
                       Row(1).Padding(2).Radius(7).Background(Tone("#171719", "#eef0f3")).Children(
                           option("@localAxes", false), option("@global", true)),
                       reset(Target::ALL)))
        .Id("transform");
}

Subscriber::Subscription BindTransform(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events) {
    const auto panel = std::dynamic_pointer_cast<UI::ElementGroup>(root.FindViewById("transform"));
    if (!panel) {
        return {};
    }
    std::array<std::weak_ptr<TransformField>, 12> cells;
    int                                           index = 0;
    for (const auto row : {"position", "rotation", "scale", "size"}) {
        for (const auto axis : {"-x", "-y", "-z"}) {
            if (auto field = std::dynamic_pointer_cast<TransformField>(
                    panel->FindViewById(std::string(row) + axis))) {
                field->Bind(events, static_cast<TransformEdit::Property>(index / 3), index % 3);
                cells[index] = field;
            }
            ++index;
        }
    }
    std::array<std::weak_ptr<UI::Button>, kResetLabels.size()> buttons;
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        buttons[i] = std::dynamic_pointer_cast<UI::Button>(
            panel->FindViewById("tip-" + std::string(kResetLabels[i])));
    }
    return events->Subscribe<TransformSnapshot>([cells, buttons](const TransformSnapshot& values) {
        const auto& flags = values.resettable_;
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            if (const auto button = buttons[i].lock()) {
                const bool changed = i < flags.size() ? flags[i] : flags[0] || flags[1] || flags[2];
                button->SetEnabled(values.selected_ && !values.locked_ && changed);
            }
        }
        const std::array rows = {values.position_, values.rotation_, values.scale_, values.size_};
        for (int i = 0; i < 12; ++i) {
            if (const auto cell = cells[i].lock()) {
                cell->Present(rows[i / 3][i % 3], values.selected_, values.locked_);
            }
        }
    });
}

}
