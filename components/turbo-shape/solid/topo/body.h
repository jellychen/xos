/**
 * @file body.h
 * @brief Provides immutable, editable snapshots of closed boundary solids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_BODY_H
#define TS_SOLID_TOPO_BODY_H

#include "axial-extent.h"
#include "boundary.h"
#include "counts.h"
#include "curve-edge.h"
#include "cylinder-face.h"
#include "edge-datum.h"
#include "face-exact.h"
#include "held-curve.h"
#include "trimmed-face.h"
#include "planar-face.h"
#include "solid/construct/region.h"
#include "solid/tessellation/render-mesh.h"

#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid {

namespace Detail {
struct BodyData;
class PeriodicTurn;
class SweepOrder;
}

/**
 * @brief Outcome of constructing a complete solid.
 */
enum class BodyStatus {
    /**
     * @brief The complete boundary, measurements and display connectivity are available.
     */
    SUCCESS,
    /**
     * @brief Missing, repeated, collapsed or nonfinite sketch data.
     */
    INVALID_PROFILE,
    /**
     * @brief Nonfinite origin or nonorthonormal sketch axes.
     */
    INVALID_FRAME,
    /**
     * @brief The displacement is zero or nonfinite.
     */
    INVALID_HEIGHT,
    /**
     * @brief At least two boundary segments cross, touch or overlap within resolution.
     */
    INTERSECTION,
    /**
     * @brief A hole is outside the outer ring or nested within another hole.
     */
    INVALID_HOLE,
    /**
     * @brief The bounded profile construction budget was exceeded.
     */
    LIMIT,
    /**
     * @brief Arithmetic cannot reliably distinguish the requested geometry.
     */
    PRECISION,
    /**
     * @brief A valid triangulation or closed oriented shell could not be verified.
     */
    TOPOLOGY,
    /**
     * @brief A signed height edit requires a recognized perpendicular extrusion.
     */
    NOT_EXTRUSION
};

/**
 * @brief Read-only solid with shared ownership of its validated boundary and profile.
 * @details Keep a snapshot alive while using borrowed data. Editing never mutates the source.
 */
class Body {
public:

    /**
     * @brief Creates an empty handle.
     */
    Body() noexcept = default;

    /**
     * @brief Builds a closed, oriented single shell from planar faces and shared vertices.
     * @param vertices Finite world coordinates indexed by the input rings.
     * @param faces Outward trims, with at most 4096 corners and 64 holes per face.
     * @return Immutable solid after planarity, incidence, orientation and intersection checks.
     */
    [[nodiscard]] static Body FromFaces(
        std::span<const glm::dvec3> vertices,
        std::span<const PlanarFace> faces);

    /**
     * @brief Builds a solid from planar, tensor and trimmed linear axial supports.
     * @param vertices Finite world positions indexed by the face rings.
     * @param faces Oriented planar loops, natural tensor edges or curved axial trims.
     * @param curves Spatial edges in their own parameter direction, omitted for straight lines.
     * @return Verified immutable body, or a failure without partial geometry.
     */
    [[nodiscard]] static Body FromPatches(
        std::span<const glm::dvec3>  vertices,
        std::span<const TrimmedFace> faces,
        std::span<const CurveEdge>   curves = {});

    /**
     * @brief Replaces one tensor support while retaining all spatial edges and face identities.
     * @param face Index of the tensor face to edit.
     * @param surface New support meeting the same oriented boundary.
     * @return New snapshot after full revalidation, or a failed handle.
     */
    [[nodiscard]] Body WithSurface(std::size_t face, const Surface& surface) const;

    /**
     * @brief Tests whether construction produced a complete solid.
     * @return True for a validated body, including after a move only if data remains.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return bool(data_);
    }

    /**
     * @brief Reports the construction outcome.
     * @return Failure reason or success for a live snapshot.
     */
    [[nodiscard]] BodyStatus Status() const noexcept {
        return data_ ? BodyStatus::SUCCESS : failure_;
    }

    /**
     * @brief Accesses the exact outward boundary. Imported faces retain their input ordering.
     * @return Borrowed shell or an empty shell on failure.
     */
    [[nodiscard]] const Boundary& Shell() const noexcept;

    /**
     * @brief Queries the exact sizes of the face, edge and vertex tables.
     * @return All zero for a failed or empty body.
     */
    [[nodiscard]] TopologyCounts Counts() const noexcept;

    /**
     * @brief Borrows a face's loops in storage order, with the exterior first.
     * @param face Zero-based face index.
     * @return Span valid while this snapshot is held, empty if out of range.
     */
    [[nodiscard]] std::span<const Loop> FaceLoops(std::size_t face) const noexcept;

