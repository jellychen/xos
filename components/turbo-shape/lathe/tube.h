/**
 * @file tube.h
 * @brief Sweeps an editable spatial curve into an indexed polygon mesh.
 */

#ifndef TS_LATHE_TUBE_H
#define TS_LATHE_TUBE_H

#include "tube-options.h"
#include "soup/soup.h"

#include <functional>
#include <memory>
#include <span>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Lathe {

/**
 * @brief One curve control with optional cross section and cubic handles.
 */
struct TubePoint {
    /**
     * @brief Center of the control in object space.
     */
    glm::vec3 position_{0};

    /**
     * @brief Strictly positive outer radius.
     */
    float radius_ = 1;

    /**
     * @brief Unwrapped section angle in radians.
     */
    float tilt_ = 0;

    /**
     * @brief Offset from this point to the incoming Bezier handle.
     */
    glm::vec3 incoming_{0};

    /**
     * @brief Offset from this point to the outgoing Bezier handle.
     */
    glm::vec3 outgoing_{0};

    /**
     * @brief Section override with one point per side in perimeter order.
     */
    std::span<const glm::vec2> profile_{};
};

/**
 * @brief Builds a checked tube without retaining references to the path or profiles.
 */
class Tube final {
public:

    /**
     * @brief Fits an editable control polygon to a freehand stroke in model units.
     * @param samples Ordered 3D samples with optional consecutive duplicates.
     * @param radius Base radius assigned to retained controls.
     * @param tolerance Maximum distance from an input sample to the simplified polyline.
     * @param closed Simplify the seam as part of a closed path.
     * @return Editable controls or an empty list if the stroke collapses.
     */
    [[nodiscard]] static std::vector<TubePoint> Stroke(
        std::span<const glm::vec3> samples,
        float                      radius,
        float                      tolerance = 0,
        bool                       closed    = false);

    /**
     * @brief Projects all controls and offsets them along the hit normals atomically.
     * @param path Editable controls. A miss leaves every control unchanged.
     * @param project Callable accepting an input position and writing the hit and normal.
     * @param offset Signed offset measured in local control radii.
     * @return True when every control was projected to a finite point.
     */
    [[nodiscard]] static bool Snap(
        std::span<TubePoint>                                          path,
        const std::function<bool(glm::vec3, glm::vec3&, glm::vec3&)>& project,
        float                                                         offset = 0);

    /**
     * @brief Sweeps a path with a common base radius.
     * @param path Centerline controls without a duplicated closing point.
     * @param radius Positive outer radius in model units.
     * @param options Optional shape, sampling and topology controls.
     * @return Owned mesh, or null on invalid input, overflow, collapse or self contact.
     */
    [[nodiscard]] static std::shared_ptr<Soup>
    Build(std::span<const glm::vec3> path, float radius, const TubeOptions& options = {});

    /**
     * @brief Sweeps editable controls with interpolated radii, tilt and profile.
     * @param path Spatial controls ordered along the curve.
     * @param options Optional shape, sampling and topology controls.
     * @return Checked mesh, or null if the sweep cannot be represented safely.
     */
    [[nodiscard]] static std::shared_ptr<Soup> Build(
        std::span<const TubePoint> path,
        const TubeOptions&         options = {});
};

}

#endif
