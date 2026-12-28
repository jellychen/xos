/**
 * @file v.cc
 * @brief Show selection feedback and numeric parameters independently of the edit toolbar.
 */
#include "v.h"
#include "../base/edit-tool.h"
#include "../base/mesh-count.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../property-cell/v.h"
#include "../transform-field/v.h"
#include <cmath>
#include "../section/v.h"
#include "../edit-subdivision/v.h"
#include "../edit-picking/v.h"
#include "app/sr3d/model/topology.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the inspector stable when users switch selection domains.
 * @param state Read-only presentation snapshot.
 * @param send Numeric parameter dispatcher.
 * @return Inspector cards without tool shortcuts.
 */
Node EditProperties(const State& state, const Dispatch& send) {
    const auto& item    = state.objects_[state.active_];
    const auto& version = item.version_;
    const int   level   = state.Mirroring() ? state.mirror_level_ : version ? version->level_ : 0;
    auto        stack   = Build::Column().Gap(kPanelGap);
    const auto  summary = [&](Key name, Key value, Key color = kText) {
        return Row(6).Height(26).Children(
            Label(name, kBodySize, kMuted), Space(), Label(value, kBodySize, color));
    };
    stack.Children(EditPicking(state, send));
    if (state.handle_tool_ != MeshHandle::NONE) {
        const auto tool    = state.handle_tool_;
        const bool cutting = tool == MeshHandle::LOOP_CUT;
        const auto details = DescribeTool(tool);
        auto params = Build::Column().Id("handle-settings").Gap(6);
        if (tool == MeshHandle::KNIFE) {
            if (state.knife_shape_) {
                const bool circle = state.knife_shape_ == 1;
                const int count = circle ? state.knife_segments_ : state.knife_sides_;
                params.Children(PropertyCell("@segments",
                    Row(0).Radius(6).Background(kField).Children(
                        Glyph("minus", "−", Bind(send, Command::KNIFE_SIDES, -1))
                            .Enabled(!state.mesh_busy_ && count > (circle ? 12 : 3)),
                        Label(std::to_string(count), kBodySize, kText, "center").Width(77),
                        Glyph("plus", "+", Bind(send, Command::KNIFE_SIDES, 1))
                            .Enabled(!state.mesh_busy_ && count < (circle ? 128 : 32)))));
            }
            params.Children(Label(state.knife_shape_ ? "@knifeFaceGuide" : "@knifeGuide",
                                  kCaptionSize, kMuted).Attr("wrap", true).Height("auto"));
        } else if (!cutting) {
            params.Children(Row().Height(28).Children(
                Label(state.ProfileActive() ? "@width" : "@meshDistance", kBodySize, kMuted),
                Space(),
                Label("0.000 mm", kBodySize, kText).Id("handle-value")));
        }
        if (state.ProfileActive() || cutting) {
            params.Children(PropertyCell(
                cutting ? "@cuts" : "@segments",
                Row(0).Radius(6).Background(kField).Children(
                    Glyph("minus", "−", Bind(send, Command::MESH_SEGMENTS, -1))
                        .Id("profile-fewer")
                        .Enabled(state.bevel_segments_ > 1),
                    Label(std::to_string(state.bevel_segments_), kBodySize, kText, "center")
                        .Id("profile-count")
                        .Width(77),
                    Glyph("plus", "+", Bind(send, Command::MESH_SEGMENTS, 1))
                        .Id("profile-more")
                        .Enabled(state.bevel_segments_ < 16))));
        }
        if (!state.ProfileActive() && tool != MeshHandle::KNIFE) {
            params.Children(Button("@cancel", Bind(send, Command::MESH_HANDLE, 0), "close", kField));
        }
        stack.Children(Section(details.title_, details.icon_, std::move(params)));
    }
    if (!item.generator_) {
        stack.Children(EditSubdivision(state, send));
    }
    if (!state.Mirroring() && !item.generator_ && state.handle_tool_ == MeshHandle::NONE &&
        !state.parts_.empty()) {
        auto axes = Row(1).Width("58%").Padding(2).Radius(7).Background(Tone("#18181b", "#eef0f3"));
        for (int i = 0; i < 3; ++i) {
            axes.Children(AxisButton(
                              i,
                              Bind(send, Command::MESH_AXIS, i),
                              state.axis_ == i ? kBlue : "transparent")
                              .Height(25)
                              .Grow(1)
                              .Attr("flex-basis", 0)
                              .Radius(5)
                              .IconSize(14));
        }
        auto distance = Build::Column().Height(28).Width("58%").Children(
            Build::Column().Height(28).OnCreate<UI::ElementGroup>(
                [send, value = state.distance_](UI::ElementGroup& host) {
                    auto control = std::make_shared<TransformField>(
                        "edit-distance", Translate("@meshDistance"));
                    control->SetAttribute("padding-right", "22");
                    host.AddChild(control);
                    control->BindScalar(value * .001f, [send](float amount) {
                        send(Command::MESH_DISTANCE, static_cast<int>(std::round(amount * 1000)));
                    });
                }),
            Label("mm", kCaptionSize, kMuted)
                .Width(22)
                .Attr("position", "absolute")
                .Attr("right", 4)
                .Attr("top", 4));
        stack.Children(Section(
            "@editValues",
            "settings2",
            Build::Column().Gap(3).Children(
                PropertyCell("@localAxes", std::move(axes)),
                PropertyCell("@meshDistance", std::move(distance)))));
    }
    const auto vertices  = version ? version->cage_->points_.size() : item.vertices_;
    const auto triangles = item.triangles_;
    auto       preview = Build::Column().Gap(2).Children(summary("@vertices", MeshCount(vertices)));
    if (version) {
        preview.Children(summary("@face", MeshCount(version->cage_->offsets_.size() - 1)));
    }
    preview.Children(
        SectionRule(),
        Row(7)
            .Id("edit-preview")
            .Height(28)
            .Children(
                Build::Column().Width(6).Height(6).Radius(3).Background(
                    level ? Tone("#68b1ff", "#155eb4") : Tone("#75767c", "#6b737e")),
                Label("@subdivisionPreview", kBodySize, level ? kText : kMuted)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Attr("text-overflow", "ellipsis"),
                Label(
                    level ? "L" + std::to_string(level) : Translate("@settingOff"),
                    kCaptionSize,
                    level ? kAccent : kMuted,
                    "center")
                    .Attr("min-width", 30)
                    .PaddingHorizontal(6)
                    .Background(level ? Tone("#283e59", "#dee9f9") : kField)
                    .Radius(5)),
        summary("@triangles", MeshCount(triangles), level ? kAccent : kText));
    stack.Children(Section("@cage", "grid3x3", std::move(preview)));
    return stack;
}
}
