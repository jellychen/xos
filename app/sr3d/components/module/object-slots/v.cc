/**
 * @file v.cc
 * @brief Supply object mode regions independently of window geometry.
 */

#include "v.h"
#include "../inspection-scan/v.h"
#include "../layout/v.h"
#include "../object-header/v.h"
#include "../diagnostics/v.h"
#include "../repair-actions/v.h"
#include "../repair-summary/v.h"
#include "../repair-header/v.h"
#include "../object-properties/v.h"
#include "../repair-properties/v.h"
#include "../print-properties/v.h"
#include "../label/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the object mode contributions to their named slots.
 * @param slots Named regions receiving controls for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 */
void MountObject(Slots& slots, const State& state, const Dispatch& send) {
    if (state.RepairActive()) {
        slots.tools_.reset();
        slots.scene_      = RepairTarget(state);
        slots.header_     = RepairHeader(state, send);
        slots.properties_ = Build::Column().Gap(kPanelGap).Children(
            Diagnostics(state, send), RepairSummary(state, send));
        slots.footer_     = RepairActions(state, send);
        return;
    }
    if (state.page_ == Page::OBJECT) {
        slots.header_     = ObjectHeader(state, send);
        slots.properties_ = ObjectProperties(state, send);
    } else {
        slots.header_ = RepairHeader(state, send);
        slots.tools_.reset();
        if (state.page_ == Page::SCAN) {
            slots.header_ = Row(9).PaddingHorizontal(10).Height(30).Children(
                Label(state.rechecking_ ? "@flowCheck" : "@health", kBodySize),
                Label("@demo", kCaptionSize, kMuted));
            slots.properties_ = ScanTasks(state);
            slots.footer_     = Row(8).Children(
                Button("@cancel", Bind(send, Command::BACK), "action-cancel", kField)
                    .Grow(1)
                    .Height(34),
                Primary("@skipScan", "chevron-right", Bind(send, Command::SKIP_SCAN)).Grow(1));
        } else if (state.page_ == Page::PRINT) {
            slots.properties_ = PrintProperties(send);
            slots.footer_     = Primary("@export", "save", Bind(send, Command::EXPORT));
        } else {
            slots.properties_ = RepairProperties(state, send);
            slots.footer_ =
                state.page_ == Page::COMPARE
                    ? Primary("@repairApply", "check", Bind(send, Command::APPLY))
                    : Primary("@repairAll", "wand-sparkles", Bind(send, Command::COMPARE));
        }
    }
}

}
