/**
 * @file triangulator.h
 * @brief Planar sweep and monotone polygon triangulation.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_TRIANGULATOR_H
#define XOS_PICASSO_XPU_CORE_TRIANGULATOR_H

#include "workspace.h"
#include "triangle-stream.h"
#include "../../geometry/boolean/storage.h"
#include <tuple>

namespace XOS::Picasso::Xpu::Detail::Mesh {

using Picasso::Detail::Boolean::ContourPath;
using Picasso::Detail::Boolean::ContourPathFillType;
using Picasso::Detail::Boolean::FloatPoint;
using Picasso::Detail::Boolean::FloatRect;

/**
 * @brief Arena-backed planar sweep for a single path and fill convention.
 * @details Sort vertices along the longer axis, reversing the secondary axis for horizontal
 * sweeps to preserve handedness. The active list contains edges spanning the current vertex.
 * Splitting an edge can invalidate its order through floating-point rounding. Merge collinear
 * neighbors and rewind to the last valid position before continuing the Bentley-Ottmann sweep.
 * A second sweep partitions the planar graph into monotone regions for triangle emission.
 * All graph links are borrowed from one arena and expire when the entry point returns.
 */
class Triangulator {
public:

    /**
     * @brief Emit solid triangles for the selected path interior.
     * @param alloc Exclusive storage for the current sweep.
     * @param path Input contours borrowed until triangulation completes.
     * @param tolerance Maximum chord error in device pixels.
     * @param clipBounds Device bounds for inverse fills.
     * @param stream Borrowed destination for ordered triangles.
     * @param isLinear Output flag cleared when a curve requires subdivision.
     * @return Vertex count, zero for empty output or a negative value on overflow.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    static int PathToTriangles(
        Workspace&            alloc,
        const ContourPath&    path,
        float                 tolerance,
        const FloatRect&      clipBounds,
        const TriangleStream& stream,
        bool*                 isLinear) {
        if (!path.IsFinite()) {
            return 0;
        }
        Triangulator triangulator(path, &alloc);
        auto [polys, success] = triangulator.PathToPolys(tolerance, clipBounds, isLinear);
        if (!success) {
            return 0;
        }
        int count = triangulator.PolysToTriangles(polys, stream);
        return count;
    }

    /**
     * @brief Side of a monotone polygon relative to the sweep.
     */
    enum class Side {
        /**
         * @brief Chain on the left of the sweep.
         */
        LEFT,

        /**
         * @brief Chain on the right of the sweep.
         */
        RIGHT
    };

    /**
     * @brief Role of a segment in the coverage mesh.
     */
    enum class EdgeType : std::uint8_t {
        /**
         * @brief Filled contour or inward offset.
         */
        INNER,

        /**
         * @brief Outward coverage offset.
         */
        OUTER,

        /**
         * @brief Bridge between paired offset vertices.
         */
        CONNECTOR
    };
    struct Vertex;
    struct VertexList;
    struct Line;
    struct ChainEdge;
    struct Edge;
    struct EdgeList;
    struct MonotonePolygon;
    struct Poly;
    struct Comparator;

protected:

    /**
     * @brief Initialize an arena-backed planar sweep for a single path and fill convention.
     * @param path Input contours borrowed until triangulation completes.
     * @param alloc Scratch arena borrowed for the entire sweep.
     */
    Triangulator(const ContourPath& path, Workspace* alloc) : path_(path), alloc_(alloc) {
    }

    /**
     * @brief Leave graph reclamation to the caller's arena.
     */
    virtual ~Triangulator() {
    }