    /**
     * @brief Finds the initial and final vertex of a shared edge.
     * @param edge Zero-based edge index.
     * @return Ordered vertex pair or no value for an unknown edge.
     */
    [[nodiscard]] std::optional<glm::uvec2> EdgeVertices(std::size_t edge) const noexcept;

    /**
     * @brief Retains the exact face description and its original UV chart.
     * @param face Native face index.
     * @return Shared surface data or no value for a missing face.
     */
    [[nodiscard]] std::optional<FaceExact> ExactFace(std::size_t face) const;

    /**
     * @brief Reads the edge tolerance used by geometric inspection.
     * @param edge Native edge index.
     * @return Allowed gap in model units or no value for a missing edge.
     */
    [[nodiscard]] std::optional<double> EdgeTolerance(std::size_t edge) const noexcept;

    /**
     * @brief Measures the tolerance used for planar edge projection at this body size.
     * @return Model-space limit or no value for a body without measurable edges.
     */
    [[nodiscard]] std::optional<double> PlanarEdgesTolerance() const noexcept;

    /**
     * @brief Retains the exact supporting edge curve without constructing a face index.
     * @param edge Native edge index.
     * @return Immutable curve handle or no value for an unknown edge.
     */
    [[nodiscard]] std::optional<HeldCurve> EdgeCurve(std::size_t edge) const noexcept;

    /**
     * @brief Queries line and circle datums in the edge's increasing direction.
     * @param edge Native edge index.
     * @return Datum candidates or no value for an unknown edge.
     */
    [[nodiscard]] std::optional<EdgeDatum> DatumOfEdge(std::size_t edge) const noexcept;

    /**
     * @brief Finds the two adjacent faces using an edge in opposite directions.
     * @param edge Zero-based edge index.
     * @return Face indices in use order or no value for an unknown edge.
     */
    [[nodiscard]] std::optional<glm::uvec2> EdgeFaces(std::size_t edge) const noexcept;

    /**
     * @brief Borrows one loop's directed edges from the current snapshot.
     * @param loop Zero-based loop index in the shell.
     * @return Span valid while this snapshot is held, empty if out of range.
     */
    [[nodiscard]] std::span<const EdgeUse> LoopEdges(std::size_t loop) const noexcept;

    /**
     * @brief Borrows the unique edges of a face in loop order.
     * @param face Zero-based face index.
     * @return Directed uses carrying edge indices, empty for an unknown face.
     */
    [[nodiscard]] std::span<const EdgeUse> FaceEdges(std::size_t face) const noexcept;

    /**
     * @brief Lists the distinct record edges of a face in ascending index order.
     * @param face Native face number.
     * @return Sorted indices including holes, empty for a missing face.
     */
    [[nodiscard]] std::vector<std::uint32_t> FaceEdgeIndices(std::size_t face) const;

    /**
     * @brief Lists distinct adjacent faces across every outer and inner edge.
     * @param face Native face index.
     * @return Increasing native face indices, empty for a missing face.
     */
    [[nodiscard]] std::vector<std::uint32_t> FaceNeighbours(std::size_t face) const;

    /**
     * @brief Determines which chart coordinate turns around the cylinder axis.
     * @param face Face index in this snapshot.
     * @return True for V, false for U, empty for a noncylindrical or unreadable face.
     */
    [[nodiscard]] std::optional<bool> CylinderAngleInV(std::size_t face) const noexcept;

    /**
     * @brief Measures the axial extrema of the exact boundary curves.
     * @param face Index of a cylindrical face.
     * @param tolerance Positive absolute tolerance in model units.
     * @return Measured limits and certification flag, empty for invalid geometry or input.
     */
    [[nodiscard]] std::optional<AxialExtent> CylinderAxialExtent(
        std::size_t face,
        double      tolerance = 1e-9) const;

    /**
     * @brief Resolves a cylinder's frame, radius, certified limits and material side.
     * @param face Index of a cylindrical face.
     * @param tolerance Positive absolute tolerance in model units.
     * @return Exact face information or no result when the boundary cannot be certified.
     */
    [[nodiscard]] std::optional<CylinderFace> ExactCylinderFace(
        std::size_t face,
        double      tolerance = 1e-9) const;

    /**
     * @brief Inspects the exact body and returns diagnostic edge and use indices.
     * @param level Full shell recheck by default.
     * @param shortEdge Report lengths below this value without treating them as failures.
     * @param tolerance Maximum trim gap. Defaults to the stored edge tolerance or 1e-7.
     * @return Report referring to this snapshot.
     */
    [[nodiscard]] Inspection Check(
        CheckLevel            level     = CheckLevel::ALL,
        double                shortEdge = 0.,
        std::optional<double> tolerance = std::nullopt) const {
        return Shell().Check(level, shortEdge, tolerance);
    }

