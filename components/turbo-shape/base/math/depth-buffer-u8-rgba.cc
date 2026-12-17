/**
 * @file depth-buffer-u8-rgba.cc
 * @brief Depth buffer u8 rgba for geometry primitives.
 */

#include "depth-buffer-u8-rgba.h"

#include "vector.h"
#include "base/containers/packing.h"
#include "base/containers/bits.h"

namespace XOS::TS::Math {

/**
 * @brief Accesses the underlying data buffer.
 * @return Borrowed buffer reference, valid while the underlying storage is unchanged.
 */
const std::vector<DepthBufferU8Color::RGBA>& DepthBufferU8Color::Buffer() const {
    return buffer_;
}

/**
 * @brief Checks whether the depth buffer u8 color contains no elements.
 * @return True when the active range is empty.
 */
bool DepthBufferU8Color::Empty() const {
    return buffer_.empty();
}

/**
 * @brief Changes the number of stored elements.
 * @param w Fourth component.
 * @param h Height or step length.
 * @param align Align.
 * @return True if the requested operation succeeds.
 */
bool DepthBufferU8Color::Resize(uint32_t w, uint32_t h, uint32_t align) {
    if (w == 0 || h == 0) {
        return false;
    }

    uint32_t wAlign = w;
    if (align > 0) {
        assert(XOS::TS::Base::IsPowerOfTwo(align));
        wAlign = XOS::TS::Base::Align(w, align);
    }

    if (w_ == w && h_ == h && w_align_ == wAlign) {
        return true;
    }

    w_       = w;
    h_       = h;
    w_align_ = wAlign;

    buffer_.resize(wAlign * h_);

    return true;
}

/**
 * @brief Retrieves the w of the depth buffer u8 color.
 * @return Computed uint32 t.
 */
uint32_t DepthBufferU8Color::W() const {
    return w_;
}

/**
 * @brief Aligns the w.
 * @return Align w.
 */
uint32_t DepthBufferU8Color::AlignW() const {
    return w_align_;
}

/**
 * @brief Retrieves the h of the depth buffer u8 color.
 * @return Computed uint32 t.
 */
uint32_t DepthBufferU8Color::H() const {
    return h_;
}

/**
 * @brief Evaluates a picking query in normalized device coordinates.
 * @param x X component.
 * @param y Y component.
 * @return Pick ndc.
 */
float DepthBufferU8Color::PickNDC(float x, float y) const {
    if (buffer_.empty()) {
        return 1.0;
    }

    if (x < -1 || x > 1) {
        return 1.0;
    }
    if (y < -1 || y > 1) {
        return 1.0;
    }

    uint32_t px = (x + 1.0f) / 2.0f * w_;
    uint32_t py = (y + 1.0f) / 2.0f * h_;
    px          = px > 0 ? px - 1 : px;
    py          = py > 0 ? py - 1 : py;

    const auto& rgba = buffer_[py * w_align_ + px];
    return Base::Packing::RGBA2Depth(rgba.r_, rgba.g_, rgba.b_, rgba.a_);
}

}
