/**
 * @file cube-render-target.cc
 * @brief Validate the dimensions and establish one logical cube capture identity.
 */

#include "cube-render-target.h"
#include "cube-layout.h"
#include "ibl/environment.h"
#include "../core/pixel-size.h"

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Reserve a cube identity without allocating GPU storage until the first capture.
 * @param faceSize Interior extent of each square face in pixels.
 * @param hdr Select half-float color for radiance beyond one.
 * @throws std::invalid_argument If the padded atlas exceeds the framebuffer extent limit.
 */
CubeRenderTarget::CubeRenderTarget(int faceSize, bool hdr) : face_size_(faceSize), hdr_(hdr) {
    // The tile uses a one-pixel overscan around its nominal 90-degree projection.
    if (faceSize < 1 || faceSize > Detail::maxFramebufferExtent / Detail::kCubeColumns - 2) {
        throw std::invalid_argument("Cube render target face size exceeds the atlas limit");
    }
    texture_ = std::shared_ptr<const CubeTexture>(new CubeTexture(PostCapture{}));
}

/**
 * @brief Opt in to the environment bake before the next cube update.
 * @return Shared linear environment handle, retaining its identity across updates.
 */
std::shared_ptr<const Environment> CubeRenderTarget::GetEnvironment() {
    if (!environment_) {
        // Both logical identities must exist before a camera can schedule the prefilter.
        auto storage    = std::make_shared<const std::byte>();
        environment_    = std::shared_ptr<const Environment>(new Environment(PostCapture{}));
        filter_storage_ = std::move(storage);
    }
    return environment_;
}

}  // namespace XOS::Nerion
