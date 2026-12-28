/**
 * @file v.cc
 * @brief Visualize the three ordered diagnostic passes without affecting the scene.
 */

#include "v.h"
#include "../layout/registration.h"
#include "../scene-layer/v.h"
#include <algorithm>
#include "../layout/v.h"
#include "../section/v.h"
#include "../icon/v.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Calculate the duration of one demonstration pass.
 * @param state Active inspection type and motion preference.
 * @return Milliseconds before the next sample result.
 */
int ScanDuration(const State& state) {
    return !state.animate_ ? 360 : state.rechecking_ ? 655 : 880;
}

namespace {

/**
 * @brief Map the current operation to a short localized status.
 * @param index Active pass.
 * @return Resource key.
 */
Key TaskName(int index) {
    return std::array{"@scanEdge", "@scanHole", "@scanCross"}.at(index);
}

/**
 * @brief Compose one row with a running, queued or completed status.
 * @param state Inspection state.
 * @param index Row in execution order.
 * @return Noninteractive job row.
 */
Node TaskRow(const State& state, int index) {
    const bool done   = index < state.pass_;
    const bool active = index == state.pass_;
    const auto result = state.rechecking_ ? "@scanClear" : index == 1 ? "2" : "1";
    const auto status = active ? "@scanRunning" : done ? result : "@scanWait";
    const auto ink = active ? kAccent : done ? kText : kMuted;
    return Row(9)
        .Height(34)
        .PaddingHorizontal(10)
        .Radius(6)
        .Background(active ? Tone("#213e63", "#dee9f9") : "transparent")
        .Children(
            Icon(
                done && state.rechecking_ ? "circle-check"
                                          : std::array{"edge", "hole", "cross"}.at(index),
                17),
            Label(
                std::array{"@manifold", "@watertight", "@intersection"}.at(index),
                kBodySize,
                active ? kText : kMuted)
                .Grow(1)
                .Attr("flex-basis", 0)
                .Attr("text-overflow", "ellipsis"),
            Label(status, kCaptionSize, ink));
}

}

/**
 * @brief Present an ordered inspection queue with one active job.
 * @param state Current pass and result type.
 * @return Sidebar content.
 */
Node ScanTasks(const State& state) {
    return Section(
        state.rechecking_ ? "@flowCheck" : "@health",
        "scan",
        Build::Column().Gap(10).Children(
            Row(7).Children(
                Label(TaskName(state.pass_), kBodySize),
                Space(),
                Label(std::to_string(state.pass_ + 1) + " / 3", kBodySize, kAccent)),
            Row(5).Children(Build::ForEach(
                std::array{0, 1, 2},
                [&](int index) {
                    return Build::Column()
                        .Grow(1)
                        .Attr("flex-basis", 0)
                        .Height(4)
                        .Radius(2)
                        .Attr("clip-to-outline", true)
                        .Background(index < state.pass_ ? kBlue : kField)
                        .Children(Build::If(index == state.pass_, [&] {
                            return Build::Column()
                                .Id("pass-progress")
                                .Width("100%")
                                .Height(4)
                                .Background(kAccent);
                        }));
                })),
            Build::Column().Gap(3).Children(
                TaskRow(state, 0), TaskRow(state, 1), TaskRow(state, 2)),
            SectionRule(),
            Label("@demo", kCaptionSize, kMuted)));
}

/**
 * @brief Place the scanning band in a clipped canvas overlay.
 * @param state Current task.
 * @param width Canvas width.
 * @param height Canvas height.
 * @return Noninteractive visual overlay.
 */
Node ScanOverlay(const State& state, float width, float height) {
    const bool check   = state.rechecking_;
    auto       overlay = At(0, 0, width, height).Attr("clip-to-outline", true).Radius(kPanelRadius);
    if (state.animate_) {
        /*
         * The scan is a transparent compositor layer. It never mutates mesh data.
         */
        const bool reverse = state.pass_ == 1;
        const auto map     = InspectionMap(width, height);
        overlay.Children(
            At(width * .085f, 0, width * .83f, 74)
                .Id("scan-band")
                .Attr("clip-to-outline", true)
                .Opacity(0)
                .Attr(
                    "background-gradient",
                    reverse ? "270 #002973d6 #422973d6" : "90 #002973d6 #422973d6")
                .Children(
                    Build::If(
                        !check,
                        [&] {
                            return SceneLayer(
                                       "defects",
                                       map.left() - width * .085f,
                                       map.top(),
                                       map.width(),
                                       map.height())
                                .Id("scan-mesh")
                                .Opacity(.80f);
                        }),
                    At(0, reverse ? 0 : 72, width * .83f, 1.5f)
                        .Background(kText)
                        .Attr("box-shadow", "0 0 11px #ca2973d6")));
    }
    overlay.Children(At(0, height - 73, width, 50)
                         .Center()
                         .Children(Row(10)
                                       .Height(42)
                                       .PaddingHorizontal(15)
                                       .Radius(12)
                                       .Background(Tone("#ee191a1e", "#eef0f1f4"))
                                       .Children(
                                           Icon("scan", 18),
                                           Label(TaskName(state.pass_), kBodySize),
                                           Label(
                                               "0" + std::to_string(state.pass_ + 1) + " / 03",
                                               kCaptionSize,
                                               kAccent))));
    return overlay;
}

/**
 * @brief Synchronize beam travel and progress with one inspection task.
 * @param root Mounted workspace.
 * @param state Current inspection sequence.
 * @param elapsed Milliseconds since the current pass began.
 */
void AnimateScan(UI::ElementGroup& root, const State& state, float elapsed) {
    const int   duration  = ScanDuration(state) - 20;
    const float start     = std::clamp(elapsed / duration, 0.f, 1.f);
    const int   remaining = std::max(1, duration - static_cast<int>(elapsed));
    const auto  bar       = root.FindViewById("pass-progress");
    if (bar) {
        bar->SetTransformOrigin({0, YGUnitPoint}, {0, YGUnitPoint});
        const auto advance = [start](UI::Element& item, double t) {
            const float p = start + (1 - start) * static_cast<float>(t);
            item.SetTransform(SkMatrix::Scale(std::max(.015f, p), 1));
        };
        advance(*bar, 0);
        bar->Animate().Duration(remaining).OnUpdate(advance).Play();
    }
    if (auto beam = root.FindViewById("scan-band")) {
        const float travel  = std::max(0.f, root.GetBounds().height() - 173);
        const bool  reverse = state.pass_ == 1;

        /*
         * Countertranslate the registered mesh so the moving mask reveals the
         * stationary triangulation under the beam without moving the model.
         */
        const auto mesh  = root.FindViewById("scan-mesh");
        const auto sweep = [travel, reverse, mesh, start](UI::Element& item, double t) {
            const float p = start + (1 - start) * static_cast<float>(t);
            item.SetOpacity(std::clamp(std::min(p, 1 - p) * 7, 0.f, 1.f));
            const float y = travel * (reverse ? 1 - p : p);
            item.SetTransform(SkMatrix::Translate(0, y));
            if (mesh) {
                mesh->SetTransform(SkMatrix::Translate(0, -y));
            }
        };
        sweep(*beam, 0);
        beam->Animate().Duration(remaining).OnUpdate(sweep).Play();
    }
}

}
