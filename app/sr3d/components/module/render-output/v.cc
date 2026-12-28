/**
 * @file v.cc
 * @brief Use the same framing controls for all image exports.
 */

#include "v.h"

#include "../render-controls/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Set output framing and report file encoding.
 * @param state Document output resolution.
 * @param send Document command publisher.
 * @return One output section.
 */
Node RenderOutput(const State& state, const Dispatch& send) {
    return Section(
        "@renderOutput",
        "camera",
        Build::Column().Gap(9).Children(
            Row(1).Radius(7).Padding(3).Background(Tone("#161618", "#ffffff")).Children(
                RenderChoice(
                    "@fit", "frame-all", Bind(send, Command::RESOLUTION, 0), !state.resolution_),
                RenderChoice(
                    "1920 × 1080",
                    "render-frame",
                    Bind(send, Command::RESOLUTION, 1),
                    state.resolution_)),
            Row(6).Height(22).Children(
                Label("@format", kBodySize, kMuted),
                Space(),
                Label("PNG", kBodySize),
                SectionRule(true),
                Label("sRGB", kBodySize, kMuted))));
}

}
