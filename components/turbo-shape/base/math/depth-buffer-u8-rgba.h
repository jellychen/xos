/**
 * @file depth-buffer-u8-rgba.h
 * @brief Depth buffer u8 rgba for geometry primitives.
 */

#ifndef TS_BASE_MATH_DEPTH_BUFFER_U8_RGBA_H
#define TS_BASE_MATH_DEPTH_BUFFER_U8_RGBA_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Math {

/**
 * @brief Depth buffer u8 color for geometry.
 */
class DepthBufferU8Color final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the depth buffer u8 color with its default state.
     */
    DepthBufferU8Color() = default;

    /**
     * @brief RGBA for geometry.
     */
    struct RGBA {
        /**
         * @brief Component R.
         */
        uint8_t r_;

        /**
         * @brief Component G.
         */
        uint8_t g_;

        /**
         * @brief Second component.
         */
        uint8_t b_;

        /**
         * @brief First component.
         */
        uint8_t a_;
    };

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    DepthBufferU8Color* GetPtr() {
        return this;
    }

    /**
     * @brief Accesses the underlying data buffer.
     * @return Borrowed buffer reference, valid while the underlying storage is unchanged.
     */
    const std::vector<RGBA>& Buffer() const;

    /**
     * @brief Checks whether the depth buffer u8 color contains no elements.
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
     * @brief Retrieves the w of the depth buffer u8 color.
     * @return Computed uint32 t.
     */
    uint32_t W() const;

    /**
     * @brief Aligns the w.
     * @return Align w.
     */
    uint32_t AlignW() const;

    /**
     * @brief Retrieves the h of the depth buffer u8 color.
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
    std::vector<RGBA> buffer_;
};

}

#endif
