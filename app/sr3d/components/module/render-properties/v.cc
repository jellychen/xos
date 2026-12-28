/**
 * @file v.cc
 * @brief Route the material, lighting, camera and trace inspectors.
 */

#include "v.h"
#include "m.h"
#include "../camera-settings/v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../material-uv/v.h"
#include "../material-settings/v.h"
#include "../light-settings/v.h"
#include "../environment-settings/v.h"
#include "../reference-image/v.h"
#include "../trace-settings/v.h"
#include "../raster-settings/v.h"
#include "../render-output/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the engine inspector accessible regardless of the current scene selection.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node RenderProperties(const State& state, const Dispatch& send) {
    auto panels = Build::Column().Gap(kPanelGap);
    switch (CurrentRenderPane(state)) {
    case RenderPane::MATERIAL:
        return panels.Children(MaterialSettings(state, send), MaterialUV(state.Surface(), send));
    case RenderPane::LIGHT:
        return panels.Children(LightSettings(state, send), EnvironmentSettings(state, send));
    case RenderPane::ENVIRONMENT: return panels.Children(EnvironmentSettings(state, send));
    case RenderPane::CAMERA:      return panels.Children(CameraSettings(state, send));
    case RenderPane::NORMAL:
    case RenderPane::HIGH:
        return panels.Children(RasterControls(state, send), RenderOutput(state, send));
    case RenderPane::TRACE:
        return panels.Children(TraceSettings(state, send), RenderOutput(state, send));
    case RenderPane::SELECTION:
        if (state.Single() && state.selected_objects_.contains(state.active_) &&
            static_cast<std::size_t>(state.active_) < state.objects_.size() &&
            state.objects_[state.active_].reference_) {
            return panels.Children(ReferenceInfo(state, send));
        }
        return panels.Children(Label("@pbrSelect", kBodySize, kMuted)
                                   .PaddingHorizontal(kPanelInset)
                                   .PaddingVertical(12)
                                   .Attr("wrap", true)
                                   .Height("auto"));
    case RenderPane::COUNT: break;
    }
    return panels;
}

}
