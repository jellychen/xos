/**
 * @file body-query.h
 * @brief Provides reusable queries on immutable solid snapshots.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_BODY_QUERY_H
#define TS_SOLID_QUERY_BODY_QUERY_H

#include "circle-pick.h"
#include "classified-point.h"
#include "edge-end.h"
#include "face-hit.h"
#include "face-projection.h"
#include "face-sample.h"
#include "material-sides.h"
#include "outline-stretch.h"
#include "plane-regions.h"
#include "pull-face.h"
#include "pull-plane.h"
#include "ray-pick.h"
#include "surface-line.h"
#include "wall-query.h"
#include "wall-scan.h"

#include "solid/curve/plane-section.h"
#include "solid/split/piece-sides.h"
#include "solid/split/split-tool.h"
#include "solid/topo/body.h"

#include <limits>

namespace XOS::TS::Solid {

namespace Detail {
class FaceIndex;
class WallScanner;
}

/**
 * @brief Edge index and interval in the edge's own parameters.
 */
using EdgeSpan = std::pair<std::size_t, glm::dvec2>;

/**
 * @brief Native edge index and whether its curve runs forward along the string.
 */
using OrientedEdge = std::pair<std::size_t, bool>;

/**
 * @brief Ordered intersections and first possibly intersected unresolved face.
 */
using KnownHits = std::pair<std::vector<FaceHit>, std::optional<std::size_t>>;

/**
 * @brief Nearest resolved face meeting and all unresolved candidates.
 */
using KnownClosest = std::pair<std::optional<FaceHit>, std::vector<std::size_t>>;

/**
 * @brief Shares a read-only body and face hierarchy across concurrent readers.
 * @details Indices refer to this snapshot even after editing or undoing the original body.
 */
class BodyQuery {
public:

    /**
     * @brief Prepares conservative bounds and native surface evaluators once.
     * @param body Immutable source snapshot. An empty body produces an invalid query.
     */
    explicit BodyQuery(const Body& body);

    /**
     * @brief Measures the cached diagonal of the vertex and quarter-edge samples.
     * @return Scale used by the picking tolerances, or zero for an empty query.
     */
    [[nodiscard]] double PickSize() const;

    /**
     * @brief Checks that the snapshot contains a valid body.
     * @return True for an initialized query.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return bool(index_);
    }

    /**
     * @brief Retains the original snapshot and its indexed shell.
     * @return Shared body handle or an empty body.
     */
    [[nodiscard]] Body Snapshot() const noexcept;

    /**
     * @brief Measures the least and greatest signed distances from a plane.
     * @param plane Finite origin and independent oriented axes, borrowed for this call.
     * @return Ordered levels on a straight-edged planar shell, or no value on failure.
     */
    [[nodiscard]] std::optional<glm::dvec2> LevelsAlong(const PlaneForm& plane) const noexcept;

    /**
     * @brief Reads polyhedral faces with all vertices on a plane within tolerance.
     * @param plane Orthonormal reference plane.
     * @param tolerance Positive absolute distance.
     * @return Ordered face records or no value on an unsupported or ambiguous face.
     */
    [[nodiscard]] std::optional<std::vector<PlanarFaceOn>> PlanarFacesOn(
        const PlaneForm& plane,
        double           tolerance) const;

    /**
     * @brief Groups polyhedral faces by alignment with a reference plane.
     * @param plane Orthonormal reference plane.
     * @return Parallel profiles, wall and oblique counts or no value on failure.
     */
    [[nodiscard]] std::optional<ParallelFaceSet> ParallelFaces(const PlaneForm& plane) const;

    /**
     * @brief Extracts polygonal cross sections, including holes and flush faces.
     * @param plane Orthonormal section frame.
     * @param tolerance Positive absolute distance.
     * @return Canonical filled regions, empty for a miss or no value for unresolved topology.
     */
    [[nodiscard]] std::optional<std::vector<Region>> PlaneSectionRegions(
        const PlaneForm& plane,
        double           tolerance) const;

