/**
 * @file v.cc
 * @brief Present a single-mesh inspection summary.
 */

#include "v.h"
#include "components/ui/view/controller/container/scroll-view.h"
#include "../section/v.h"
#include "../base/mesh-count.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../diagnosis-cell/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Scroll only as far as required for the full report and yield to manual scrolling.
 * @param root Active workspace. Replacing the report removes its animation callback.
 * @param animate Whether to ease into the new offset.
 */
void RevealInspection(UI::ElementGroup& root, bool animate) {
    const auto section = root.FindViewById("inspection");
    const auto panel   = std::dynamic_pointer_cast<UI::ScrollView>(root.FindViewById("properties"));
    if (!section || !panel) {
        return;
    }
    section->SetAnimationLoop([weak  = std::weak_ptr(section),
                               owner = std::weak_ptr(panel),
                               animate,
                               start  = -1.f,
                               last   = 0.f,
                               target = 0.f](double elapsed) mutable {
        const auto row    = weak.lock();
        const auto scroll = owner.lock();
        if (!row) {
            return;
        }
        if (!scroll || elapsed > .6 || (start >= 0 && scroll->GetScrollOffset() != last)) {
            row->SetAnimationLoop({});
            return;
        }
        if (start < 0) {
            const float height = scroll->GetBounds().height();
            if (height <= 0 || row->GetBounds().isEmpty()) {
                return;
            }
            float top = row->GetBounds().top();
            for (auto* node = row->GetParent(); node && node != scroll.get();
                 node       = node->GetParent()) {
                top += node->GetBounds().top();
            }
            start              = scroll->GetScrollOffset();
            const float bottom = top + row->GetBounds().height();
            target             = std::clamp(start, std::min(top, bottom - height), top);
            if (std::abs(start - target) < 1.f) {
                row->SetAnimationLoop({});
                return;
            }
        }
        const float t = animate ? std::clamp(float(elapsed / .19), 0.f, 1.f) : 1.f;
        const float q = 1.f - t;
        scroll->ScrollTo(std::lerp(start, target, 1.f - q * q * q));
        last = scroll->GetScrollOffset();
        if (t >= 1.f) {
            row->SetAnimationLoop({});
        }
    });
}

/**
 * @brief Present a single-mesh inspection summary.
 * @param state One editable mesh in the object or repair inspector.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node Diagnostics(const State& state, const Dispatch& send) {
    /*
     * Keep the status in the heading. The three rows retain the same order and
     * click targets throughout inspection and reinspection.
     */
    const auto& report   = state.report_;
    const bool  complete = report && report->complete_;
    const bool  ok       = complete && report->clean_;
    const bool  preview  = report && state.preview_ && report->candidate_ == state.preview_ &&
                          (complete || report->VerifiedCleanup());
    const auto* after    = preview ? report->rechecked_.get() : nullptr;
    const Key   status   = state.repairing_        ? "@checkingMesh"
                           : state.auditing_       ? "@scanRunning"
                           : !report               ? "@notScanned"
                           : !complete && !preview ? "@auditIncomplete"
                           : ok                    ? "@scanClear"
                           : preview               ? "@flowPreview"
                           : state.repair_applied_ ? "@somePatched"
                                                   : "@repairNeeded";
    const auto  count    = [&](size_t value, size_t next) {
        if (!complete && after) {
            /*
             * The source was a lower bound. Only compare exact counts and show the
             * independently measured totals for a cleanup preview.
             */
            return MeshCount(next);
        }
        if (!complete) {
            // Partial contact coverage never certifies a zero. Preserve confirmed findings.
            if (report && report->partial_ && value && !state.auditing_) {
                return "≥ " + std::to_string(value);
            }
            return std::string("—");
        }
        return after && value != next ? MeshCount(value) + " → " + MeshCount(next)
                                          : MeshCount(value);
    };
    // Keep waiting and verified states neutral. Blue denotes a pending action.
    const bool waiting   = !report && !state.auditing_;
    const bool attention = state.auditing_ || (!waiting && !ok && !preview);
    const auto ink       = waiting ? kMuted : attention ? kAccent : kText;
    const auto tint      = attention ? Tone("#203758", "#dee9f9") : kField;
    auto       badge     = Label(status, kCaptionSize, ink, "center")
                     .Height(19)
                     .PaddingHorizontal(7)
                     .Radius(5)
                     .Attr("text-vertical-align", "ink-center")
                     .Attr("text-overflow", "ellipsis")
                     .Attr("max-width", "50%")
                     .Background(tint);
    const auto finding = [&](int row, Key title, std::size_t total, Key icon) {
        const bool enabled = state.RepairActive() && report && !report->Sites(row).empty() &&
                             !preview && state.ObjectReady();
        const auto next = !after              ? total
                          : row == 0          ? after->topology_
                          : row == 2          ? after->crossings_
                          : report->openings_ ? after->openings_
                                              : after->open_;
        return DiagnosisCell(
            title,
            count(total, next),
            icon,
            kAccent,
            enabled ? Bind(send, Command::AUDIT_FOCUS, row) : Click{},
            enabled && state.finding_row_ == row);
    };
    // Keep the object inspector compact. Only the repair workspace owns navigation.
    if (!state.RepairActive()) {
        return Section(
                   "@repair",
                   "repair-mesh",
                   Primary(
                       report ? "@reviewResults" : "@startRepair",
                       "scan",
                       Bind(send, Command::REPAIR_OPEN))
                       .Id("inspect")
                       .Enabled(state.ObjectReady()),
                   std::move(badge))
            .Id("inspection");
    }
    const auto openings = report && report->openings_ ? report->openings_ : 0;
    const auto boundary = openings ? openings : report ? report->open_ : 0;
    auto       body     = Build::Column().Gap(6).Children(
        Build::Column().Children(
            finding(0, "@topologyIssues", report ? report->topology_ : 0, "edge").Id("check-edges"),
            finding(1, openings ? "@boundaryLoops" : "@openEdges", boundary, "hole")
                .Id("check-holes"),
            finding(2, "@cross", report ? report->crossings_ : 0, "cross")
                .Id("check-intersections")),
        Build::If(openings > 0, [&] {
            return Row(6).PaddingHorizontal(6).Children(
                Label("@openEdges", kCaptionSize, kMuted)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Attr("text-overflow", "ellipsis"),
                Label(count(report->open_, after ? after->open_ : 0), kCaptionSize, kMuted));
        }));
    if (report && !preview && !state.auditing_ &&
        (report->Sites(0).size() < report->topology_ || report->Sites(1).size() < boundary ||
         report->Sites(2).size() < report->crossings_)) {
        body.Children(Label("@sampledFindings", kCaptionSize, kMuted)
                          .Attr("wrap", true).Height("auto"));
    }
    return Section("@health", "scan", std::move(body), std::move(badge)).Id("inspection");
}

}
