/**
 * @file surface.cc
 * @brief Publish edits to a MeshMaterial as an immutable scene recording input.
 */

#include "surface.h"
#include "../../svm/compiled-graph.h"
#include "../../svm/closure-set.h"

#include <limits>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Route mixed glass and opaque surfaces to the same backdrop pass as pure glass.
 * @return Whether at least one surface component can read transmitted light.
 */
bool MeshMaterial::Transmissive() const noexcept {
    const auto* standard = Standard();
    return standard && (standard->transmission_ > 0 ||
                        (standard->closures_ && standard->closures_->transmissive_));
}

/**
 * @brief Check the portal flag computed when publishing the reachable leaves.
 * @return Whether the surface can redirect a ray.
 */
bool MeshMaterial::HasRayPortal() const noexcept {
    const auto* surface = Standard();
    return surface && (surface->closures_ ? surface->closures_->ray_portal_
                                          : surface->microfacet_ == MicrofacetModel::RAY_PORTAL);
}

/**
 * @brief Inspect the filtered parameter set created during graph publication.
 * @return Borrowed variant valid while the compiled graph is retained, otherwise null.
 */
const MeshMaterial* MeshMaterial::ForwardGraph() const noexcept {
    return shader_program_ ? shader_program_->forward_.get() : nullptr;
}

/**
 * @brief Select the graph-owned color and lobes on a private draw snapshot.
 * @param graph Filtered parameter set borrowed from this material's published graph.
 */
void MeshMaterial::ApplyForwardGraph(const MeshMaterial& graph) {
    /*
     * A path portal blocks shadow rays, but its raster counterpart needs
     * a blended backdrop. Keep any explicit application blend request too.
     */
    transparent_ |= graph.HasRayPortal();
    color_   = graph.color_;
    map_     = graph.map_;
    shading_ = graph.shading_;
}

/**
 * @brief Copy renderable material settings without invoking application payload code.
 * @return Independent material without a prior publication.
 */
MeshMaterial MeshMaterial::CopyRenderState() const {
    MeshMaterial state{MeshBasicMaterial::CopyRenderState()};
    state.pass_index_     = pass_index_;
    state.shader_program_ = shader_program_;
    state.shading_        = shading_;
    return state;
}

/**
 * @brief Select sprite shading from the application material's raster and optical settings.
 * @param sprite Authored source for the sprite draw.
 * @return Material that can be retained by a frame without retaining the user payload.
 */
MeshMaterial MeshMaterial::CopyRenderState(const SpriteMaterial& sprite) {
    MeshMaterial state{sprite.CopyRenderState()};
    state.shading_ = static_cast<const SpriteParameters&>(sprite);
    return state;
}

/**
 * @brief Freeze current authored data and publish its next revision.
 */
void MeshMaterial::MarkNeedsUpdate() {
    if (publication_.version_ == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Mesh material version is exhausted");
    }
    const auto next = publication_.version_ + 1;
    // Retain only GPU-facing values so publication cannot copy an application payload.
    auto snapshot                   = std::make_shared<MeshMaterial>(CopyRenderState());
    snapshot->publication_.version_ = next;
    publication_.snapshot_          = std::move(snapshot);
    publication_.version_           = next;
}

}  // namespace XOS::Nerion