    /**
     * @brief Measures the span from an origin along a sketch normal.
     * @param origin World position of the reference plane.
     * @param direction Finite normal longer than the sketch threshold of 1e-9.
     * @return Ordered signed levels on a polyhedron, or no value for unsupported input.
     */
    [[nodiscard]] std::optional<glm::dvec2> LevelsAlongDirection(
        glm::dvec3 origin,
        glm::dvec3 direction) const noexcept;

    /**
     * @brief Reads the eight world-box corner heights in the supplied sketch frame.
     * @param plane Sketch plane with orthonormal axes. Heights use the raw cross product.
     * @return Ordered corner heights on a polyhedron, or no value on failure.
     */
    [[nodiscard]] std::optional<glm::dvec2> BoxLevels(const PlaneForm& plane) const noexcept;

    /**
     * @brief Tests whether the body extends strictly above the supplied sketch plane.
     * @param plane Finite sketch plane with orthonormal axes.
     * @param tolerance Finite signed height threshold in model units.
     * @return Decision on a polyhedron, or no value for an invalid or unsupported query.
     */
    [[nodiscard]] std::optional<bool> ReachesPastPlane(const PlaneForm& plane, double tolerance)
        const noexcept;

    /**
     * @brief Measures nonnegative overhang in a section-end frame.
     * @param end Point where the section ends.
     * @param toward Finite section direction accepted by the native frame builder.
     * @return Overhang on a polyhedron, zero behind the end, or no value on failure.
     */
    [[nodiscard]] std::optional<double> ReachPast(glm::dvec3 end, glm::dvec3 toward) const noexcept;

    /**
     * @brief Groups planes and evaluates draft angles and overhangs along a pull.
     * @param origin Point on the starting plane.
     * @param direction Finite nonzero pull direction.
     * @param tolerance Nonnegative distance from the starting plane in model units.
     * @return Planar shell facts in snapshot order, or no value on unsupported input.
     */
    [[nodiscard]] std::optional<std::vector<PullFace>>
    PullSideFacts(glm::dvec3 origin, glm::dvec3 direction, double tolerance) const;

    /**
     * @brief Counts coincident planar supports by their orientation to the pull.
     * @param origin Point on the starting plane.
     * @param direction Finite nonzero pull direction.
     * @param tolerance Nonnegative distance threshold across the body bounds.
     * @return Oriented counts for a polyhedron, or no value on unsupported input.
     */
    [[nodiscard]] std::optional<PullPlane>
    FacesOnPullPlane(glm::dvec3 origin, glm::dvec3 direction, double tolerance) const noexcept;

    /**
     * @brief Reads a circular edge with its original direction and endpoints.
     * @param edge Native edge number.
     * @return Oriented circle and sweep, absent for a line or unresolved arc.
     */
    [[nodiscard]] std::optional<CirclePick> EdgeCircle(std::size_t edge) const;

    /**
     * @brief Measures a cylinder between circular rims normal to its axis.
     * @param face Native wall number.
     * @return Cylinder in its native frame or no value without two distinct rim levels.
     */
    [[nodiscard]] std::optional<CylinderFace> CylinderBetweenRims(std::size_t face) const;

    /**
     * @brief Reads the axial extent and material side from a labeled display mesh.
     * @param mesh Tessellation of this snapshot with world offset and normals.
     * @param face Native wall number.
     * @return Cylinder in its native frame or no value without matching facets.
     */
    [[nodiscard]] std::optional<CylinderFace> MeshCylinder(const RenderMesh& mesh, std::size_t face)
        const;

    /**
     * @brief Selects a cylinder near a display pick with a preference for shared rims.
     * @param point World pick position.
     * @param mesh Optional precomputed tessellation of this snapshot.
     * @return Cylinder in canonical axis direction or no value for another closest face.
     */
    [[nodiscard]] std::optional<CylinderFace> CylinderFaceAt(
        glm::dvec3        point,
        const RenderMesh* mesh = nullptr) const;

