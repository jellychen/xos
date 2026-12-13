/**
 * @file feather-triangulator.h
 * @brief Boundary extraction, offset generation and overlap resolution.
 */

/*
 * Copyright 2020 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_FEATHER_TRIANGULATOR_H
#define XOS_PICASSO_XPU_CORE_FEATHER_TRIANGULATOR_H

#include "triangulator.h"
#include "vertex-list.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Coverage sweep over the paired inner and outer offsets of a filled path.
 * @details Extract boundaries after winding classification. Intersect inward and outward
 * half-pixel offsets, then collapse overlaps in coverage order. Simple contours can emit
 * the exterior ramp directly. Complex contours require a second planarization pass over
 * the connected inner and outer meshes before emission.
 */
class FeatherTriangulator : private Triangulator {
public:

    /**
     * @brief Build a quarter-pixel mesh and emit triangles with interpolated coverage.
     * @param alloc Exclusive storage for the current sweep.
     * @param path Input contours borrowed until triangulation completes.
     * @param tolerance Maximum chord error in device pixels.
     * @param clipBounds Device bounds for inverse fills.
     * @param stream Borrowed destination for ordered triangles.
     * @return Vertex count, zero for empty output or a negative value on overflow.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    static int PathToAATriangles(
        Workspace&            alloc,
        const ContourPath&    path,
        float                 tolerance,
        const FloatRect&      clipBounds,
        const TriangleStream& stream) {
        FeatherTriangulator aaTriangulator(path, &alloc);
        aaTriangulator.round_vertices_to_quarter_pixel_ = true;
        aaTriangulator.emit_coverage_                   = true;
        bool isLinear;
        auto [polys, success] = aaTriangulator.PathToPolys(tolerance, clipBounds, &isLinear);
        if (!success) {
            return 0;
        }
        return aaTriangulator.PolysToAATriangles(polys, stream);
    }
    struct SkeletonEdge;
    struct EventList;
    struct Event;
    struct EventComparator;

private:

    /**
     * @brief Initialize coverage sweep over the paired inner and outer offsets of a filled path.
     * @param path Input contours borrowed until triangulation completes.
     * @param alloc Scratch arena borrowed for the entire sweep.
     */
    FeatherTriangulator(const ContourPath& path, Workspace* alloc) : Triangulator(path, alloc) {
    }

    /**
     * @brief Follow a connected sequence of boundary segments.
     * @param boundary Linked contour separating opposite fill states.
     * @param e Segment being processed.
     */
    void ExtractBoundary(EdgeList* boundary, Edge* e) const;

    /**
     * @brief Trace all transitions between filled and unfilled faces.
     * @param inMesh Planarized input vertices.
     * @param innerVertices Destination of the inward offset.
     * @param c Lexicographic sweep order.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void
    ExtractBoundaries(const VertexList& inMesh, VertexList* innerVertices, const Comparator& c);

    /**
     * @brief Remove short reversals that would invert the half-pixel offsets.
     * @param boundary Linked contour separating opposite fill states.
     * @param c Lexicographic sweep order.
     */
    void SimplifyBoundary(EdgeList* boundary, const Comparator& c);

    /**
     * @brief Intersect half-pixel offsets to construct paired coverage vertices.
     * @param boundary Linked contour separating opposite fill states.
     * @param innerMesh Interior offset vertices.
     * @param c Lexicographic sweep order.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void StrokeBoundary(EdgeList* boundary, VertexList* innerMesh, const Comparator& c);

    /**
     * @brief Offset the selected boundaries and retessellate overlapping coverage regions.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @return Arena-owned region list and a success flag distinguishing empty output from failure.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    std::tuple<Poly*, bool> Tessellate(const VertexList& mesh, const Comparator& c) override;

    /**
     * @brief Emit interior and feather geometry with byte coverage.
     * @param polys Head of the winding regions or null for empty geometry.
     * @param stream Borrowed destination for ordered triangles.
     * @return Vertex count, zero for empty output or a negative value on overflow.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    int PolysToAATriangles(Poly* polys, const TriangleStream& stream) const;

    /**
     * @brief Schedule a candidate intersection of moving offset endpoints.
     * @param e Segment being processed.
     * @param events Pending collapse queue.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void MakeEvent(SkeletonEdge* e, EventList* events) const;

    /**
     * @brief Schedule a candidate intersection of moving offset endpoints.
     * @param edge Segment being processed.
     * @param v Vertex at the current sweep position.
     * @param dest Surviving endpoint.
     * @param events Pending collapse queue.
     * @param c Lexicographic sweep order.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void MakeEvent(
        SkeletonEdge*     edge,
        Vertex*           v,
        Vertex*           dest,
        EventList*        events,
        const Comparator& c) const;

    /**
     * @brief Link corresponding vertices of the two offset meshes.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void ConnectPartners(VertexList* mesh, const Comparator& c);

    /**
     * @brief Discard edges whose adjacent faces have equal fill status.
     * @param mesh Vertex chain for the current pass.
     */
    void RemoveNonBoundaryEdges(const VertexList& mesh) const;

    /**
     * @brief Bridge a collapsed vertex to a surviving skeleton endpoint.
     * @param v Vertex at the current sweep position.
     * @param dest Surviving endpoint.
     * @param c Lexicographic sweep order.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void ConnectSkeletonEdge(Vertex* v, Vertex* dest, const Comparator& c);

    /**
     * @brief Process skeleton events in coverage order to resolve overlapping offsets.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @param comp Priority order for opposing collapse directions.
     * @return True when overlap events require another tessellation.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    bool CollapseOverlapRegions(VertexList* mesh, const Comparator& c, EventComparator comp);

    /**
     * @brief Exterior offset vertices retained until coverage emission.
     */
    mutable VertexList outer_mesh_;
};

}

#endif
