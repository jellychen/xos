/**
 * @file v.cc
 * @brief Show settings for the current repair step.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../section/v.h"
#include "../toggle-cell/v.h"
#include "../property-cell/v.h"
#include "../stepper-cell/v.h"
#include "../diagnosis-cell/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Show settings for the current repair step.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node RepairProperties(const State& state, const Dispatch& send) {
    /*
     * Comparison is read-only. Parameter editing stays in the local preview.
     */
    if (state.page_ == Page::COMPARE) {
        auto summary = Build::Column().Gap(5).Children(
            Row(5).Children(
                Button(
                    "@wholeModel",
                    Bind(send, Command::COMPARE_DETAIL, 0),
                    "cube",
                    state.compare_detail_ ? kField : kBlue)
                    .Grow(1),
                Button(
                    "@current",
                    Bind(send, Command::COMPARE_DETAIL, 1),
                    "focus",
                    state.compare_detail_ ? kBlue : kField)
                    .Grow(1)),
            Label("@demo", kBodySize, kMuted));
        if (state.compare_detail_) {
            summary.Children(
                Label("@samplePatch", kBodySize, kAccent),
                PropertyCell("@boundary", Label("18")),
                PropertyCell("@added", Label("38")),
                ToggleCell("@changes", state.patch_, Bind(send, Command::PATCH)),
                ToggleCell("@wire", state.outline_, Bind(send, Command::OUTLINE)));
        } else {
            summary.Children(
                PropertyCell("@edge", Label("1  →  0", kBodySize, kAccent)),
                PropertyCell("@hole", Label("2  →  0", kBodySize, kAccent)),
                PropertyCell("@cross", Label("1  →  0", kBodySize, kAccent)));
        }
        return Section("@results", "scan", std::move(summary));
    }
    if (state.page_ == Page::ADVANCED) {
        return Section(
            "@advanced",
            "settings2",
            Build::Column().Gap(4).Children(
                StepperCell(
                    "@length",
                    std::to_string(state.length_ / 100) + "." +
                        std::to_string(100 + state.length_ % 100).substr(1) + " mm",
                    Bind(send, Command::LENGTH, -1),
                    Bind(send, Command::LENGTH, 1)),
                StepperCell(
                    "@smooth",
                    std::to_string(state.smooth_) + " %",
                    Bind(send, Command::SMOOTH, -1),
                    Bind(send, Command::SMOOTH, 1)),
                StepperCell(
                    "@iterations",
                    std::to_string(state.passes_),
                    Bind(send, Command::PASSES, -1),
                    Bind(send, Command::PASSES, 1)),
                ToggleCell("@lock", state.lock_, Bind(send, Command::LOCK)),
                ToggleCell("@live", state.patch_, Bind(send, Command::PATCH)),
                Button("@reset", Bind(send, Command::RESET), "rotate-ccw", kField)));
    }
    return Build::Column().Gap(kPanelGap).Children(
        Section(
            "@repair",
            "scan",
            Build::Column().Gap(8).Children(
                Row().Children(
                    Glyph("chevron-left", "@previousIssue", Bind(send, Command::PREVIOUS)),
                    Space(),
                    Label(std::array{"@edge", "@current", "@second", "@cross"}.at(state.issue_))
                        .Id("defect-name"),
                    Space(),
                    Glyph("chevron-right", "@next", Bind(send, Command::NEXT))),
                Row(5).Children(Build::ForEach(
                    std::array{0, 1, 2, 3},
                    [&](int i) {
                        return NumberButton(
                                   i + 1,
                                   Bind(send, Command::DIAGNOSE, i),
                                   state.issue_ == i ? kBlue : kField)
                            .Grow(1)
                            .Attr("flex-basis", 0)
                            .Height(31);
                    })),
                Label("@repairHint", kCaptionSize, kMuted).Attr("wrap", true).Height("auto"))),
        Section(
            "@recommended",
            "wand-sparkles",
            Build::Column().Gap(4).Children(
                DiagnosisCell(
                    "@manifold", "1", "edge", kAccent, Bind(send, Command::DIAGNOSE, 0)),
                DiagnosisCell(
                    "@watertight", "2", "hole", kAccent, Bind(send, Command::DIAGNOSE, 1)),
                DiagnosisCell(
                    "@intersection", "1", "cross", kAccent, Bind(send, Command::DIAGNOSE, 3)),
                SectionRule(),
                ToggleCell("@detail", state.detail_, Bind(send, Command::DETAIL)),
                ToggleCell("@original", state.original_, Bind(send, Command::ORIGINAL)),
                Button("@advanced", Bind(send, Command::ADVANCED), "settings2", kField)
                    .Id("advanced"))));
}

}
