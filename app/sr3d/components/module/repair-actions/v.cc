/**
 * @file v.cc
 * @brief Keep repair actions within reach on short windows.
 */

#include "v.h"
#include "../button/v.h"
#include "../base/mesh-count.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer exactly one primary action for the current repair phase.
 * @param state Single-target workspace snapshot.
 * @param send Window-local action dispatcher.
 * @return A fixed action group outside the scrolling report.
 */
Node RepairActions(const State& state, const Dispatch& send) {
    if (state.auditing_) {
        return Button("@cancel", Bind(send, Command::AUDIT_CANCEL), "action-cancel", kField);
    }
    if (state.preview_) {
        const bool copy = state.keep_repair_source_ || state.RepairRequiresCopy();
        return Row(6).Children(
            Button("@cancel", Bind(send, Command::AUDIT_CANCEL), "action-cancel", kField)
                .Id("cancel-candidate")
                .Height(34)
                .PaddingHorizontal(8),
            Primary(copy ? "@applyCopy" : "@replaceMesh", copy ? "copy" : "check",
                    Bind(send, Command::AUDIT_APPLY))
                .Id("commit-candidate")
                .Grow(1)
                .Attr("flex-basis", 0));
    }

    // Failed scans never enable an unverified replacement.
    const auto& report = state.report_;
    const bool cleanup = report && report->CanCleanCollapsed() && !state.repair_failed_;
    if (!report || (!report->complete_ && !cleanup && !state.CanReviewVoxels())) {
        return Primary(report ? "@rescan" : "@runScan", "scan", Bind(send, Command::INSPECT))
            .Id("inspect");
    }
    auto row = Row(6);
    if (cleanup) {
        row.Children(Primary("@previewCleanup", "wand-sparkles", Bind(send, Command::REPAIR_PREVIEW))
                         .Id("repair-cleanup")
                         .Grow(1));
    } else if (report->complete_ && report->clean_) {
        row.Children(Primary("@exportChecked", "box", Bind(send, Command::EXPORT))
                         .Id("export-checked")
                         .Grow(1));
    } else if (report->complete_) {
        const bool local = state.repair_plan_.scope_ != RepairPlan::Scope::ALL;
        const auto count = state.PatchCount();
        const auto title = local ? Translate("@previewPatch") + " · " + MeshCount(count) + " / " +
                                       MeshCount(report->openings_)
                                 : Translate("@repairAll");
        row.Children(Primary(title, "wand-sparkles", Bind(send, Command::REPAIR_PREVIEW))
                         .Id("repair-preview")
                         .Enabled(!local || count > 0)
                         .Grow(1));
    } else {
        row.Children(Primary("@reviewVoxel", "grid3x3", Bind(send, Command::REVIEW_VOXEL))
                         .Id("review-voxel")
                         .Grow(1));
    }
    return row.Children(Glyph("refresh-cw", "@rescan", Bind(send, Command::INSPECT))
                            .Id("tip-@rescan")
                            .Width(34)
                            .Height(34));
}

}
