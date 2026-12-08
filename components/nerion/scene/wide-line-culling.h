/**
 * @file wide-line-culling.h
 * @brief Select immutable ranges of wide-line instances for one physical View.
 */

#ifndef NXR_SCENE_WIDE_LINE_CULLING_H
#define NXR_SCENE_WIDE_LINE_CULLING_H

#include "../core/matrix.h"
#include "../core/pixel-size.h"
#include "draw-range.h"

#include <optional>
#include <vector>

namespace XOS::Nerion {
class Geometry;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Bound the screen-space stroke quads before submitting immutable instance ranges.
 */
class WideLineCulling final {
public:

    /**
     * @brief Initialize conservative raster dimensions shared by all strokes in this View.
     * @param raster Componentwise minimum of the target and its subpixel sample extent.
     * @param pixelRatio Number of physical pixels in one logical View unit.
     */
    WideLineCulling(PixelSize raster, float pixelRatio) noexcept;

    /**
     * @brief Select visible ranges in the original order, retaining uncertain bounds.
     * @param geometry Wide-line geometry with shared endpoint bounds.
     * @param clipFromLocal Centered local-to-clip transform used by the color pass.
     * @param width The screen-space stroke width in logical View units.
     * @param selected Nonempty authored interval in the shared stroke stream.
     * @return Nullopt for the whole interval, an empty vector when culled, or ordered ranges.
     */
    [[nodiscard]] std::optional<std::vector<DrawRange>>
    Select(const Geometry& geometry, const Matrix& clipFromLocal, float width, DrawRange selected) const;

private:

    /**
     * @brief Physical raster extent used to bound width and sample offsets.
     */
    PixelSize raster_;

    /**
     * @brief Logical-to-physical stroke scale for the current View.
     */
    float pixel_ratio_;
};

}  // namespace XOS::Nerion::Detail
#endif
