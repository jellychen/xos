/**
 * @file occlusion.h
 * @brief Occlusion for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_OCCLUSION_H
#define TS_SURFACE_PICKER_OCCLUSION_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/depth-buffer-u8-rgba.h"
#include "base/math/depth-buffer-f32.h"

namespace XOS::TS::Surface {

/**
 * @brief Occlusion for halfedge connectivity.
 */
class Occlusion final {
public:

    /**
     * @brief Initializes the occlusion with its default state.
     */
    Occlusion() = default;

    /**
     * @brief Checks for content.
     * @return True if geometry is available.
     */
    bool HasContent() const;

    /**
     * @brief Updates the buffer.
     * @param buffer Shared depth buffer f32 handle.
     */
    void SetBuffer(std::shared_ptr<XOS::TS::Math::DepthBufferF32> buffer);

    /**
     * @brief Updates the buffer.
     * @param buffer Shared depth buffer u8 color handle.
     */
    void SetBuffer(std::shared_ptr<XOS::TS::Math::DepthBufferU8Color> buffer);

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Tests whether the occlusion is enable.
     * @return True when the occlusion is enable.
     */
    bool IsEnable() const;

    /**
     * @brief Updates the enable.
     * @param enable Whether the option is enabled.
     */
    void SetEnable(bool enable);

    /**
     * @brief Tests the current selection query against the supplied geometry.
     * @param x X component.
     * @param y Y component.
     * @return Computed float.
     */
    float Pick(float x, float y) const;

    /**
     * @brief Compares the projected depth to the stored occlusion sample.
     * @param x X component.
     * @param y Y component.
     * @param depth Depth in model units.
     * @return True if the requested operation succeeds.
     */
    bool DepthTest(float x, float y, float depth = 0) const;

private:

    /**
     * @brief Flag controlling enable.
     */
    bool enable_ = true;

    /**
     * @brief Shared ownership of the buffer u8 color.
     */
    std::shared_ptr<XOS::TS::Math::DepthBufferU8Color> buffer_u8_color_;

    /**
     * @brief Shared ownership of the buffer f32.
     */
    std::shared_ptr<XOS::TS::Math::DepthBufferF32> buffer_f32_;
};

}

#endif
