/**
 * @file trace-environment.h
 * @brief Importance distribution for HDR environment lighting.
 */

#ifndef NXR_RENDER_TRACER_TRACE_ENVIRONMENT_H
#define NXR_RENDER_TRACER_TRACE_ENVIRONMENT_H

#include "trace-scene.h"

#include <memory>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Sample a piecewise constant probability density over equal-solid-angle cells.
 */
class TraceEnvironment final {
public:

    /**
     * @brief Construct an empty environment distribution.
     */
    TraceEnvironment() = default;

    /**
     * @brief Use cached importance weights or build the distribution for a new radiance field.
     * @param scene Captured IBL inputs and rotation.
     * @param stop Render cancellation token.
     */
    TraceEnvironment(const TraceScene& scene, TraceStopToken stop);

    /**
     * @brief Sample one direction from the incident radiance distribution.
     * @param random Independent selector, longitude and height samples in [0, 1).
     * @return World direction with a matching Pdf() value.
     */
    [[nodiscard]] glm::vec3 Sample(glm::vec3 random) const noexcept;

    /**
     * @brief Evaluate the directional density of the importance distribution.
     * @param direction Unit direction in the sky's world space.
     * @return Density per steradian, or zero if the scene has no IBL.
     */
    [[nodiscard]] float Pdf(glm::vec3 direction) const noexcept;

    /**
     * @brief Test whether the render has a usable HDR environment.
     * @return True when Sample can be called.
     */
    [[nodiscard]] bool Available() const noexcept {
        return uniform_ || bool(cdf_);
    }

    /**
     * @brief Report spatially constant incident radiance stored as a single texel.
     * @return True when the environment can use an analytic directional distribution.
     */
    [[nodiscard]] bool Uniform() const noexcept {
        return uniform_;
    }

    /**
     * @brief Share the equal-area importance distribution with the frame cache or device.
     * @return Cumulative weight in row order, null when the sampler needs no table.
     */
    [[nodiscard]] std::shared_ptr<const std::vector<float>> TakeDistribution() && noexcept {
        return std::move(cdf_);
    }

private:

    /**
     * @brief Inclusive cumulative weights in latitude-major order.
     */
    std::shared_ptr<const std::vector<float>> cdf_;

    /**
     * @brief Constant non-disabled radiance represented by a uniform sphere PDF.
     */
    bool uniform_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_ENVIRONMENT_H
