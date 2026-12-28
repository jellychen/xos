/** @file circular.h
 * @brief Shared construction in local support coordinates. Only previews are sampled.
 */
#ifndef APP_SR3D_MODEL_SURFACE_CIRCULAR_H
#define APP_SR3D_MODEL_SURFACE_CIRCULAR_H
#include "operation.h"
#include <span>

namespace XOS::Sr3d::Detail {
struct SurfaceModel;

struct CircularPath {
    glm::dvec3 center_, radial_, normal_;
    double     sweep_{};

    [[nodiscard]] glm::dvec3 At(double t) const {
        const double a = t * sweep_;
        return center_ + std::cos(a) * radial_ + std::sin(a) * glm::cross(normal_, radial_);
    }
};

[[nodiscard]] std::optional<CircularPath> SolveCircular(
    SurfaceTool                 tool,
    std::span<const glm::dvec3> points,
    bool                        flip = false,
    bool                        tilt = false);

// A third point subject to a radius or sweep constraint, in the current chord plane.
[[nodiscard]] std::optional<glm::dvec3> ConstrainCircular(
    glm::dvec3            first,
    glm::dvec3            last,
    glm::dvec3            cursor,
    std::optional<double> radius,
    std::optional<double> angle);

// Freeze the derivative of the native source curve, independent of later trimming.
[[nodiscard]] std::optional<PlaneFrame>
TangentSupport(const SurfaceModel& model, uint32_t id, double parameter);
}
#endif