    /**
     * @brief Selects the nearest axial end center of a cylindrical face.
     * @param point World pick position.
     * @return Cylinder in canonical axis direction or no value outside pick tolerance.
     */
    [[nodiscard]] std::optional<CylinderFace> CylinderEndAt(glm::dvec3 point) const;

    /**
     * @brief Measures a conical wall from its apex toward the wider end.
     * @param face Native wall number.
     * @return Axis, maximum radius, limits and side paired with the half-angle in radians.
     */
    [[nodiscard]] std::optional<std::pair<CylinderFace, double>> ConeFace(std::size_t face) const;

    /**
     * @brief Intersects the snapshot with a bounded annulus about a picked axis.
     * @param wall Axis and coordinate origin of the ring.
     * @param radii Nonnegative inner and larger outer radius.
     * @param along Increasing coordinates along the oriented axis.
     * @return Whether material intersects the ring, absent on invalid or unresolved geometry.
     */
    [[nodiscard]] std::optional<bool>
    MaterialInRing(const CylinderFace& wall, glm::dvec2 radii, glm::dvec2 along) const;

    /**
     * @brief Measures the middle of an edge against the trimmed faces of another body.
     * @param edge Edge on this snapshot.
     * @param other Target snapshot with prepared face queries.
     * @return Least distance without a search radius, absent if unresolved.
     */
    [[nodiscard]] std::optional<double> EdgeMiddleOffset(std::size_t edge, const BodyQuery& other)
        const noexcept;

    /**
     * @brief Integrates a planar face inside all its oriented trims.
     * @param face Native face number.
     * @return Positive area and world centroid, absent for a nonplanar or unresolved face.
     */
    [[nodiscard]] std::optional<std::pair<double, glm::dvec3>> PlanarFaceProperties(
        std::size_t face) const;

    /**
     * @brief Finds tool faces resting back to back against this target.
     * @param tool Immutable solid to test against the target.
     * @return Up to eight tool face centroids in tool order, absent on query failure.
     */
    [[nodiscard]] std::optional<std::vector<glm::dvec3>> FlushContactPoints(
        const BodyQuery& tool) const;

    /**
     * @brief Classifies both sides of an oriented local plane against the retained solid.
     * @param point Position in the model.
     * @param normal Finite nonzero direction.
     * @return Material on either side, absent if a required classification fails.
     */
    [[nodiscard]] std::optional<MaterialSides> MaterialSidesAt(glm::dvec3 point, glm::dvec3 normal)
        const;

    /**
     * @brief Fires rays in input order and resolves the first incident topology entity.
     * @param rays World-space origins and nonzero directions.
     * @return One hit, miss or failure per ray.
     */
    [[nodiscard]] std::vector<RayPick> FireRays(std::span<const PickRay> rays) const;

    /**
     * @brief Names a point's material region or its nearest boundary face.
     * @param point Finite world position.
     * @return Classification, absent on an unresolved or invalid input.
     */
    [[nodiscard]] std::optional<ClassifiedPoint> Classify(glm::dvec3 point) const;

    /**
     * @brief Classifies a batch in order, reusing traversal storage.
     * @param points World positions in model units.
     * @return All classes or no result if any point cannot be resolved.
     */
    [[nodiscard]] std::optional<std::vector<PointClass>> PointClasses(
        std::span<const glm::dvec3> points) const;

    /**
     * @brief Checks a saved pick against the named trimmed face in this snapshot.
     * @param face Native face number.
     * @param point Approximate saved position.
     * @param recordTolerance Nonnegative tolerance from the saved record.
     * @return Match or miss, absent for invalid inputs or unsupported geometry.
     */
    [[nodiscard]] std::optional<bool> StoredFace(
        std::size_t face,
        glm::dvec3  point,
        double      recordTolerance = 2. * Solid::ZoneTolerance()) const;

