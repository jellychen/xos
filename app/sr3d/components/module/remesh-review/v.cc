/**
 * @file v.cc
 * @brief Show asynchronous reconstruction progress and review verified geometry.
 */
#include "v.h"

#include "../base/mesh-count.h"
#include "../base/mesh-label.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include "../task-progress/v.h"
#include "components/ui/view/controller/basic/label.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Update only the time label, including when motion is disabled.
 * @param start Steady clock timestamp of the submitted operation.
 * @return Local readout that cannot keep the inspector alive.
 */
Node Elapsed(std::chrono::steady_clock::time_point start) {
    return Label("0.0 s", kCaptionSize, kMuted, "right").Width(66)
        .OnCreate<UI::Label>([start](UI::Label& item) {
            item.SetAnimationLoop([weak = item.weak_from_this(), start, last = -1](double) mutable {
                const auto age = std::chrono::steady_clock::now() - start;
                const auto tick = int(std::chrono::duration_cast<std::chrono::milliseconds>(age).count() / 100);
                if (tick != last) {
                    last = tick;
                    if (const auto label = weak.lock()) {
                        char text[32]{};
                        std::snprintf(text, sizeof(text), "%.1f s", .1 * tick);
                        static_cast<UI::Label&>(*label).SetText(text);
                    }
                }
            });
        });
}

/**
 * @brief Name the selected source without truncating the count.
 * @param state Captured selected mesh.
 * @return A compact read-only layer strip.
 */
Node Source(const State& state) {
    const auto& settings = state.remesh_settings_;
    const auto& object   = state.objects_[state.active_];
    const auto count = !settings.voxel_ && settings.limit_ && state.mesh_error_
                           ? Translate("@rmLimit") + " " + MeshCount(settings.limit_)
                           : MeshCount(object.triangles_) + " " + Translate("@triangles");
    return Row(7).Height(32).PaddingHorizontal(9).Radius(6).Background(Tone("#19191b", "#eef0f3"))
        .Children(Icon("tree-mesh", 14),
                  Label(SelectedMeshTitle(state)).Grow(1).Attr("flex-basis", 0)
                      .Attr("text-overflow", "ellipsis"),
                  Label(count, kCaptionSize, kMuted));
}

/**
 * @brief Distinguish non-repairable input and user-adjustable budgets.
 * @param result Failure reported by the actual geometry worker.
 * @param voxel Distinguish an early quad rejection from voxel extraction failure.
 * @return Localized guidance for the rejected result.
 */
Key Failure(const Reconstruction& result, bool voxel) {
    using Error = Reconstruction::Error;
    if (result.error_ == Error::CHANNELS) {
        return "@protectChannels";
    }
    if (result.error_ == Error::BUDGET) {
        return "@rmMemory";
    }
    switch (result.status_) {
    case TS::QuadStatus::FEATURE: return "@rmFeature";
    case TS::QuadStatus::DEVIATION:
    case TS::QuadStatus::BUDGET:
    case TS::QuadStatus::DISTORTION: return "@rmBudget";
    case TS::QuadStatus::EMPTY:
        if (!voxel) {
            return "@rmInvalid";
        }
        return result.error_ == Error::OPEN ? "@voxelOpen" : "@voxelFailed";
    default: return "@rmInvalid";
    }
}

/**
 * @brief Align statistics at opposite sides of the panel.
 * @param name Localized quantity.
 * @param value Formatted number with optional unit.
 * @param ink Use accent ink only for the proposed output count.
 * @return Compact metric row.
 */
Node Measurement(Key name, Key value, Key ink = kText) {
    return Row(6).Height(18).Children(
        Label(name, kCaptionSize, kMuted).Grow(1).Attr("flex-basis", 0)
            .Attr("text-overflow", "ellipsis"), Label(value, kBodySize, ink));
}

/**
 * @brief Show source, split and result with the same camera and no additional geometry work.
 * @param state Completed reconstruction.
 * @param send Window command publisher.
 * @return Comparison controls and the measured result.
 */