    /**
     * @brief Flatten input verbs into device-space vertex lists.
     * @param tolerance Maximum chord error in device pixels.
     * @param clipBounds Device bounds for inverse fills.
     * @param contours Array of per-contour vertex chains.
     * @param isLinear Output flag cleared when a curve requires subdivision.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void PathToContours(
        float            tolerance,
        const FloatRect& clipBounds,
        VertexList*      contours,
        bool*            isLinear) const;

    /**
     * @brief Clean and connect flattened contours before sweep sorting.
     * @param contours Array of per-contour vertex chains.
     * @param contourCnt Number of available contour lists.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void
    ContoursToMesh(VertexList* contours, int contourCnt, VertexList* mesh, const Comparator& c);

    /**
     * @brief Merge two offset chains and restore links while coalescing shared positions.
     * @param front First chain consumed by the merge.
     * @param back Second chain, selected first on equal positions.
     * @param result Destination for the doubly linked sweep chain.
     * @param c Lexicographic sweep order.
     * @return Number of vertices remaining in the combined chain.
     */
    int MergeOffsets(VertexList& front, VertexList& back, VertexList& result, const Comparator& c)
        const;

    /**
     * @brief Sort and coalesce vertices along the longer axis of the path bounds.
     * @param vertices Contour list replaced by the doubly linked sweep chain.
     * @param c Lexicographic sweep order.
     * @param count Output number of surviving vertices for the sweep budget.
     * @return True when coincident vertices were merged.
     */
    bool SortMesh(VertexList* vertices, const Comparator& c, int& count) const;

    /**
     * @brief Classification of the planarization pass.
     */
    enum class SimplifyResult {
        /**
         * @brief Mesh edit could not preserve the sweep invariants.
         */
        FAILED,

        /**
         * @brief No self-intersection was split.
         */
        ALREADY_SIMPLE,

        /**
         * @brief The sweep encountered a self-intersection.
         */
        FOUND_SELF_INTERSECTION
    };

    /**
     * @brief Outcome of a local edit during intersection processing.
     */
    enum class EditResult {
        /**
         * @brief No edit was required.
         */
        UNCHANGED,

        /**
         * @brief Local topology changed.
         */
        CHANGED,

        /**
         * @brief Processing stopped before the mesh was planar.
         */
        ABORTED
    };

    /**
     * @brief Split crossings and coalesce overlaps while advancing the sweep.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @param initialNumVertices Number of vertices surviving the preceding merge pass.
     * @return Whether the mesh was simple, repaired or aborted.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    [[nodiscard]] SimplifyResult
    Simplify(VertexList* mesh, const Comparator& c, int initialNumVertices);

    /**
     * @brief Build monotone chains from the ordered planar mesh.
     * @param vertices Vertex chain in sweep order.
     * @param order Sweep ordering inherited by the coverage pass.
     * @return Arena-owned region list and a success flag distinguishing empty output from failure.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    virtual std::tuple<Poly*, bool> Tessellate(
        const VertexList&                  vertices,
        [[maybe_unused]] const Comparator& order);

    /**
     * @brief Visit selected winding regions in painter order.
     * @param polys Head of the winding regions or null for empty geometry.
     * @param overrideFillType Interior rule for this emission pass.
     * @param data Borrowed triangle destination and viewport mapping.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void PolysToTriangles(
        Poly*                 polys,
        ContourPathFillType   overrideFillType,
        const TriangleStream& data) const;

    /**
     * @brief Remove convex ears in monotone chain order.
     * @param monotonePoly Chain ready for triangulation.
     * @param data Borrowed triangle destination and viewport mapping.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void EmitMonotonePolygon(const MonotonePolygon* monotonePoly, const TriangleStream& data) const;

    /**
     * @brief Write a triangle with winding-correct vertex order and coverage.
     * @param prev Preceding node in traversal order.
     * @param curr Current corner of the triangle.
     * @param next Following node in traversal order.
     * @param winding Signed crossing count.
     * @param data Borrowed triangle destination and viewport mapping.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void EmitTriangle(
        Vertex*               prev,
        Vertex*               curr,
        Vertex*               next,
        int                   winding,
        const TriangleStream& data) const;

    /**
     * @brief Emit the monotone chains belonging to a winding region.
     * @param poly Current winding region.
     * @param data Borrowed triangle destination and viewport mapping.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void EmitPoly(const Poly* poly, const TriangleStream& data) const;

    /**
     * @brief Start a winding region at the current sweep vertex.
     * @param head First linked node.
     * @param v Vertex at the current sweep position.
     * @param winding Signed crossing count.
     * @return Arena-owned region.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    Poly* MakePoly(Poly** head, Vertex* v, int winding) const;

    /**
     * @brief Store a device point in contour traversal order.
     * @param p Device position in pixels.
     * @param contour Destination vertex chain.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void AppendPointToContour(const FloatPoint& p, VertexList* contour) const;

    /**
     * @brief Subdivide a quadratic until its chord error satisfies the device tolerance.
     * @param pts Control points in device coordinates.
     * @param toleranceSqd Squared chord tolerance in device pixels.
     * @param contour Destination vertex chain.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void AppendQuadraticToContour(const FloatPoint pts[3], float toleranceSqd, VertexList* contour)
        const;

    /**
     * @brief Recursively bisect a cubic within its remaining subdivision budget.
     * @param p0 First endpoint in device pixels.
     * @param p1 Second control position in device pixels.
     * @param p2 Third control position in device pixels.
     * @param p3 Final endpoint in device pixels.
     * @param tolSqd Squared chord tolerance in device pixels.
     * @param contour Destination vertex chain.
     * @param pointsLeft Remaining subdivision budget.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void GenerateCubicPoints(
        const FloatPoint& p0,
        const FloatPoint& p1,
        const FloatPoint& p2,
        const FloatPoint& p3,
        float             tolSqd,
        VertexList*       contour,
        int               pointsLeft) const;

    /**
     * @brief Test the accumulated winding against the requested interior rule.
     * @param winding Signed crossing count.
     * @return True for a filled winding level.
     */
    bool ApplyFillType(int winding) const;

