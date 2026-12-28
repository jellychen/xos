/**
 * @file v.cc
 * @brief Return to object mode without changing the document.
 */

#include "v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../icon/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Return to object mode without changing the document.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node RepairHeader(const State& state, const Dispatch& send) {
    if (state.RepairActive()) {
        const bool checked = state.repair_applied_ && state.report_ && state.report_->complete_;
        const int  phase   = state.preview_ || state.repairing_ ? 1 : checked ? 2 : 0;
        const auto step    = [&](int index, Key title, Key icon) {
            const bool current = index == phase;
            const bool passed  = index < phase;
            const Key ink = current || passed ? kText : kMuted;
            return Row(6).Height(28).Radius(6).PaddingHorizontal(9)
                .Background(current ? kSelected : "transparent")
                .Children(Icon(passed ? "circle-check" : icon, 14).Opacity(current || passed ? 1.f : .62f),
                          Label(title, kBodySize, ink).Attr("text-vertical-align", "ink-center"));
        };
        const auto separator = [] { return Icon("chevron-right", 12).Opacity(.42f); };
        return Row(8).Height(kMenuBarHeight).PaddingHorizontal(12).Id("context-tools").Children(
            Row(8).Grow(1).Attr("flex-basis", 0).Children(
                Glyph("arrow-left", "@returnToObject", Bind(send, Command::REPAIR_EXIT))
                    .Id("tip-@returnToObject").Height(30).Width(30),
                HeaderDivider().Height(14), Icon("repair-mesh", 17),
                Label("@repair", kHeadingSize).Attr("text-vertical-align", "ink-center")),
            Row(4).Children(
                step(0, "@health", "scan"), separator(),
                step(1, "@flowPreview", "wand-sparkles"), separator(),
                step(2, "@flowCheck", "circle-check")),
            Row(2).Grow(1).Attr("flex-basis", 0).Attr("justify-content", "end").Children(
                Space(),
                Glyph("undo2", "@undo", Bind(send, Command::VIEW_HISTORY, 0))
                    .Id("history-undo").Enabled(false),
                Glyph("redo2", "@redo", Bind(send, Command::VIEW_HISTORY, 1))
                    .Id("history-redo").Enabled(false)));
    }
    const bool preview = state.page_ == Page::COMPARE || state.page_ == Page::ADVANCED;
    if (state.page_ == Page::PRINT) {
        return Row(8).Children(
            Glyph("arrow-left", "@returnToObject", Bind(send, Command::BACK)),
            Label("@analyze").PaddingHorizontal(10));
    }
    return Row(7).Children(
        Glyph("arrow-left", preview ? "@back" : "@returnToObject", Bind(send, Command::BACK)),
        Label("@repair", kBodySize).PaddingHorizontal(6),
        Label("@findIssues", kBodySize, preview ? kMuted : kText)
            .PaddingHorizontal(9)
            .Height(30)
            .Radius(7)
            .Background(preview ? "transparent" : kSelected),
        Icon("chevron-right", 13),
        Label("@flowPreview", kBodySize, preview ? kText : kMuted)
            .PaddingHorizontal(9)
            .Height(30)
            .Radius(7)
            .Background(preview ? kSelected : "transparent"),
        Icon("chevron-right", 13),
        Label("@flowCheck", kBodySize, kMuted).PaddingHorizontal(9));
}
}