Node Results(const State& state, const Dispatch& send) {
    const auto& result = state.reconstruction_;
    const auto& data   = *result.comparison_;
    const bool  voxel  = state.remesh_settings_.voxel_;
    const auto button = [&](int view, Key key, Key icon) {
        return Button(key, Bind(send, Command::REMESH_VIEW, view), icon,
                      state.remesh_view_ == view ? kBlue : "transparent")
            .Height(26).Grow(1).Attr("flex-basis", 0).Radius(5).IconSize(13)
            .IconGap(4).PaddingHorizontal(2).FontSize(kCaptionSize);
    };
    char value[64]{};
    if (voxel) {
        std::snprintf(value, sizeof(value), "%.4g mm", result.spacing_);
    } else {
        std::snprintf(value, sizeof(value), "%.3g mm", result.deviation_);
    }
    return Build::Column().Gap(10).Children(
        Row(2).Height(30).Padding(2).Radius(7).Background(Tone("#171719", "#eef0f3"))
            .Children(button(0, "@rmBefore", "remesh-source"),
                      button(1, "@rmSplit", "remesh-split"),
                      button(2, "@rmAfter", voxel ? "remesh-voxel" : "remesh-quad")),
        Build::Column().Gap(8).Children(
            Measurement("@rmSource", MeshCount(data.original_) + " " + Translate("@rmFaces")),
            Measurement(voxel ? "@rmVoxel" : "@rmQuad",
                        MeshCount(data.result_) + " " + Translate(voxel ? "@rmFaces" : "@rmQuads"),
                        kAccent),
            Measurement(voxel ? "@actualGrid" : "@rmDeviation", value)),
        SectionRule(),
        Build::If(voxel && (result.filtered_ || !result.water_ || result.sealed_), [&] {
            return Label(result.filtered_ ? "@filtered" : result.sealed_ ? "@sealed" : "@gridRisk",
                         kCaptionSize, Tone("#ffbf75", "#984805"))
                .Attr("wrap", true).Height("auto");
        }));
}

/**
 * @brief Fit paired actions into narrow inspectors while preserving their icon targets.
 * @param key Localized caption.
 * @param icon SVG asset key.
 * @param click Command callback.
 * @param primary Emphasize committing or retrying.
 * @return Flexible action button.
 */
Node Action(Key key, Key icon, const Click& click, bool primary) {
    return Button(key, click, icon, primary ? kBlue : kField)
        .Height(32).Radius(6).Grow(primary ? 1.35f : 1.f).Attr("flex-basis", 0)
        .PaddingHorizontal(5).IconGap(5).IconSize(14);
}

}

/**
 * @brief Keep the action row anchored during computation, failure and result review.
 * @param state Active reconstruction snapshot.
 * @param send Window action publisher.
 * @return Accessible task status with a non-destructive exit in every state.
 */
Node RemeshReview(const State& state, const Dispatch& send) {
    const auto& result = state.reconstruction_;
    const bool  voxel  = state.remesh_settings_.voxel_;
    const auto  cancel = Bind(send, Command::AUDIT_CANCEL);
    auto body = Build::Column().Id("remesh-body").Attr("min-height", 178).Attr("padding-top", 3);
    auto badge = Row(5);
    auto actions = Row(7).Height(32);
    if (result.comparison_ && state.preview_) {
        if (result.water_) {
            badge.Children(Icon("circle-check", 13),
                           Label("@watertight", kCaptionSize, Tone("#7bd9ac", "#117450")));
        }
        body.Children(Results(state, send));
        actions.Children(Action("@rmAdjust", "arrow-left", cancel, false),
                         Action("@rmApply", "check", Bind(send, Command::AUDIT_APPLY), true)
                             .Id("remesh-apply"));
    } else if (state.mesh_busy_) {
        badge.Children(Label("@rmBackground", kCaptionSize, kMuted));
        body.Children(Build::Column().Gap(11).Children(
            Source(state),
            Row(6).Children(Icon(voxel ? "remesh-voxel" : "remesh-quad", 15),
                            Label(voxel ? "@rmRunVoxel" : "@rmRunQuad").Grow(1)
                                .Attr("flex-basis", 0).Attr("wrap", true).Height("auto"),
                            Elapsed(state.remesh_started_)),
            TaskProgress(state.animate_),
            Label("@rmWorking", kCaptionSize, kMuted).Attr("wrap", true).Height("auto")));
        actions.Children(Action("@rmDiscard", "close", cancel, false).Id("remesh-cancel"));
    } else {
        const auto warning = Tone("#ffbf75", "#984805");
        const auto reason  = Failure(result, voxel);
        badge.Children(Icon("remesh-alert", 13), Label("@rmFailed", kCaptionSize, warning));
        body.Children(Build::Column().Gap(11).Children(
            Source(state), Label(reason, kBodySize, warning).Attr("wrap", true).Height("auto"),
            Label("@rmKept", kCaptionSize, kMuted).Attr("wrap", true).Height("auto")));
        actions.Children(Action("@rmAdjust", "arrow-left", cancel, false));
        if (reason == "@rmInvalid" || result.error_ == Reconstruction::Error::OPEN) {
            actions.Children(Action("@startRepair", "scan",
                                    Bind(send, Command::REPAIR_OPEN), true).Id("remesh-inspect"));
        } else if (!voxel && state.remesh_settings_.limit_ &&
                   result.error_ != Reconstruction::Error::BUDGET &&
                   result.error_ != Reconstruction::Error::CHANNELS) {
            actions.Children(Action("@rmRetry", "wand-sparkles",
                                    Bind(send, Command::REMESH_PREVIEW, 1), true));
        }
    }
    body.Children(Space(), Build::Column().Height(10), std::move(actions));
    return Section("@rmTitle", "remesh-model", std::move(body), std::move(badge))
        .Id("remesh-panel");
}

}
