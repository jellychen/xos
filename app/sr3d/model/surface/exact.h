/** @file exact.h
 * @brief Isolate kernel ownership and placement expansion from window state.
 */
#ifndef APP_SR3D_MODEL_SURFACE_EXACT_H
#define APP_SR3D_MODEL_SURFACE_EXACT_H
#include "model.h"
#include "solid/io/geometry.h"
#include <variant>

namespace XOS::Sr3d::Detail {
namespace CAD = TS::Solid;
using Shape   = std::variant<CAD::Body, CAD::Surface, CAD::CircularSheet>;

CAD::Body ExtrusionWall(const CAD::Body& prism, const glm::dvec3& normal, double thickness);
CAD::Body DraftedDisk(glm::dvec3 center, double radius, const SketchPlane& plane,
                      const SurfaceOperation& op);
CAD::Body DraftedSweep(std::span<const CAD::Curve> curves, const SketchPlane& plane,
                       const SurfaceOperation& op);

struct RegionMap {
    std::vector<glm::dvec3>              junctions_;
    std::vector<CurveSection>            fills_;
    std::vector<std::vector<CAD::Curve>> boundaries_;
};

std::vector<CAD::Curve> DrawingSpans(const CAD::Curve& curve);

struct ExactGeometry {
    std::shared_ptr<const RegionMap> drawing_;
    // Consecutive edge edits can be recomputed together on their sharp blank.
    // This is derived from the edit log, never serialized or looked up by UI id.
    std::shared_ptr<const struct BlendSource> blend_;
    bool                                      Blend(CAD::Body& body, const SurfaceOperation& op);
    bool RestoreBlendCap(CAD::Body& body, const SurfaceOperation& op, const CAD::Body& prism);
    bool                                      Slice(
                                             uint32_t              piece,
                                             const CAD::PlaneForm& plane,
                                             const CAD::Body*      bounded = nullptr,
                                             uint32_t              face    = 0);
    bool                    Cut(const SurfaceOperation& op);
    void                    PrepareDrawing(std::span<const CurveSection> sections = {});
    bool                    ExtrudeRegion(const SurfaceOperation& op);
    std::vector<Shape>      shapes_;
    std::vector<CAD::Curve> curves_;
    glm::dvec3              origin_{};
    // A straight segment alone cannot determine its authored sketch normal.
    std::vector<glm::dvec3> curve_normals_;
    CurveSection            SectionOf(size_t index) const;
    bool                    OffsetCurve(const SurfaceOperation& op);
    std::shared_ptr<const RebuildReport> rebuild_report_;
    bool RebuildCurves(const SurfaceOperation& op);
    bool                    ExtrudeProfile(const SurfaceOperation& op);
    bool                    ExtrudeCurve(const SurfaceOperation& op);
    bool                    EditCurve(const SurfaceOperation& op);
    bool                    Apply(const SurfaceOperation& op, bool replay = false);
};

CAD::Body BlendTrims(const CAD::Body& body, const SurfaceOperation& op);
// Clip native planar trims and natural tensor spans, including through holes.
CAD::Body SectionHalf(const CAD::Body& body, CAD::PlaneForm plane);
CAD::Body DrillBoss(const CAD::Body& body, uint32_t cap, SketchPlane frame, double radius);
std::optional<SketchPlane> FacePlane(const CAD::Body& body, uint32_t id);
}
#endif