    /**
     * @brief Checks a saved pick against the named bounded edge in this snapshot.
     * @param edge Native edge number.
     * @param point Approximate saved position.
     * @param recordTolerance Nonnegative tolerance from the saved record.
     * @return Match or miss, absent for invalid input or an unresolved projection.
     */
    [[nodiscard]] std::optional<bool> StoredEdge(
        std::size_t edge,
        glm::dvec3  point,
        double      recordTolerance = 2. * Solid::ZoneTolerance()) const;

    /**
     * @brief Follows a contiguous tangent string in both directions from the selected curve.
     * @param edge Native seed edge, oriented forward in the result.
     * @param degrees Strict angular threshold in degrees between zero and ninety.
     * @return Ordered oriented edges, or no value for an invalid request or unavailable tangent.
     */
    [[nodiscard]] std::optional<std::vector<OrientedEdge>> TangentEdgeString(
        std::size_t edge,
        double      degrees) const;

    /**
     * @brief Tests one manifold edge with the SMLib five-parameter sector test.
     * @param edge Native edge number.
     * @param angle Tangency tolerance in radians strictly between zero and pi/2.
     * @return Test outcome or no value if an evaluation failed.
     */
    [[nodiscard]] std::optional<bool> TangentEdge(std::size_t edge, double angle) const;

    /**
     * @brief Tests the supplied edges in order, preserving repeats and unresolved results.
     * @param edges Snapshot edge indices.
     * @param angle Tangency tolerance in radians strictly between zero and pi/2.
     * @return One sampled sector test per index, absent on invalid input.
     */
    [[nodiscard]] std::optional<std::vector<std::optional<bool>>> EdgesWithin(
        std::span<const std::size_t> edges,
        double                       angle) const;

    /**
     * @brief Resolves a near-edge extrusion pick on a polygonal or round solid.
     * @param point Position to pick.
     * @param direction Nonzero extrusion direction.
     * @param tolerance Pick radius strictly between zero and one million.
     * @param recordTolerance Grouping tolerance, defaulting to the record intersection tolerance.
     * @return Decision or no value for invalid inputs or unsupported geometry.
     */
    [[nodiscard]] std::optional<EdgeEnd> PickEdgeEnd(
        glm::dvec3                   point,
        glm::dvec3                   direction,
        double                       tolerance,
        double                       recordTolerance = 2. * Solid::ZoneTolerance(),
        std::span<const std::size_t> recordOrder     = {}) const;

    /**
     * @brief Finds a surface point within the tolerance of the selected trim.
     * @param face Native face index.
     * @param point World-space probe.
     * @param tolerance Positive distance tolerance.
     * @param outlineOnly Ignore holes when testing the outer outline.
     * @return Position on the support, absent on a miss or unsupported face.
     */
    [[nodiscard]] std::optional<glm::dvec3> PointOnFace(
        std::size_t face,
        glm::dvec3  point,
        double      tolerance,
        bool        outlineOnly = false) const noexcept;

    /**
     * @brief Returns every isolated meeting with a supported face in signed distance order.
     * @param face Native face index.
     * @param through Finite line origin.
     * @param direction Finite nonzero vector.
     * @return Ordered meetings or no value for unsupported trims or unresolved intersections.
     */
    [[nodiscard]] std::optional<std::vector<LineHit>>
    FaceLineHits(std::size_t face, glm::dvec3 through, glm::dvec3 direction) const;

    /**
     * @brief Finds the nearest intersection on either side of a point along a line.
     * @param face Native face index.
     * @param through Point on the line.
     * @param direction Finite nonzero vector.
     * @param tie Distance within which a forward hit takes priority.
     * @return Closest meeting, absent for coincident, missing or unresolved lines.
     */
    [[nodiscard]] std::optional<glm::dvec3> FaceLineHit(
        std::size_t face,
        glm::dvec3  through,
        glm::dvec3  direction,
        double      tie = 0.) const noexcept;

