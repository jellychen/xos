/**
 * @file v.cc
 * @brief Combine feature-aware quad conversion and volumetric reconstruction.
 */
#include "v.h"

#include "../action-layer/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../remesh-review/v.h"
#include "../section/v.h"
#include "../toggle-cell/v.h"
#include "../transform-field/v.h"
#include "app/sr3d/model/sculpt.h"

#include <algorithm>
#include <iterator>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Reuse the standard numeric input for typing, dragging and keyboard stepping.
 * @param key Stable control identifier.
 * @param name Localized accessible name.
 * @param value Initial integer or preset index.
 * @param maximum Upper limit in cells or degrees.
 * @param action Command emitted only on commit.
 * @param send Active window publisher.
 * @return A flexible input that reserves no extra width for translated labels.
 */
Node Field(Key key, Key name, int value, int maximum, Command action, const Dispatch& send) {
    return Build::Column()
        .Grow(1)
        .Attr("flex-basis", 0)
        .Height(27)
        .OnCreate<UI::ElementGroup>(
            [key, name, value, maximum, action, send](UI::ElementGroup& host) {
                auto editor = std::make_shared<TransformField>(std::string(key), Translate(name));
                host.AddChild(editor);
                const auto commit = [send, action](float next) { send(action, int(next)); };
                if (action == Command::REMESH_SIZE) {
                    editor->BindStops(value, kVoxelSizes, " mm", commit);
                } else {
                    editor->BindInteger(
                        value, 1, maximum, action == Command::REMESH_ANGLE ? "°" : "", commit);
                }
            });
}

/**
 * @brief Allow long captions to flow onto a second line on narrow rails.
 * @param caption Localized property name.
 * @param control Slider, switch or automatic sizing control.
 * @return Aligned label and right-hand editor.
 */
Node Setting(Key caption, Node control) {
    return Row(6).Attr("min-height", 28).Children(
        Label(caption, kBodySize, kMuted)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Attr("wrap", true)
            .Height("auto"),
        Row(8).Width("65%").Children(std::move(control)));
}

/**
 * @brief Derive a useful manual starting budget from the source triangle count.
 * @param state Selected mesh and current controls.
 * @param send Document publisher.
 * @return Two editable rows for output density and hard edges.
 */
Node QuadSettings(const State& state, const Dispatch& send) {
    const auto& settings = state.remesh_settings_;
    const auto  count    = state.objects_[state.active_].triangles_;
    const int   initial  = int(std::clamp<std::size_t>(count / 2, 6, 10000000));
    const int   maximum  = std::max(settings.limit_, std::clamp(initial * 6, 256, 10000000));
    auto budget = Row(6).Grow(1);
    if (settings.limit_) {
        budget.Children(
            Field("remesh-limit", "@rmLimit", settings.limit_, maximum, Command::REMESH_LIMIT, send),
            Glyph("wand-sparkles", "@rmAuto", Bind(send, Command::REMESH_LIMIT, 0))
                .Width(29).Height(27).IconSize(14).Id("remesh-auto"));
    } else {
        budget.Children(Button("@rmAuto", Bind(send, Command::REMESH_LIMIT, initial),
                               "remesh-edit", kField)
                            .Id("remesh-manual").Height(27).Grow(1).IconSize(12));
    }
    auto angle = Field("remesh-angle", "@shadeLimit", settings.angle_, 179,
                       Command::REMESH_ANGLE, send);
    angle.Enabled(settings.sharp_).Opacity(settings.sharp_ ? 1.f : .4f);
    auto sharp = Row(0).Width(29).Height(27).Children(
        SwitchMark(settings.sharp_, "remesh-sharp"),
        ActionLayer(Translate("@rmSharp"), Bind(send, Command::REMESH_SHARP)));
    return Build::Column().Gap(7).Children(
        Setting("@rmLimit", std::move(budget)),
        Setting("@rmSharp", Row(8).Grow(1).Children(std::move(angle), std::move(sharp))));
}

/**
 * @brief Share the tested non-uniform millimeter presets with the sculpt workspace.
 * @param settings Independent object-mode preferences.
 * @param send Window action publisher.
 * @return Resolution and internal cavity controls.
 */
Node VoxelOptions(const RemeshSettings& settings, const Dispatch& send) {
    const auto stop = std::ranges::find(kVoxelSizes, settings.spacing_);
    const int  tick = stop == std::end(kVoxelSizes) ? 3 : int(stop - std::begin(kVoxelSizes));
    return Build::Column().Gap(6).Children(
        Setting("@voxelSpacing", Field("remesh-pitch", "@voxelSpacing", tick, 0,
                                       Command::REMESH_SIZE, send)),
        ToggleCell("@fillCavities", settings.fill_, Bind(send, Command::REMESH_FILL),
                   {}, true, "remesh-fill"));
}

}

/**
 * @brief Keep reconstruction actions in one consistent position across method changes.
 * @param state Selected object and isolated remesh state.
 * @param send Window action publisher.
 * @return A localized inspector section or its running and preview states.
 */
Node RemeshCell(const State& state, const Dispatch& send) {
    if (state.object_remesh_) {
        return RemeshReview(state, send);
    }
    const bool voxel = state.remesh_settings_.voxel_;
    const auto method = [&](bool volume) {
        return Button(volume ? "@rmVoxel" : "@rmQuad",
                      Bind(send, Command::REMESH_METHOD, int(volume)),
                      volume ? "remesh-voxel" : "remesh-quad",
                      volume == voxel ? kBlue : "transparent")
            .Id(volume ? "remesh-voxel" : "remesh-quad")
            .Grow(1).Attr("flex-basis", 0).Height(26).Radius(5)
            .PaddingHorizontal(4).IconSize(14).IconGap(6);
    };
    auto body = Build::Column().Id("remesh-body").Attr("min-height", 178)
        .Attr("padding-top", 3).Children(
            Row(2).Height(30).Padding(2).Radius(7).Background(Tone("#171719", "#eef0f3"))
                .Children(method(false), method(true)),
            Build::Column().Attr("padding-top", 8).Attr("padding-bottom", 12).Children(
                Label(voxel ? "@rmVoxelHelp" : "@rmQuadHelp", kCaptionSize, kMuted)
                    .Attr("wrap", true).Attr("min-height", 16).Height("auto")),
            voxel ? VoxelOptions(state.remesh_settings_, send) : QuadSettings(state, send),
            Build::Column().Height(12),
            Primary("@voxelPreview", "eye", Bind(send, Command::REMESH_PREVIEW))
                .Id("remesh-run").Height(32).Radius(6));
    return Section("@rmTitle", "remesh-model", std::move(body),
                   Glyph("rotate-ccw", "@reset", Bind(send, Command::REMESH_RESET))
                       .Width(25).Height(25).IconSize(14))
        .Id("remesh-panel").Enabled(state.ObjectReady());
}

}
