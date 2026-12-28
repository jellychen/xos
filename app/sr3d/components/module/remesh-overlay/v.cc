/**
 * @file v.cc
 * @brief Place comparison captions within the visible portions of each mesh.
 */
#include "v.h"

#include "../base/mesh-count.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Hide counts first when either half becomes too narrow.
 * @param state Current reconstruction and split presentation.
 * @param canvas Dashboard rectangle in window coordinates.
 * @return Native input region with non-interactive captions.
 */
Node RemeshOverlay(const State& state, const SkRect& canvas) {
    auto region = At(canvas.left(), canvas.top(), canvas.width(), canvas.height());
    if (const auto& data = state.reconstruction_.comparison_) {
        const bool  voxel = state.remesh_settings_.voxel_;
        const float width = canvas.width();
        const float split = state.remesh_view_ == 1 ? width * state.remesh_split_ * .001f
                                                   : state.remesh_view_ == 0 ? width : 0.f;
        const auto caption = [&](bool after, float left, float room) {
            if (room < 78) {
                return;
            }
            const auto key = !after ? "@rmBefore" : voxel ? "@rmVoxel" : "@rmQuad";
            const auto svg = !after ? "remesh-source" : voxel ? "remesh-voxel" : "remesh-quad";
            const auto count = MeshCount(after ? data->result_ : data->original_);
            region.Children(
                At(left, kCanvasInset, room, 27).Attr("align-items", "start").Children(
                    Row(6).Radius(6).Height(27).PaddingHorizontal(9)
                        .Background(Tone("#e31a1a1d", "#edf6f7fb"))
                        .Children(Icon(svg, 13), Label(key, kCaptionSize),
                                  Build::If(room >= 148, [&] {
                                      return Label(count, kCaptionSize, after ? kAccent : kMuted);
                                  }))));
        };
        caption(false, kCanvasInset, split - 2 * kCanvasInset);
        caption(true, split + kCanvasInset, width - split - 110);
    }
    return region;
}

}
