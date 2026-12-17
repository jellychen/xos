/**
 * @file occlusion.cc
 * @brief Occlusion for halfedge mesh.
 */

#include "occlusion.h"

namespace XOS::TS::Surface {

/**
 * @brief Checks for content.
 * @return True if geometry is available.
 */
bool Occlusion::HasContent() const {
    return !!buffer_f32_ && !!buffer_u8_color_;
}

/**
 * @brief Updates the buffer.
 * @param buffer Shared depth buffer f32 handle.
 */
void Occlusion::SetBuffer(std::shared_ptr<XOS::TS::Math::DepthBufferF32> buffer) {
    buffer_f32_      = std::move(buffer);
    buffer_u8_color_ = {};
}

/**
 * @brief Updates the buffer.
 * @param buffer Shared depth buffer u8 color handle.
 */
void Occlusion::SetBuffer(std::shared_ptr<XOS::TS::Math::DepthBufferU8Color> buffer) {
    buffer_u8_color_ = std::move(buffer);
    buffer_f32_      = {};
}

/**
 * @brief Restores the initial state.
 */
void Occlusion::Reset() {
    buffer_f32_      = nullptr;
    buffer_u8_color_ = nullptr;
}

/**
 * @brief Tests whether the occlusion is enable.
 * @return True when the occlusion is enable.
 */
bool Occlusion::IsEnable() const {
    return enable_;
}

/**
 * @brief Updates the enable.
 * @param enable Whether the option is enabled.
 */
void Occlusion::SetEnable(bool enable) {
    enable_ = enable;
}

/**
 * @brief Tests the current selection query against the supplied geometry.
 * @param x X component.
 * @param y Y component.
 * @return Computed float.
 */
float Occlusion::Pick(float x, float y) const {
    if (buffer_f32_) {
        return buffer_f32_->PickNDC(x, y);
    } else if (buffer_u8_color_) {
        return buffer_u8_color_->PickNDC(x, y);
    }

    return 1.0f;
}

/**
 * @brief Compares the projected depth to the stored occlusion sample.
 * @param x X component.
 * @param y Y component.
 * @param depth Depth in model units.
 * @return True if the requested operation succeeds.
 */
bool Occlusion::DepthTest(float x, float y, float depth) const {
    if (!enable_) {
        return true;
    } else {
        return depth <= Pick(x, y);
    }
}

}
