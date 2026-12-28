/**
 * @file v.cc
 * @brief Summarize the selected mesh and review the proposed repair.
 */

#include "v.h"
#include "../base/mesh-count.h"
#include "../base/mesh-label.h"
#include "../button/v.h"
#include "../candidate-review/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../repair-scope/v.h"
#include "../section/v.h"
#include "../toggle-cell/v.h"
#include "app/sr3d/model/repair-diff.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Fit long explanations without truncating a warning.
 * @param key Translation key or preformatted caption.
 * @param ink Foreground color.
 * @return Multiline caption with intrinsic height.
 */
Node Note(Key key, Key ink = kMuted) {
    return Label(key, kBodySize, ink).Attr("wrap", true).Height("auto");
}

/**
 * @brief Run a single indeterminate sweep for the lifetime of the worker view.
 * @return A two-point track whose runner follows changes in the inspector width.
 */
Node ActivityTrack() {
    auto runner = Build::Column().Width("29%").Height(2).Radius(1).Background(kBlue);
    runner.OnCreate<UI::ElementGroup>([](UI::ElementGroup& element) {
        element.SetAnimationLoop([weak = element.weak_from_this()](double elapsed) {
            const auto bar = weak.lock();
            if (!bar || !bar->GetParent()) {
                return;
            }
            const auto width = bar->GetParent()->GetBounds().width();
            const auto span  = std::max(0.f, width - bar->GetBounds().width());
            const auto t     = .5f - .5f * float(std::cos(elapsed * 3.6));
            bar->SetTransform(SkMatrix::Translate(t * span, 0));
        });
    });
    return Build::Column().Height(2).Radius(1).Background(kField).Children(std::move(runner));
}

}

/**
 * @brief Name the active object without showing a second editable scene hierarchy.
 * @param state Workspace with a single eligible mesh.
 * @return A compact target strip for the fixed inspector slot.
 */
Node RepairTarget(const State& state) {
    const auto& item = state.objects_[state.active_];
    auto mesh = MeshCount(item.triangles_) + " " + Translate("@triangles");
    if (state.preview_) {
        mesh = Translate("@before") + " · " + mesh;
    }
    return SectionSurface()
        .Id("repair-target")
        .Children(Row(10).Height(60).Children(
            Row(0).Width(34).Height(34).Radius(9).Background(Tone("#213e65", "#dee9f9")).Center().Children(
                Icon("repair-mesh", 22)),
            Build::Column()
                .Grow(1)
                .Attr("flex-basis", 0)
                .Children(
                    Label(SelectedMeshTitle(state), kHeadingSize).Attr("text-overflow", "ellipsis"),
                    Label(mesh, kCaptionSize, kMuted).Height(17).Attr("text-overflow", "ellipsis"))));
}

/**
 * @brief Explain the effect of the next action and the scope of the measured results.
 * @param state Active document and verified repair report.
 * @param send Window-local action publisher.
 * @return A scrollable set of contextual controls.
 */
Node RepairSummary(const State& state, const Dispatch& send) {
    const auto& report = state.report_;
    auto        content = Build::Column().Gap(6);
    if (!report && !state.auditing_) {
        return Section("@repair", "repair-mesh", Note("@inspectionIdle"));
    }
    if (state.auditing_) {
        content.Children(Note(state.repairing_ ? "@checkingCandidate" : "@auditScope"));
        if (state.animate_) {
            content.Children(ActivityTrack());
        }
        return Section("@repair", "repair-mesh", std::move(content));
    }
    if (report->CanCleanCollapsed()) {
        if (state.preview_ && report->VerifiedCleanup()) {
            content.Children(CandidateStats(state), SectionRule(),
                             Note(report->rechecked_->clean_ ? "@geometryScope" : "@cleanupChecked"),
                             Note("@copyHint"));
            return Section("@previewCleanup", "pbr-split", std::move(content));
        }
        content.Children(Row(6).Children(
            Label("@collapsedFaces", kBodySize, kText).Grow(1).Attr("wrap", true).Height("auto"),
            Label(MeshCount(report->collapsed_), kHeadingSize, kAccent)),
            Note(state.repair_failed_ ? "@auditFailed" : "@cleanupScope"));
        if (!state.repair_failed_ && state.CanReviewVoxels()) {
            content.Children(Button("@reviewVoxel", Bind(send, Command::REVIEW_VOXEL),
                                    "grid3x3", kField).Id("review-voxel"));
        }
        return Section("@cleanupTitle", "repair-mesh", std::move(content));
    }
    if (!report->complete_) {
        return Section("@auditIncomplete", "circle-help",
                       Note(report->partial_ ? "@auditPartial" : "@auditUnavailable"));
    }
    if (report->clean_) {
        return Section(state.repair_applied_ ? "@inspectDone" : "@geometryClear", "circle-check",
                       Note("@geometryScope"));
    }
    if (state.preview_) {
        const bool required = state.RepairRequiresCopy();
        const bool keep     = required || state.keep_repair_source_;
        content.Children(CandidateStats(state), SectionRule());
        if (const auto& diff = report->difference_) {
            const bool before    = state.preview_original_;
            const bool available = diff->rim_ || (before ? diff->source_ : diff->surface_);
            content.Children(ToggleCell(
                before ? "@originalFootprint" : "@patchLegend", state.patch_,
                Bind(send, Command::PATCH), "eye", available, "repair-patch-thumb")
                .Id("repair-highlight"));
        }
        content.Children(
            ToggleCell("@keepSource", keep, Bind(send, Command::REPAIR_KEEP_SOURCE), "copy",
                       !required, "repair-copy-thumb").Id("repair-keep"),
            Note(required ? "@protectedSource" : keep ? "@copyHint" : "@replaceHint"));
        return Section("@repairDecide", "pbr-split", std::move(content));
    }
    if (state.repair_failed_) {
        content.Children(Note("@auditFailed", kText));
    }
    if (report->CanPatch()) {
        content.Children(RepairScope(state, send));
    } else if (report->open_) {
        content.Children(Note("@previewClosure"));
    } else {
        content.Children(Note("@previewSafe"));
    }
    if (state.RepairRequiresCopy()) {
        content.Children(Note("@protectedSource", kAccent));
    }
    return Section("@repair", "wand-sparkles", std::move(content));
}

}
