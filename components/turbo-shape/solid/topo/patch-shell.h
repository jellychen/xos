/**
 * @file patch-shell.h
 * @brief Coordinates candidate validation, measurement and rendering of curved boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_PATCH_SHELL_H
#define TS_SOLID_TOPO_PATCH_SHELL_H

#include "body-data.h"

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Matches a cyclic sequence of edges to a partition of the natural tensor sides.
 * @param shell Candidate shell after incidence validation.
 * @param geometry Trim metadata owned by the candidate.
 * @param face Tensor face whose complete sides may have multiple uses.
 * @param sides Four native boundaries in increasing parameter order, absent for a pole.
 * @param resolution Spatial threshold for locating a split vertex.
 * @return True only if each regular side is covered exactly once without gaps or overlaps.
 */
[[nodiscard]] bool BindPartition(
    Boundary&                                  shell,
    TrimGeometry&                              geometry,
    unsigned                                   face,
    const std::array<std::optional<Curve>, 4>& sides,
    double                                     resolution);

/**
 * @brief Replays a joint surface and edge edit using the original incidence and orientations.
 * @param shell Original checked boundary.
 * @param surfaces New supports by face or null to retain the originals.
 * @param curves New oriented curves by edge or null to retain the originals.
 * @return Snapshot after full patch and shell validation.
 */
[[nodiscard]] Body ReplayPatches(
    const Boundary&                 shell,
    std::span<const Surface* const> surfaces,
    std::span<const Curve* const>   curves);

/**
 * @brief Validates every support and the embedded shell before publishing an edit.
 * @param shell Complete shell with edge maps.
 * @return True for separated faces with regular interiors and consistent orientations.
 */
[[nodiscard]] bool ValidatePatches(const Boundary& shell);

/**
 * @brief Rebuilds a public boundary copy and verifies its native geometry tables.
 * @param shell Topologically valid candidate after geometry checks.
 * @param rebuilt Optional destination for the validated candidate.
 * @return True if the candidate matches its independently reconstructed trims.
 */
[[nodiscard]] bool RecheckPatches(const Boundary& shell, Body* rebuilt);

/**
 * @brief Joins short non-pole UV gaps encountered by the exterior ray.
 * @param shell Bound shell, updated only at a verified corner.
 * @param geometry Privately owned trim tables.
 * @return False for a trim that cannot safely be represented.
 */
[[nodiscard]] bool JoinExteriorTrim(Boundary& shell, TrimGeometry& geometry);

/**
 * @brief Integrates mass properties on the original parametric supports and trims.
 * @param data Private construction candidate.
 * @return True for positive finite area and volume and a finite centroid.
 */
[[nodiscard]] bool MeasurePatches(BodyData& data);

/**
 * @brief Constructs a welded render mesh and rechecks its actual packed positions.
 * @param shell Immutable boundary with exact parametric supports.
 * @param tolerance Chord and packing budget in world units.
 * @param origin Local float origin.
 * @return Complete oriented mesh, empty on failure.
 */
[[nodiscard]] RenderMesh
MeshPatches(const Boundary& shell, double tolerance, const glm::dvec3& origin);

/**
 * @brief Measures the length of a spatial spline by integration over nonempty knot spans.
 * @param curve Native spatial curve.
 * @return Arc length or zero on a numerical failure.
 */
[[nodiscard]] double CurveLength(const Curve& curve);

/**
 * @brief Maps a natural side coordinate into the full tensor chart.
 * @param net Supporting patch.
 * @param side Boundary side in TrimGeometry order.
 * @param parameter Native coordinate along this side.
 * @return Parameter pair in the support's chart.
 */
[[nodiscard]] inline glm::dvec2
SideUV(const Tensor& net, unsigned side, double parameter) noexcept {
    const auto fixed = net.basis_[side < 2 ? 1 : 0].Range()[side % 2];
    return side < 2 ? glm::dvec2{parameter, fixed} : glm::dvec2{fixed, parameter};
}

/**
 * @brief Evaluates the transverse coordinate of an iso-curve or a repaired linear trim.
 * @param range Native range along the side.
 * @param ends Transverse values in increasing side order.
 * @param s Native coordinate along the side.
 * @return Transverse coordinate on the patch.
 */
[[nodiscard]] inline double Transverse(glm::dvec2 range, glm::dvec2 ends, double s) noexcept {
    return std::lerp(ends.x, ends.y, (s - range.x) / (range.y - range.x));
}
}

}

#endif
