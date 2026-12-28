/**
 * @file v.cc
 * @brief Offer a single next action without covering the model.
 */

#include "v.h"
#include "../inspection-scan/v.h"
#include "../inspection-navigator/v.h"
#include "../layout/registration.h"
#include "../layout/v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../icon/v.h"

namespace XOS::Sr3d::Detail {

namespace {

/**
 * @brief Place four direct-selection targets on the sample inspection map.
 * @param state Index of the focused defect.
 * @param send Command sink for the numbered buttons.
 * @param width Current viewport width.
 * @param height Current viewport height.
 * @return A group in the same coordinate space as the inspection texture.
 */
Node Targets(const State& state, const Dispatch& send, float width, float height) {
    const auto                     map    = InspectionMap(width, height);
    constexpr std::array<float, 4> kX     = {.475f, .58f, .282f, .785f};
    constexpr std::array<float, 4> kY     = {.65f, .386f, .552f, .74f};
    constexpr std::array           kNames = {"@edge", "@current", "@second", "@cross"};
    auto                           group  = At(0, 0, width, height);
    for (int i = 0; i < 4; ++i) {
        const bool  active = state.issue_ == i;
        const float x      = map.left() + map.width() * kX[i];
        const float y      = map.top() + map.height() * kY[i];
        const float offset = std::clamp(map.width() * .045f, 22.f, 46.f);
        group.Children(
            At(x + offset - 15, y - offset - 15, 30, 30)
                .Id("pin-" + std::to_string(i))
                .Children(NumberButton(
                              i + 1, Bind(send, Command::DIAGNOSE, i), active ? kBlue : Tone("#28292e", "#eef0f3"))
                              .Attr("accessibility-label", Translate(kNames[i]))
                              .Padding(0)
                              .Width(30)
                              .Height(30)
                              .Radius(15)
                              .Attr(
                                  "box-shadow",
                                  active ? "0 0 0 2px #ffffff, 0 0 0 7px #44287fe5"
                                         : "0 2px 6px #66000000, 0 0 0 1px #99ffffff")));
    }
    return group;
}

}

/**
 * @brief Connect the inspection shortcut, defect targets and before/after labels.
 * @param state Active workflow and selection.
 * @param send Commands owned by the main controller.
 * @param canvas Renderer bounds in client points.
 * @return Overlay positioned in the canvas coordinate system.
 */
Node RepairGuide(const State& state, const Dispatch& send, const SkRect& canvas) {
    const float width  = canvas.width();
    const float height = canvas.height();
    auto        group  = At(canvas.left(), canvas.top(), width, height);
    if (!state.Single() || state.objects_[state.active_].hidden_ ||
        state.objects_[state.active_].locked_) {
        return group;
    }
    if (state.page_ == Page::SCAN) {
        group.Children(ScanOverlay(state, width, height));
    } else if (state.page_ == Page::OBJECT) {
        if (!state.RepairActive()) {
            return group;
        }
        if (state.preview_) {
            // Keep the comparison control stationary as the material changes underneath it.
            const auto choice = [&](bool original) {
                const bool active = original == state.preview_original_;
                return Button(original ? "@before" : "@after",
                              [send, active] {
                                  if (!active) {
                                      send(Command::AUDIT_COMPARE, 0);
                                  }
                              },
                              original ? "mesh" : "repair-mesh", active ? kBlue : "transparent")
                    .Id(original ? "compare-source" : "compare-result")
                    .Height(28).Radius(6).IconSize(15).PaddingHorizontal(10);
            };
            const auto room = std::max(180.f, width - 2 * kGizmoSize);
            group.Children(
                At((width - room) * .5f, kCanvasInset, room, kToolbarHeight).Center().Children(
                    Row(3).Id("repair-compare").Padding(4).Radius(9).Background(Tone("#f518181b", "#eef0f1f4"))
                        .Attr("box-shadow", "0 3px 12px #44000000, inset 0 0 0 0.5px #38ffffff")
                        .Children(choice(true), choice(false))));
        } else if (!state.Findings().empty()) {
            group.Children(InspectionNavigator(state, send, width));
        } else if (!state.auditing_ && state.report_ && !state.report_->clean_) {
            int first = 0;
            while (first < 3 && state.report_->Sites(first).empty()) {
                ++first;
            }
            if (first < 3) {
                group.Children(At(kCanvasInset, kCanvasInset, 210, kToolbarHeight)
                    .Id("repair-guide").Attr("align-items", "start")
                    .Children(Button("@locateFinding", Bind(send, Command::AUDIT_FOCUS, first),
                                     "focus", Tone("#ed19191b", "#eef0f1f4")).Height(32).Radius(8)));
            }
        }
    } else if (state.page_ == Page::INSPECT && state.outline_) {
        group.Children(Targets(state, send, width, height));
    } else if (state.page_ == Page::COMPARE) {
        group.Children(
            At(width * .5f, 0, 1, height).Background(Tone("#66676a", "#d0d6df")),
            At(0, height - 74, width, 52)
                .Id("pair-labels")
                .Children(Row(0).Children(Build::ForEach(std::array{false, true}, [&](bool after) {
                    return Build::Column()
                        .Width(width * .5f)
                        .Center()
                        .Children(Row(8)
                                      .Background(Tone("#202124", "#fcfcfd"))
                                      .Height(34)
                                      .Radius(10)
                                      .PaddingHorizontal(12)
                                      .Children(
                                          Icon(after ? "circle-check" : "scan", 16),
                                          Label(after ? "@after" : "@before", kBodySize)));
                }))));
    }
    return group;
}

}
