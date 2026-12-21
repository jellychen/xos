/**
 * @file ssr-options.h
 * @brief Options for projecting screen-space reflections in a SceneView stack.
 */

#ifndef NXR_RENDER_POSTPROCESS_SSR_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_SSR_OPTIONS_H

#include <memory>
#include <optional>
#include <vector>

namespace XOS::Nerion {

class Object3D;

/**
 * @brief Controls the screen-space reflection ray, its visibility and output image.
 * @see PostEffect::Ssr
 */
struct SsrOptions {
    /**
     * @brief Select the composite or one of the intermediate buffers for inspection.
     */
    enum class Output {
        /**
         * @brief Blend reflections over the working View color.
         */
        COMPOSITE,

        /**
         * @brief Display the reflection layer with hit opacity and transparent misses.
         */
        REFLECTION,

        /**
         * @brief Display the scene depth, divided by the camera's clip range and inverted.
         */
        DEPTH,

        /**
         * @brief Display the encoded view-space mesh normals.
         */
        NORMAL,

        /**
         * @brief Display the visible receiver selection as white on black.
         */
        SELECTION,

        /**
         * @brief Forward the current View color without tracing reflections.
         */
        BEAUTY,
    };

    /**
     * @brief Maximum reflected layer opacity, between zero and one inclusive.
     */
    float opacity_{0.5f};

    /**
     * @brief Maximum perpendicular distance from the reflecting surface, in view-space units.
     */
    float max_distance_{180};

    /**
     * @brief Minimum hit tolerance between the reflection ray and sample geometry, in view units.
     */
    float thickness_{0.018f};

    /**
     * @brief Scale of the trace and blur rasters relative to the View, in the interval (0, 1].
     */
    float resolution_scale_{1};

    /**
     * @brief Apply two opacity-weighted cross filters to the reflection layer.
     */
    bool blur_{true};

    /**
     * @brief Fade hits smoothly as their distance approaches max_distance_.
     */
    bool distance_attenuation_{true};

    /**
     * @brief Reduce grazing-angle opacity based on the incident and reflected directions.
     */
    bool fresnel_{true};

    /**
     * @brief Accept the first front-facing depth crossing regardless of distance to the ray.
     */
    bool infinite_thickness_{false};

    /**
     * @brief Sample the View's previous accepted reflection composite to allow repeated bounces.
     */
    bool bouncing_{false};

    /**
     * @brief Optional list of receiver meshes. An empty list reflects nowhere.
     */
    std::optional<std::vector<std::weak_ptr<const Object3D>>> selected_;

    /**
     * @brief Image produced at this position in the SceneView stack.
     */
    Output output_{Output::COMPOSITE};

    /**
     * @brief Determine whether the effect needs geometry buffers for the next View update.
     * @return True when the selected output needs depth or normals.
     */
    [[nodiscard]] bool Enabled() const noexcept {
        return output_ != Output::BEAUTY && (output_ != Output::COMPOSITE ||
                                             (opacity_ > 0 && (!selected_ || !selected_->empty())));
    }

    /**
     * @brief Check whether this output needs the receiver mask as well as the geometry guide.
     * @return True for the mask diagnostic or a selective reflection output.
     */
    [[nodiscard]] bool UsesSelection() const noexcept {
        return output_ == Output::SELECTION ||
               (selected_ && (output_ == Output::COMPOSITE || output_ == Output::REFLECTION));
    }

    /**
     * @brief Check whether this active output advances reflection history.
     * @return True for a composited or reflection-only output with bouncing enabled.
     */
    [[nodiscard]] bool Bounces() const noexcept {
        return bouncing_ && Enabled() &&
               (output_ == Output::COMPOSITE || output_ == Output::REFLECTION);
    }
};

}  // namespace XOS::Nerion
#endif