    /**
     * @brief Start a new chain in the sweep arena.
     * @param edge Segment being processed.
     * @param side Polygon chain selected by the sweep.
     * @param winding Signed crossing count.
     * @return Arena-owned monotone chain.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    MonotonePolygon* AllocateMonotonePolygon(ChainEdge* edge, Side side, int winding);

    /**
     * @brief Construct a segment in the sweep arena and update the edge budget.
     * @param top Earlier endpoint.
     * @param bottom Later endpoint.
     * @param winding Signed crossing count.
     * @param type Role of the segment in the mesh.
     * @return Arena-owned segment.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    Edge* AllocateEdge(Vertex* top, Vertex* bottom, int winding, EdgeType type);

    /**
     * @brief Connect two different points and maintain incident edge order.
     * @param prev Preceding node in traversal order.
     * @param next Following node in traversal order.
     * @param type Role of the segment in the mesh.
     * @param c Lexicographic sweep order.
     * @return Arena-owned segment or null for coincident endpoints.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    Edge* MakeEdge(Vertex* prev, Vertex* next, EdgeType type, const Comparator& c);

    /**
     * @brief Replace the earlier endpoint and repair the active edge order.
     * @param edge Segment being processed.
     * @param v Vertex at the current sweep position.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param c Lexicographic sweep order.
     * @return True on successful repair.
     */
    [[nodiscard]] bool SetTop(
        Edge*             edge,
        Vertex*           v,
        EdgeList*         activeEdges,
        Vertex**          current,
        const Comparator& c) const;

    /**
     * @brief Replace the later endpoint and repair the active edge order.
     * @param edge Segment being processed.
     * @param v Vertex at the current sweep position.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param c Lexicographic sweep order.
     * @return True on successful repair.
     */
    [[nodiscard]] bool SetBottom(
        Edge*             edge,
        Vertex*           v,
        EdgeList*         activeEdges,
        Vertex**          current,
        const Comparator& c) const;

