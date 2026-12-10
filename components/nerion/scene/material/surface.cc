/**
 * @file surface.cc
 * @brief Publish edits to a MeshMaterial as an immutable scene recording input.
 */

#include "surface.h"

#include <limits>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Copy renderable material settings without invoking application payload code.
 * @return Independent material without a prior publication.
 */
MeshMaterial MeshMaterial::CopyRenderState() const {
    MeshMaterial state{MeshBasicMaterial::CopyRenderState()};
    state.shading_ = shading_;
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
