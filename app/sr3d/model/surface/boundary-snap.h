/** @file boundary-snap.h
 * @brief Rank drawing anchors and recover exact positions from native edges and faces.
 */
#ifndef APP_SR3D_MODEL_SURFACE_BOUNDARY_SNAP_H
#define APP_SR3D_MODEL_SURFACE_BOUNDARY_SNAP_H
#include "model.h"
#include <functional>

namespace XOS::Sr3d::Detail {
enum class SnapFeature {
    VERTEX,
    MIDPOINT,
    CROSSING,
    EDGE,
    CURVE,
    CONTROL,
    FACE,
    CENTER
};

struct StrokeSnap {
    SnapFeature feature_;
    glm::dvec3  position_;

    glm::dvec3 OnSupport(const SketchPlane& plane, bool planar) const {
        auto local = plane.Local3(position_);
        if (planar || std::abs(local.z) < 1.e-8) {
            local.z = 0.;
        }
        return local;
    }
};

// The viewport selects the frontmost triangle. Use it only to identify a
// native body and face, never to interpolate a point on the display mesh.
class FaceSnapIndex {
public:

    [[nodiscard]] std::optional<StrokeSnap> Hit(
        const SurfaceModel&                    model,
        uint32_t                               triangle,
        const glm::dmat4&                      clip,
        glm::dvec2                             size,
        glm::dvec2                             cursor,
        const std::function<bool(glm::dvec3)>& visible);

private:

    std::weak_ptr<const ExactGeometry>          source_;
    uint32_t                                    piece_{};
    std::shared_ptr<const struct FaceSnapQuery> query_;
};

// Rank targets in screen pixels. Return exact coordinates in the source model.
[[nodiscard]] std::optional<StrokeSnap> FindStrokeSnap(
    const SurfaceModel&                    model,
    const glm::dmat4&                      clip,
    glm::dvec2                             size,
    glm::dvec2                             cursor,
    const std::function<bool(glm::dvec3)>& visible,
    bool                                   showEdges,
    bool                                   curves   = true,
    bool                                   controls = true);

[[nodiscard]] std::span<const glm::dvec3> DrawingJunctions(const SurfaceModel& model);
[[nodiscard]] std::optional<glm::dvec2>   StrokeProjection(
      const SurfaceModel& model,
      uint32_t            id,
      double              parameter,
      const SketchPlane&  plane,
      glm::dvec2          uv);
// Only EVALUATE may submit a stroke of two or more points to Solid.
enum class KnifeStage { EVALUATE, FIX_START, CONTINUE };
[[nodiscard]] KnifeStage ClassifyKnife(const SurfaceModel& model, const SurfaceOperation& op);
[[nodiscard]] std::optional<glm::dvec2>
BoundarySnap(const SurfaceModel& model, const SurfaceOperation& op, glm::dvec2 uv);
// Intersect the line through uv with the finite trims. Direction is in face coordinates.
[[nodiscard]] std::optional<glm::dvec2> BoundarySnap(
    const SurfaceModel& model, const SurfaceOperation& op, glm::dvec2 uv, glm::dvec2 direction);
}
#endif
