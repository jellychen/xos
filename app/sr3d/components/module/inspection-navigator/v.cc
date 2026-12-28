/**
 * @file v.cc
 * @brief Present a compact navigator for one category of confirmed findings.
 */
#include "v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"

#include <algorithm>
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Report the current marked position, separately from total issue counts.
 * @param state Current inspection.
 * @return One-based index and number of available locations.
 */
std::string FindingCount(const State& state) {
    return std::to_string(state.finding_index_ + 1) + " / " +
           std::to_string(state.Findings().size());
}

/**
 * @brief Center the navigator in free camera space. Keep targets still during keyboard repeat.
 * @param state Active inspection and motion preference.
 * @param send Window-local action publisher.
 * @param width Logical width of the viewport.
 * @return Detached overlay.
 */
Node InspectionNavigator(const State& state, const Dispatch& send, float width) {
    constexpr std::array labels{"@topologyIssues", "@openEdges", "@cross"};
    constexpr std::array icons{"edge", "hole", "cross"};
    const int            row          = state.finding_row_;
    const auto           count        = state.Findings().size();
    const bool           multiple     = count > 1;
    const auto           digits       = std::to_string(count).size();
    const float          counterWidth = 19 + 14 * float(digits);
    const float          available    = std::max(150.f, width - 2 * kCanvasInset - 54 - kGizmoSize);
    const bool           named        = available >= counterWidth + 235;
    const auto           step         = [&](bool next) {
        const Key hint = next ? "@next" : "@previousIssue";
        return Glyph(
                   next ? "chevron-right" : "chevron-left",
                   hint,
                   Bind(send, Command::AUDIT_STEP, next ? 1 : -1))
            .Id("tip-" + std::string(hint))
            .Width(28)
            .Height(28)
            .IconSize(14)
            .Radius(6)
            .Enabled(multiple);
    };
    auto bar =
        Row(4)
            .Id("finding-navigator")
            .PaddingHorizontal(5)
            .Height(kToolbarHeight)
            .Background(Tone("#f318181b", "#eef0f1f4"))
            .Radius(10)
            .Attr("box-shadow", "0 3px 12px #44000000, inset 0 0 0 0.5px #38ffffff")
            .Children(
                Row(6).PaddingHorizontal(6).Children(
                    Icon(icons[row], 15),
                    Build::If(
                        named,
                        [&] {
                            const Key title = row == 1 && state.report_->openings_ ? "@boundaryLoops" : labels[row];
                            return Label(title, kBodySize, kText)
                                .Attr("text-vertical-align", "ink-center")
                                .Attr(
                                    "max-width", std::min(160.f, available - counterWidth - 157.f))
                                .Attr("text-overflow", "ellipsis");
                        })),
                HeaderDivider(),
                Build::If(multiple, [&] { return step(false); }),
                Label(FindingCount(state), kBodySize, kText, "center")
                    .Id("finding-count")
                    .Attr("text-vertical-align", "ink-center")
                    .Width(counterWidth),
                Build::If(multiple, [&] { return step(true); }),
                HeaderDivider(),
                Glyph("action-cancel", "@leaveFinding", Bind(send, Command::AUDIT_FOCUS, -1))
                    .Id("tip-@leaveFinding")
                    .Width(28)
                    .Height(28)
                    .IconSize(14)
                    .Radius(6));
    const float center = width >= 600 ? width * .5f : width * .5f - 18;
    return At(center - available * .5f, kCanvasInset, available, kToolbarHeight)
        .Center()
        .Children(Fade(std::move(bar), state.animate_));
}

}