    /**
     * @brief Consolidate overlapping incoming segments.
     * @param edge Segment being processed.
     * @param other Second primitive in the comparison.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param c Lexicographic sweep order.
     * @return True on successful repair.
     */
    [[nodiscard]] bool MergeEdgesAbove(
        Edge*             edge,
        Edge*             other,
        EdgeList*         activeEdges,
        Vertex**          current,
        const Comparator& c) const;

    /**
     * @brief Consolidate overlapping outgoing segments.
     * @param edge Segment being processed.
     * @param other Second primitive in the comparison.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param c Lexicographic sweep order.
     * @return True on successful repair.
     */
    [[nodiscard]] bool MergeEdgesBelow(
        Edge*             edge,
        Edge*             other,
        EdgeList*         activeEdges,
        Vertex**          current,
        const Comparator& c) const;

    /**
     * @brief Orient and attach a bridge with the requested winding scale.
     * @param prev Preceding node in traversal order.
     * @param next Following node in traversal order.
     * @param type Role of the segment in the mesh.
     * @param c Lexicographic sweep order.
     * @param windingScale Multiplier for winding after endpoint orientation.
     * @return Arena-owned bridge or null for a degenerate pair.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    Edge* MakeConnectingEdge(
        Vertex*           prev,
        Vertex*           next,
        EdgeType          type,
        const Comparator& c,
        int               windingScale = 1);

    /**
     * @brief Transfer incidence from the discarded vertex to its survivor.
     * @param src Vertex to detach.
     * @param dst Destination vertex in sweep order.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     */
    void MergeVertices(Vertex* src, Vertex* dst, VertexList* mesh, const Comparator& c) const;

    /**
     * @brief Locate the nearest active segments on either side of a vertex.
     * @param v Vertex at the current sweep position.
     * @param edges Ordered active segments.
     * @param left Segment on the left side of the interval.
     * @param right Segment on the right side of the interval.
     */
    static void
    FindEnclosingEdges(const Vertex& v, const EdgeList& edges, Edge** left, Edge** right);

    /**
     * @brief Combine incident runs on the same supporting line.
     * @param edge Segment being processed.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param c Lexicographic sweep order.
     * @return True on successful repair.
     */
    bool MergeCollinearEdges(
        Edge*             edge,
        EdgeList*         activeEdges,
        Vertex**          current,
        const Comparator& c) const;

    /**
     * @brief Replace a segment by two pieces meeting at a shared vertex.
     * @param edge Segment being processed.
     * @param v Vertex at the current sweep position.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param c Lexicographic sweep order.
     * @return Topology change status or failure if repair could not finish.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    EditResult
    SplitEdge(Edge* edge, Vertex* v, EdgeList* activeEdges, Vertex** current, const Comparator& c);

    /**
     * @brief Repair the sweep order where adjacent segments intersect.
     * @pre Both segments have live endpoints and distinct starts and ends.
     * @param left Segment on the left side of the interval.
     * @param right Segment on the right side of the interval.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param c Lexicographic sweep order.
     * @return Topology change status or failure if repair could not finish.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    EditResult IntersectEdgePair(
        Edge*             left,
        Edge*             right,
        EdgeList*         activeEdges,
        Vertex**          current,
        const Comparator& c);

    /**
     * @brief Insert a generated point near its predecessor in sweep order.
     * @param p Device position in pixels.
     * @param alpha Coverage in the range zero to 255.
     * @param mesh Vertex chain for the current pass.
     * @param reference Nearby vertex from which to search for the insertion point.
     * @param c Lexicographic sweep order.
     * @return Arena-owned insertion in the sorted chain.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    Vertex* MakeSortedVertex(
        const FloatPoint& p,
        std::uint8_t      alpha,
        VertexList*       mesh,
        Vertex*           reference,
        const Comparator& c) const;

    /**
     * @brief Construct a partner along the angle bisector at an intersection.
     * @param edge1 First incident segment.
     * @param edge2 Second incident segment.
     * @param v Vertex at the current sweep position.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void ComputeBisector(Edge* edge1, Edge* edge2, Vertex* v) const;

    /**
     * @brief Test adjacent active edges and insert a shared vertex where necessary.
     * @pre Both active edges must be non-null.
     * @param left Segment on the left side of the interval.
     * @param right Segment on the right side of the interval.
     * @param activeEdges Active edge chain at the current sweep position.
     * @param current Sweep cursor updated when a repair requires rewinding.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @return Topology change status or failure if repair could not finish.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    EditResult CheckForIntersection(
        Edge*             left,
        Edge*             right,
        EdgeList*         activeEdges,
        Vertex**          current,
        VertexList*       mesh,
        const Comparator& c);

    /**
     * @brief Remove duplicate and unusable vertices before edge construction.
     * @param contours Array of per-contour vertex chains.
     * @param contourCnt Number of available contour lists.
     */
    void SanitizeContours(VertexList* contours, int contourCnt) const;