    /**
     * @brief Reads a signed plane level along an axis normal to the selected face.
     * @param face Native face index.
     * @param direction Finite nonzero measurement direction.
     * @param origin Reference position.
     * @return Signed level and nominal tolerance, absent for tilted or unsupported faces.
     */
    [[nodiscard]] std::optional<glm::dvec2>
    FaceSquareLevel(std::size_t face, glm::dvec3 direction, glm::dvec3 origin) const noexcept;

    /**
     * @brief Resolves a complete edit selection against bounded faces without display sampling.
     * @param points Model-space picks inside the scale-dependent reach.
     * @return Distinct face ids in first-pick order, or no value for any unresolved pick.
     */
    [[nodiscard]] std::optional<std::vector<std::size_t>> PickFaces(
        std::span<const glm::dvec3> points) const;

    /**
     * @brief Measures distances to one trimmed face, including its hole boundaries.
     * @param face Native face index.
     * @param points Finite world positions.
     * @return Distances in order or no result on invalid or unresolved input.
     */
    [[nodiscard]] std::optional<std::vector<double>> FaceDistances(
        std::size_t                 face,
        std::span<const glm::dvec3> points) const;

    /**
     * @brief Projects onto selected bounded faces or edges.
     * @param point World-space target.
     * @param faces Face selection, empty for an edge measurement.
     * @param edges Edge selection, empty for a face measurement.
     * @return Closest point and distance, absent for invalid or unresolved selections.
     */
    [[nodiscard]] std::optional<std::pair<glm::dvec3, double>> ClosestToPoint(
        glm::dvec3                   point,
        std::span<const std::size_t> faces,
        std::span<const std::size_t> edges = {}) const;

    /**
     * @brief Infers the wire sweep from sampled face normals or checks a proposed direction.
     * @param faces Selected target face numbers.
     * @param segments Ordered spatial wire segments.
     * @param given Optional direction to normalize and check.
     * @return Unit direction or no value for invalid, cancelling or everywhere tangential data.
     */
    [[nodiscard]] std::optional<glm::dvec3> SweepDirection(
        std::span<const std::size_t>   faces,
        std::span<const PlacedSegment> segments,
        std::optional<glm::dvec3>      given = {}) const;

    /**
     * @brief Finds a point strictly inside a planar trim or a full tensor patch.
     * @param face Native face index.
     * @return World position or no value if classification cannot prove an interior.
     */
    [[nodiscard]] std::optional<glm::dvec3> FaceInternalPoint(std::size_t face) const;

    /**
     * @brief Classifies pieces already split along every field of the tool.
     * @param faces Snapshot face numbers in request order, including repetitions.
     * @param tool Oriented tool used for the split.
     * @return Side matrix or no value for an invalid tool or snapshot.
     */
    [[nodiscard]] std::optional<PieceSides> SplitPieceSides(
        std::span<const std::size_t> faces,
        const SplitTool&             tool) const;

    /**
     * @brief Reads an explicit plane or a planar tensor verified across all controls.
     * @param face Native face index.
     * @return Outward orthonormal frame or no value.
     */
    [[nodiscard]] std::optional<PlaneForm> FacePlane(std::size_t face) const noexcept;

    /**
     * @brief Selects a sketch frame on a planar face, including flat revolutions.
     * @param face Native face index.
     * @return Outward frame or no value when the supporting plane is unresolved.
     */
    [[nodiscard]] std::optional<PlaneForm> SketchPlane(std::size_t face) const;

    /**
     * @brief Reads the shell's orientation relative to the native surface.
     * @param face Native face index.
     * @return True for forward, false for reversed, absent for a missing face.
     */
    [[nodiscard]] std::optional<bool> FaceSense(std::size_t face) const noexcept;

    /**
     * @brief Looks up a vertex in this retained topology.
     * @param vertex Native vertex index.
     * @return World position, absent for a missing vertex.
     */
    [[nodiscard]] std::optional<glm::dvec3> VertexPoint(std::size_t vertex) const noexcept;

    /**
     * @brief Checks for a native line or a linear two-control spline.
     * @param edge Native edge index.
     * @return True for a segment and false for a curved or missing edge.
     */
    [[nodiscard]] bool EdgeIsLine(std::size_t edge) const noexcept;