    /**
     * @brief Tests whether the body has a perpendicular sketch and an editable height.
     * @return True for constructed or geometrically recognized prisms.
     */
    [[nodiscard]] bool IsExtrusion() const noexcept;

    /**
     * @brief Locates the stationary face of an editable extrusion.
     * @return Source face index, empty for other solids.
     */
    [[nodiscard]] std::optional<std::uint32_t> SketchFace() const noexcept;

    /**
     * @brief Returns the signed displacement from the sketch plane.
     * @return Height in model units or zero without an extrusion.
     */
    [[nodiscard]] double Height() const noexcept;

    /**
     * @brief Measures the volume excluding holes.
     * @return Cubic model units or zero for an invalid body.
     */
    [[nodiscard]] double Volume() const noexcept;

    /**
     * @brief Measures the total area of the trimmed boundary.
     * @return Square model units or zero for an invalid body.
     */
    [[nodiscard]] double Area() const noexcept;

    /**
     * @brief Measures a single face, subtracting the contributions of its hole loops.
     * @param face Index in this snapshot.
     * @return Square model units, empty for an invalid face or body.
     */
    [[nodiscard]] std::optional<double> FaceArea(std::size_t face) const noexcept;

    /**
     * @brief Integrates the outer product of centroid-relative coordinates over the solid.
     * @return Central volume moments in model units to the fifth power or no value on failure.
     */
    [[nodiscard]] std::optional<glm::dmat3> CentralMoments() const noexcept;

    /**
     * @brief Returns the unit-density inertia tensor about the centroid in world axes.
     * @details Off-diagonal components are the negative products of inertia.
     * @return Symmetric matrix in model units to the fifth power, empty on failure.
     */
    [[nodiscard]] std::optional<glm::dmat3> Inertia() const noexcept;

    /**
     * @brief Evaluates the center of mass for uniform density.
     * @return World coordinates or zero for an invalid body.
     */
    [[nodiscard]] glm::dvec3 Centroid() const noexcept;

    /**
     * @brief Bounds vertices, spatial curves and supporting surfaces in world coordinates.
     * @param tolerance Positive control-hull excess allowed per axis, in model units.
     * @param includeSupports Include the natural rims of ruled supports. Set false for
     * the tight solid box, which takes ruled extrema from the shared spatial edges.
     * @return Minimum and maximum corners or no result for invalid input or an exhausted budget.
     */
    [[nodiscard]] std::optional<std::pair<glm::dvec3, glm::dvec3>> Bounds(
        double tolerance       = 1e-9,
        bool   includeSupports = true) const;

    /**
     * @brief Reconstructs an independently editable sketch from the normalized rings.
     * @return Owned profile, or an empty profile without an extrusion.
     */
    [[nodiscard]] Region Profile() const;

    /**
     * @brief Changes the signed height while sharing the validated sketch and cap triangulation.
     * @param height Finite nonzero displacement along the sketch normal.
     * @return A separate extrusion or a failure handle. Imported face indices may change.
     */
    [[nodiscard]] Body WithHeight(double height) const;

    /**
     * @brief Accesses oriented triangles indexed directly into the shell vertices.
     * @return Planar connectivity only. Curved bodies need tolerance-dependent Triangulate().
     */
    [[nodiscard]] std::span<const glm::uvec3> Triangles() const noexcept;

    /**
     * @brief Maps display and welded triangles to exact source faces in matching order.
     * @return Borrowed planar labels. Curved meshes carry their labels in RenderMesh.
     */
    [[nodiscard]] std::span<const std::uint32_t> TriangleFaces() const noexcept;

    /**
     * @brief Builds a preview using 0.01 mm or three times the certified seam gap.
     * @return Welded render mesh or a failure with empty streams.
     */
    [[nodiscard]] RenderMesh Triangulate() const;

    /**
     * @brief Creates separate render corners for sharp edges, retaining weld correspondence.
     * @param tolerance Maximum allowed deviation including seam and float packing errors.
     * @param origin Origin subtracted from positions before float packing.
     * @return Completed render mesh or a failure with empty streams.
     */
    [[nodiscard]] RenderMesh Triangulate(double tolerance, const glm::dvec3& origin = {}) const;

private:

    friend class HeldBody;
    friend class HeldKernel;
    friend struct Boundary;
    friend struct Detail::PlanarStitch;

