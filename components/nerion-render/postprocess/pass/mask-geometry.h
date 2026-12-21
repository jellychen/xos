/**
 * @file mask-geometry.h
 * @brief Live geometry and projection used to delimit a range of post-processing effects.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_MASK_GEOMETRY_H
#define NXR_RENDER_POSTPROCESS_PASS_MASK_GEOMETRY_H

namespace XOS::Nerion {

class Scene;
class Camera;

namespace Detail {

/**
 * @brief Borrows the objects and camera whose raster coverage defines the mask.
 */
struct MaskGeometry {
    /**
     * @brief Object tree borrowed from the application while this mask is in use.
     */
    const Scene& scene_;

    /**
     * @brief Live camera whose aspect ratio follows the effect stack's extent.
     */
    const Camera& camera_;

    /**
     * @brief Apply effects outside the rendered geometry when true.
     */
    bool inverse_{};

    /**
     * @brief Replace prior coverage when true, otherwise update only the new fragments.
     */
    bool clear_{true};
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