    /**
     * @brief Reads the model zone after placement or the default zone of an original snapshot.
     * @return Zone tolerance in model units or zero on an empty query.
     */
    [[nodiscard]] double ZoneTolerance() const noexcept;

    /**
     * @brief Scans wall passages and obstructions along the inward plane normal.
     * @param query Borrowed face indices, frame, depths and sampling pattern.
     * @return Sampled measurements, absent on invalid input or an unresolved ray.
     */
    [[nodiscard]] std::optional<WallScan> ScanWall(const WallQuery& query) const;

    /**
     * @brief Finds edge intervals separating front-facing and back-facing incident surfaces.
     * @param view Unit direction toward the viewer.
     * @param size Positive model scale used for edge-on probes and endpoint filtering.
     * @return Ordered intervals before occlusion, or no value on invalid input or evaluation
     * failure.
     */
    [[nodiscard]] std::optional<std::vector<OutlineStretch>> OutlineStretches(
        glm::dvec3 view,
        double     size) const;

    /**
     * @brief Reads the edge's native parameter limits.
     * @param edge Edge index in the snapshot.
     * @return Native interval or no value for a missing edge.
     */
    [[nodiscard]] std::optional<glm::dvec2> EdgeInterval(std::size_t edge) const noexcept;

    /**
     * @brief Evaluates position and tangent with respect to the native parameter.
     * @param edge Edge index in the snapshot.
     * @param t Native edge parameter.
     * @return Position and derivative or no value outside the interval.
     */
    [[nodiscard]] std::optional<std::pair<glm::dvec3, glm::dvec3>> EdgeAt(
        std::size_t edge,
        double      t) const noexcept;

    /**
     * @brief Samples edges by midpoint sag and endpoint tangent turn.
     * @param edge Edge index in the snapshot.
     * @param sag Requested chord sag in model units.
     * @return Ordered samples or no value on failure. The sag test is not an enclosure.
     */
    [[nodiscard]] std::optional<std::vector<std::pair<double, glm::dvec3>>> EdgePoints(
        std::size_t edge,
        double      sag) const;

    /**
     * @brief Finds the closest point on the bounded edge.
     * @param edge Edge index in the snapshot.
     * @param point Finite world position.
     * @return Distance in model units or no value when unresolved.
     */
    [[nodiscard]] std::optional<double> EdgeDistance(std::size_t edge, glm::dvec3 point) const;

    /**
     * @brief Selects outward convex spans by the dihedral angle.
     * @param angle Minimum angle in radians from zero to pi.
     * @param accept Nonnegative distance tolerance in model units.
     * @return Sampled intervals above the threshold in edge order.
     */
    [[nodiscard]] std::vector<EdgeSpan> SharpConvexEdges(double angle, double accept) const;

    /**
     * @brief Tests proximity to a subset of bounded edge intervals.
     * @param spans Edge indices and increasing native ranges.
     * @param point Finite world position.
     * @param margin Positive distance in model units.
     * @return True when a resolved interval is within the positive margin.
     */
    [[nodiscard]] bool
    PointNearEdges(std::span<const EdgeSpan> spans, glm::dvec3 point, double margin) const;

    /**
     * @brief Reads the native support independently of its trims.
     * @param face Face index in the snapshot.
     * @return Shared surface or an invalid handle for a missing face.
     */
    [[nodiscard]] Surface FaceSurface(std::size_t face) const;

    /**
     * @brief Retains a bounded projection query independent of the body's lifetime.
     * @param face Native face index.
     * @return Prepared solver, absent when no parameter box is available.
     */
    [[nodiscard]] std::optional<FaceProjection> PrepareProjection(std::size_t face) const;

    /**
     * @brief Projects onto the face support without enforcing its trims.
     * @param face Native face index.
     * @param point World point to project.
     * @param guess Optional initial parameters, defaulting to the box midpoint.
     * @return Local result with an explicit status.
     */
    [[nodiscard]] SurfacePoint FaceSurfaceClosest(
        std::size_t               face,
        glm::dvec3                point,
        std::optional<glm::dvec2> guess = {}) const;