    /**
     * @brief Builds a planar shell with an optional source ordering of paired edge uses.
     * @param vertices Transformed positions in the source order.
     * @param faces Oriented face loops.
     * @param order Source edge pairs expressed in destination use indices.
     * @param seams Optional original planar trim positions before sewing.
     * @return Fully checked candidate or a failure handle.
     */
    [[nodiscard]] static Body BuildFaces(
        std::span<const glm::dvec3>                vertices,
        std::span<const PlanarFace>                faces,
        std::span<const glm::uvec2>                order,
        std::shared_ptr<const Detail::PlanarSeams> seams = {});

    /**
     * @brief Records a failure without retaining incomplete data.
     * @param failure Diagnostic other than success.
     */
    explicit Body(BodyStatus failure) noexcept : failure_(failure) {
    }

    /**
     * @brief Publishes a fully verified candidate.
     * @param data Immutable owned data.
     */
    explicit Body(std::shared_ptr<const Detail::BodyData>&& data) noexcept
        : data_(std::move(data)) {
    }

    /**
     * @brief Constructs a body from an independently validated region.
     * @param region Polygon sketch.
     * @param height Signed displacement along its normal.
     * @return Complete body or failure handle.
     */
    friend class Detail::PeriodicTurn;
    friend Body Extrude(const Region& region, double height);

    /**
     * @brief Creates a closed one-face sphere with one shared meridian and two poles.
     * @param center Center before placement, in model units.
     * @param radius Positive radius above the primitive tolerance.
     * @param place Finite nonsingular affine placement, including mirrors and shear.
     * @return Verified solid or a failure handle for invalid or unresolved geometry.
     */
    friend Body Ball(const glm::dvec3& center, double radius, const glm::dmat4& place);

    /**
     * @brief Published data and diagnostic for empty handles.
     */
    std::shared_ptr<const Detail::BodyData> data_;
    BodyStatus                              failure_ = BodyStatus::INVALID_PROFILE;

    /**
     * @brief Optional SMLib model zone after a scale-aware boundary placement.
     */
    double placement_zone_ = 0.;

    friend class BodyQuery;
    friend class Detail::SweepOrder;
};

/**
 * @brief Extrudes an outer ring and its holes into a closed solid.
 * @param region Sketch with up to 4096 corners and 64 holes.
 * @param height Signed nonzero displacement along the sketch normal.
 * @return Validated solid or an empty handle with the construction status.
 */
[[nodiscard]] Body Extrude(const Region& region, double height);

/**
 * @brief Builds an axis-aligned solid in the positive coordinate directions.
 * @param size Positive dimensions in model units.
 * @param origin Corner at the minimum coordinates.
 * @return Validated six-face solid or a failure handle.
 */
[[nodiscard]] Body Box(const glm::dvec3& size, const glm::dvec3& origin = {});

/**
 * @brief Creates a closed one-face sphere with one shared meridian and two poles.
 * @param center Center before placement, in model units.
 * @param radius Positive radius above the primitive tolerance.
 * @param place Finite nonsingular affine placement, including mirrors and shear.
 * @return Verified solid or a failure handle for invalid or unresolved geometry.
 */
[[nodiscard]] Body
Ball(const glm::dvec3& center, double radius, const glm::dmat4& place = glm::dmat4(1.));

/**
 * @brief Builds a capped circular cylinder with two regular rational wall charts.
 * @param radius Positive radius in model units.
 * @param height Positive length along the base normal.
 * @param base Orthonormal base frame, centered at the lower cap.
 * @return Closed exact body with two distinct edges per cap or a failure handle.
 */
[[nodiscard]] Body Cylinder(double radius, double height, const PlaneForm& base = {});

/**
 * @brief Builds a circular frustum between parallel planar caps.
 * @param radius Positive radius at the base.
 * @param topRadius Positive radius at the opposite end.
 * @param height Positive length along the frame normal.
 * @param base Orthonormal frame centered at the base.
 * @return Closed body with two half-turn walls, or failure.
 */
[[nodiscard]] Body
Frustum(double radius, double topRadius, double height, const PlaneForm& base = {});

/**
 * @brief Builds a cylindrical tube with a concentric through bore and two annular caps.
 * @param outerRadius Positive exterior radius.
 * @param innerRadius Positive radius strictly inside the exterior.
 * @param height Positive axial length.
 * @param base Orthonormal frame centered on the lower annulus.
 * @return Closed exact body or an empty handle if validation fails.
 */
[[nodiscard]] Body
Tube(double outerRadius, double innerRadius, double height, const PlaneForm& base = {});

}

#endif
