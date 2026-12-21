/**
 * @file gaussian-projection-cache.h
 * @brief Reuse compact Gaussian instances for unchanged cameras on one scene node.
 */

#ifndef NXR_RENDER_RENDERABLE_GAUSSIAN_PROJECTION_CACHE_H
#define NXR_RENDER_RENDERABLE_GAUSSIAN_PROJECTION_CACHE_H

#include "gaussian-depth-order.h"
#include "gaussian-projection-range.h"
#include "projected-gaussian.h"
#include "../core/matrix.h"
#include "../core/pixel-size.h"

#include <glm/mat3x3.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace XOS::Nerion {

class GaussianSplats;
class Geometry;

/**
 * @brief Retain two camera projections so ordinary and paired stereo Views can reuse uploads.
 */
class GaussianProjectionCache final {
public:

    /**
     * @brief Prepare scaled local axes and any view-independent colors after cloud validation.
     * @param cloud Immutable Gaussian records that this cache will project.
     */
    explicit GaussianProjectionCache(const GaussianSplats& cloud);

    /**
     * @brief Obtain immutable visible splats projected and depth-ordered for this draw.
     * @param cloud Source data and renderer-independent object settings.
     * @param clip Matrix mapping object coordinates to zero-to-one clip coordinates.
     * @param eye Matrix mapping object coordinates to camera coordinates.
     * @param extent Full physical target extent used by the adjusted projection.
     * @return Geometry, or null when all centers are outside the view.
     */
    [[nodiscard]] static std::shared_ptr<const Geometry> Project(
        const GaussianSplats& cloud,
        const Detail::Matrix& clip,
        const Detail::Matrix& eye,
        PixelSize             extent);

private:

    /**
     * @brief Cached camera inputs and their immutable GPU upload source.
     */
    struct Entry {
        /**
         * @brief Exact affine and clip transforms, pixel extent and resulting instance buffer.
         */
        Detail::Matrix                  clip_{};
        Detail::Matrix                  eye_{};
        PixelSize                       extent_{};
        std::shared_ptr<const Geometry> geometry_;
    };

    /**
     * @brief Protect cached uploads when separate renderer threads borrow the same node.
     */
    std::mutex mutex_;

    /**
     * @brief Least-recently used entry comes last.
     */
    std::array<Entry, 2> entries_;

    /**
     * @brief Cached local covariance factors and scene-linear colors for clouds without SH.
     */
    std::vector<glm::mat3> axes_;
    std::vector<Color>     linear_colors_;

    /**
     * @brief Reusable projection and sorting storage. Each worker writes its own source range.
     */
    std::vector<ProjectedGaussian>       projected_;
    std::vector<std::uint64_t>           order_;
    std::vector<GaussianProjectionRange> ranges_;
    Detail::GaussianDepthOrder           depth_order_;
};

}  // namespace XOS::Nerion
#endif