    /**
     * @brief Projects points from a common midpoint on the face support.
     * @param face Native face index.
     * @param points Ordered world positions.
     * @return One optional position per request, or no batch for an unavailable face.
     */
    [[nodiscard]] std::optional<std::vector<std::optional<glm::dvec3>>> FaceSurfacePoints(
        std::size_t                 face,
        std::span<const glm::dvec3> points) const;

    /**
     * @brief Compares a face's parameter normal with its independent analytic label.
     * @param face Native face index.
     * @return True on reversal, false for a matching or absent label, empty if unknown.
     */
    [[nodiscard]] std::optional<bool> FaceFormTurns(std::size_t face) const noexcept;

    /**
     * @brief Projects onto the supporting surface before testing the trims.
     * @param face Face index in the snapshot.
     * @param point Finite world position.
     * @param accept Nonnegative distance tolerance in model units.
     * @return Native parameters within the distance limit, otherwise no value.
     */
    [[nodiscard]] std::optional<glm::dvec2>
    FaceUV(std::size_t face, glm::dvec3 point, double accept) const noexcept;

    /**
     * @brief Reads the outward unit normal in the sense of the shell.
     * @param face Face index in the snapshot.
     * @param uv Native surface parameters.
     * @return Oriented normal or no value at a singular or absent face.
     */
    [[nodiscard]] std::optional<glm::dvec3> FaceNormal(std::size_t face, glm::dvec2 uv)
        const noexcept;

    /**
     * @brief Tests the bounded face including all hole boundaries.
     * @param face Face index in the snapshot.
     * @param point Finite world position.
     * @param accept Nonnegative distance tolerance in model units.
     * @return Membership or no value for an invalid or unresolved trim.
     */
    [[nodiscard]] std::optional<bool> Contains(std::size_t face, glm::dvec3 point, double accept)
        const noexcept;

    /**
     * @brief Evaluates an oriented normal only on the trimmed face.
     * @param face Face index in the snapshot.
     * @param point Finite world position.
     * @param accept Nonnegative distance tolerance in model units.
     * @return Unit normal or no value outside the face.
     */
    [[nodiscard]] std::optional<glm::dvec3>
    OutwardNormal(std::size_t face, glm::dvec3 point, double accept) const noexcept;

    /**
     * @brief Collects every trimmed face containing the location.
     * @param point Finite world position.
     * @param accept Nonnegative distance tolerance in model units.
     * @return Distance and face pairs sorted by distance then index, absent if incomplete.
     */
    [[nodiscard]] std::optional<std::vector<std::pair<double, std::size_t>>> FacesAt(
        glm::dvec3 point,
        double     accept) const;

    /**
     * @brief Accumulates signed face votes against a set of directed samples.
     * @param normal Reference normal.
     * @param samples World locations and tangent directions.
     * @param accept Nonnegative distance tolerance in model units.
     * @return Faces with a negative vote in record order or no value on failure.
     */
    [[nodiscard]] std::optional<std::vector<std::size_t>> FacesAgainst(
        glm::dvec3                                         normal,
        std::span<const std::pair<glm::dvec3, glm::dvec3>> samples,
        double                                             accept) const;

    /**
     * @brief Intersects a ray against all supported exact faces in reach.
     * @param origin Ray start in model space.
     * @param direction Finite nonzero vector normalized internally.
     * @param accept Nonnegative distance tolerance in model units.
     * @param reach Inclusive maximum distance beyond the tolerance, possibly infinite.
     * @return Sorted hits and first unresolved candidate or no value for invalid input.
     */
    [[nodiscard]] std::optional<KnownHits> RayKnown(
        glm::dvec3 origin,
        glm::dvec3 direction,
        double     accept,
        double     reach = std::numeric_limits<double>::infinity()) const;

