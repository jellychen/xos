/**
 * @file v.cc
 * @brief Supply render mode regions independently of window geometry.
 */

#include "v.h"
#include "../render-header/v.h"
#include "../render-engine/v.h"
#include "../render-properties/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the render mode contributions to their named slots.
 * @param slots Named regions receiving controls for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 */
void MountRender(Slots& slots, const State& state, const Dispatch& send, float width) {
    slots.header_        = RenderHeader(state, send, width);
    slots.inspector_bar_ = RenderEngine(state, send);
    slots.properties_    = RenderProperties(state, send);
    const bool trace     = state.tier_ == RenderTier::TRACE;
    auto       action    = Primary(
        trace ? "@renderStill" : "@imageExport",
        trace ? "play" : "camera",
        Bind(send, Command::IMAGE));
    slots.footer_ = action.Id(trace ? "trace-action" : "raster-action")
                        .Enabled(state.ViewportReady() && state.CanExport());
    slots.overlay_.reset();
}

/**
 * @brief React to a change in the active job without reflowing the inspector.
 * @param root Mounted workspace of the current document.
 * @param stage Render, stop or save intent.
 */
void ShowTraceAction(UI::ElementGroup& root, TraceStage stage) {
    const auto button = root.FindViewById("trace-action");
    if (!button) {
        return;
    }
    const bool ready  = stage == TraceStage::READY;
    const bool active = stage == TraceStage::RENDERING;
    button->SetTextContent(Translate(
        ready    ? "@imageExport"
        : active ? "@stopRender"
                 : "@renderStill"));
    button->SetAttribute(
        "svg-icon",
        LoadIconSource(
            ready    ? "save"
            : active ? "square"
                     : "play",
            SK_ColorWHITE));
}

}
