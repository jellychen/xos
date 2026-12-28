/**
 * @file v.cc
 * @brief Keep patch scope and physical limits beside the measured findings.
 */
#include "v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../transform-field/v.h"
#include "common/format/format.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Use the largest measured diameter as the scrub range and keep typed limits stable.
 * @param state Current millimeter threshold and source diagnosis.
 * @param send Scope control dispatcher.
 * @return A drag or double-click numeric field committing a single limit.
 */
Node LimitField(const State& state, const Dispatch& send) {
    const int value   = state.repair_plan_.limit_;
    int       maximum = std::max(value, 100);
    for (const auto& site : state.report_->Sites(1)) {
        maximum = std::max(
            maximum, std::min(RepairPlan::kMaxLimit, RepairPlan::Threshold(site.diameter_)));
    }
    return Build::Column().Height(27).Width("47%").OnCreate<UI::ElementGroup>(
        [send, value, maximum](UI::ElementGroup& host) {
            auto field =
                std::make_shared<TransformField>("opening-limit", Translate("@maxOpening"));
            host.AddChild(field);
            field->BindInteger(
                value,
                1,
                maximum,
                " mm",
                [send](float next) { send(Command::REPAIR_LIMIT, int(next)); },
                100);
        });
}

}

std::string OpeningLabel(const State& state) {
    if (state.report_) {
        const auto sites = state.report_->Sites(1);
        if (state.ActiveOpening() < sites.size()) {
            const auto size = sites[state.ActiveOpening()].diameter_;
            if (size < .01) {
                return "< 0.01 mm";
            }
            const auto threshold = RepairPlan::Threshold(size);
            if (threshold <= RepairPlan::kMaxLimit && std::round(size * 100.) < threshold) {
                return Common::Format("≤ {:.2f} mm", threshold / 100.);
            }
            return Common::Format("{:.2f} mm", size);
        }
    }
    return "—";
}

Node RepairScope(const State& state, const Dispatch& send) {
    using Scope                   = RepairPlan::Scope;
    const auto           scope    = state.repair_plan_.scope_;
    constexpr std::array kChoices = {"@scopeAll", "@scopeSingle", "@scopeSmall"};
    constexpr std::array kIcons   = {"repair-mesh", "focus", "ruler"};
    auto                 choices  = Row(2).Padding(3).Radius(8).Background(Tone("#18181a", "#ffffff"));
    for (int i = 0; i < int(kChoices.size()); ++i) {
        const bool active = int(scope) == i;
        choices.Children(Button(
                             kChoices[i],
                             Bind(send, Command::REPAIR_SCOPE, i),
                             kIcons[i],
                             active ? kBlue : "transparent")
                             .Id("repair-scope-" + std::to_string(i))
                             .IconSize(14)
                             .IconGap(4)
                             .Height(26)
                             .Radius(5)
                             .PaddingHorizontal(3)
                             .Grow(1)
                             .Attr("flex-basis", 0));
    }
    auto column = Build::Column().Gap(8).Children(std::move(choices));
    if (scope == Scope::CURRENT && !state.PatchCount()) {
        return column.Children(
            Button("@locateFinding", Bind(send, Command::AUDIT_FOCUS, 1), "focus", kField)
                .Height(27));
    }
    if (scope == Scope::CURRENT) {
        column.Children(Row(6).Height(24).Children(
            Label("@openingWidth", kBodySize, kMuted).Grow(1).Attr("flex-basis", 0),
            Label(OpeningLabel(state), kBodySize, kAccent).Id("opening-size")));
    } else if (scope == Scope::SMALL) {
        column.Children(Row(6).Children(
            Label("@maxOpening", kBodySize, kMuted)
                .Grow(1)
                .Attr("flex-basis", 0)
                .Attr("wrap", true)
                .Height("auto"),
            LimitField(state, send)));
    }
    if (scope == Scope::CURRENT && state.report_->openings_ == 1) {
        return column;
    }
    const auto hint = scope == Scope::ALL       ? "@previewClosure"
                      : scope == Scope::CURRENT ? "@singleOpeningHint"
                      : state.PatchCount()      ? "@smallOpeningHint"
                                                : "@noSmallOpening";
    column.Children(Label(hint, kCaptionSize, kMuted).Attr("wrap", true).Height("auto"));
    return column;
}
}