    /**
     * @brief Restore predecessor links and coalesce equal positions in the sorted mesh.
     * @tparam RepairOrder Clamp inversions introduced by offset intersection repairs.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @param count Output number of surviving vertices for the sweep budget.
     * @return True if coincident vertices affected mesh complexity.
     */
    template <bool RepairOrder>
    bool MergeCoincidentVertices(VertexList* mesh, const Comparator& c, int& count) const;

    /**
     * @brief Connect contour neighbors and orient each segment in sweep order.
     * @param contours Array of per-contour vertex chains.
     * @param contourCnt Number of available contour lists.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void BuildEdges(VertexList* contours, int contourCnt, VertexList* mesh, const Comparator& c);

    /**
     * @brief Partition flattened contours into monotone winding regions.
     * @param contours Array of per-contour vertex chains.
     * @param contourCnt Number of available contour lists.
     * @return Arena-owned region list and a success flag distinguishing empty output from failure.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    std::tuple<Poly*, bool> ContoursToPolys(VertexList* contours, int contourCnt);

    /**
     * @brief Flatten and partition the input according to the chosen sweep.
     * @param tolerance Maximum chord error in device pixels.
     * @param clipBounds Device bounds for inverse fills.
     * @param isLinear Output flag cleared when a curve requires subdivision.
     * @return Arena-owned region list and a success flag distinguishing empty output from failure.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    std::tuple<Poly*, bool>
    PathToPolys(float tolerance, const FloatRect& clipBounds, bool* isLinear);

    /**
     * @brief Bound output vertices for regions selected by the fill rule.
     * @param polys Head of the winding regions or null for empty geometry.
     * @param overrideFillType Interior rule for this emission pass.
     * @return Upper bound in vertices before degenerate triangle rejection.
     */
    static std::int64_t CountPoints(Poly* polys, ContourPathFillType overrideFillType);

    /**
     * @brief Visit selected winding regions in painter order.
     * @param polys Head of the winding regions or null for empty geometry.
     * @param stream Borrowed destination for ordered triangles.
     * @return Vertex count, zero for empty output or a negative value on overflow.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    int PolysToTriangles(Poly* polys, const TriangleStream& stream) const;

    /**
     * @brief Binary32 input contours retained during the sweep.
     */
    const ContourPath& path_;

    /**
     * @brief Borrowed arena that outlives every linked node in this sweep.
     */
    Workspace* const alloc_;

    /**
     * @brief Number of segments allocated during this sweep.
     */
    int num_edges_ = 0;

    /**
     * @brief Current recursion depth of collinear repairs.
     */
    mutable int merge_collinear_stack_count_ = 0;

    /**
     * @brief Quantize endpoints to the coverage lattice before sorting.
     */
    bool round_vertices_to_quarter_pixel_ = false;

    /**
     * @brief Include per-vertex alpha in the triangle output.
     */
    bool emit_coverage_ = false;

    /**
     * @brief Retain intermediate vertices along straight edges.
     */
    bool preserve_collinear_vertices_ = false;
};

}

#endif