    /**
     * @brief Requires a complete ray result with no unknown candidates.
     * @param origin Ray start in model space.
     * @param direction Finite nonzero vector normalized internally.
     * @param accept Nonnegative distance tolerance in model units.
     * @param reach Inclusive maximum distance beyond the tolerance, possibly infinite.
     * @return All hits by distance or no value on any failure.
     */
    [[nodiscard]] std::optional<std::vector<FaceHit>> Ray(
        glm::dvec3 origin,
        glm::dvec3 direction,
        double     accept,
        double     reach = std::numeric_limits<double>::infinity()) const;

    /**
     * @brief Finds the nearest bounded face strictly inside a ball.
     * @param point Finite world position.
     * @param radius Positive finite search radius.
     * @param accept Nonnegative distance tolerance in model units.
     * @return Best resolved hit and sorted unresolved candidates, absent for invalid input.
     */
    [[nodiscard]] std::optional<KnownClosest>
    ClosestInBallKnown(glm::dvec3 point, double radius, double accept) const;

    /**
     * @brief Classifies a point using the oriented shell and boundary distance.
     * @param point Finite world position.
     * @param accept Nonnegative distance tolerance in model units.
     * @return True inside material, false in a void or outside, absent on the boundary or on
     * failure.
     */
    [[nodiscard]] std::optional<bool> MaterialAt(glm::dvec3 point, double accept) const;

    /**
     * @brief Reads the trim domain along U and V.
     * @param face Face index in the snapshot.
     * @return Two intervals for a polygon, full tensor patch or round body, absent if unsupported.
     */
    [[nodiscard]] std::optional<std::array<glm::dvec2, 2>> UVBounds(
        std::size_t face) const noexcept;

    /**
     * @brief Slices all trim loops by a constant U line.
     * @param face Face index in the snapshot.
     * @param u Finite coordinate in the native U space.
     * @return Sorted interior V intervals or no value on failure.
     */
    [[nodiscard]] std::optional<std::vector<glm::dvec2>> VSpans(std::size_t face, double u) const;

    /**
     * @brief Samples the support within the face parameter box without testing its loops.
     * @param face Face index in the snapshot.
     * @param uv Native surface parameters.
     * @return Position, outward normal and area scale or no value on failure.
     */
    [[nodiscard]] std::optional<FaceSample> Sample(std::size_t face, glm::dvec2 uv) const noexcept;

    /**
     * @brief Samples every directed trim at equally spaced fractions including endpoints.
     * @param count Samples per trim from two to 257.
     * @return Native UV samples in boundary order or no value on failure.
     */
    [[nodiscard]] std::optional<std::vector<glm::dvec2>> BoundarySamples(
        std::size_t face,
        unsigned    count) const;

private:

    friend class Detail::WallScanner;

    /**
     * @brief Resolves a single point against the indexed shell.
     * @param point World-space location.
     * @param accept Nonnegative model tolerance.
     * @param ray Reusable traversal scratch.
     * @return Region or boundary, absent on ambiguous or unsupported geometry.
     */
    [[nodiscard]] std::optional<ClassifiedPoint>
    Locate(glm::dvec3 point, double accept, KnownHits& ray) const;

    /**
     * @brief Reuses ray storage and optionally includes crossings at the start of a probe.
     * @param origin Finite starting point.
     * @param direction Nonzero direction.
     * @param accept Trim membership tolerance and ordinary ray exclusion distance.
     * @param reach Inclusive upper distance.
     * @param probe Include the starting plane for wall scans.
     * @param result Reused hits and first unresolved candidate.
     * @return False for an invalid ray.
     */
    [[nodiscard]] bool TraceRay(
        glm::dvec3 origin,
        glm::dvec3 direction,
        double     accept,
        double     reach,
        bool       probe,
        KnownHits& result) const;

    /**
     * @brief Owns all geometry referenced by the query and its immutable caches.
     */
    std::shared_ptr<const Detail::FaceIndex> index_;
};

}

#endif
