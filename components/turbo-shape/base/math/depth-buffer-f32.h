/**
 * @file depth-buffer-f32.h
 * @brief Depth buffer f32 for geometry primitives.
 */

#ifndef TS_BASE_MATH_DEPTH_BUFFER_F32_H
#define TS_BASE_MATH_DEPTH_BUFFER_F32_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Math {

/**
 * @brief Depth buffer f32 for geometry.
 */
class DepthBufferF32 final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the depth buffer f32 with its default state.
     */
    DepthBufferF32() = default;

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    DepthBufferF32* GetPtr() {
        return this;
    }

    /**
     * @brief Accesses the underlying data buffer.
     * @return Borrowed buffer reference, valid while the underlying storage is unchanged.
     */
    const std::vector<float>& Buffer() const;

    /**
     * @brief Checks whether the depth buffer f32 contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Changes the number of stored elements.
     * @param w Fourth component.
     * @param h Height or step length.
     * @param align Align.
     * @return True if the requested operation succeeds.
     */
    bool Resize(uint32_t w, uint32_t h, uint32_t align = 0);

    /**
     * @brief Retrieves the w of the depth buffer f32.
     * @return Computed uint32 t.
     */
    uint32_t W() const;

    /**
     * @brief Aligns the w.
     * @return Align w.
     */
    uint32_t AlignW() const;

    /**
     * @brief Retrieves the h of the depth buffer f32.
     * @return Computed uint32 t.
     */
    uint32_t H() const;

    /**
     * @brief Evaluates a picking query in normalized device coordinates.
     * @param x X component.
     * @param y Y component.
     * @return Pick ndc.
     */
    float PickNDC(float x, float y) const;

private:

    /**
     * @brief Homogeneous weight or fourth component.
     */
    uint32_t w_ = 0;

    /**
     * @brief Component H.
     */
    uint32_t h_ = 0;

    /**
     * @brief W align.
     */
    uint32_t w_align_ = 0;

    /**
     * @brief Buffer in storage order.
     */
    std::vector<float> buffer_;
};

}

#endif
