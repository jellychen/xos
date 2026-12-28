/**
 * @file offset-region.cc
 * @brief Shares interior edges and moves one connected corner fan per contour sector.
 */

#include "offset-region.h"

#include "surface/algorithms/normals.h"
#include "surface/operator/selection-marks.h"
#include "surface/operator/selection-normal.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace XOS::TS::Surface::FaceOps::Detail {

namespace {

/**
 * @brief Measures the unit inward tangent of an oriented contour edge.
 * @param mesh Undisplaced region.
 * @param side Boundary halfedge with its selected face on the left.
 * @return Inward direction on this edge's own face plane.
 */
glm::vec3 Inward(const Mesh& mesh, Halfedge side) {
    const auto normal  = ToGLM(FaceNormal(mesh, mesh.GetFace(side)));
    const auto tangent = ToGLM(mesh.HalfedgeDir(side));
    return Surface::Detail::SelectionNormal(glm::cross(normal, tangent));
}

/**
 * @brief A corner on a crease must stay in both incident planes. Use the
 * actual internal edge as the rail, ignoring coplanar triangulation seams.
 * Multiple non-collinear folds have no common sliding line.
 */
glm::vec3 InsetDirection(const Mesh& mesh, Halfedge side, Halfedge next) {
    const auto u = Inward(mesh, side), v = Inward(mesh, next);
    const auto bisector = Surface::Detail::SelectionNormal(u + v);
    const float scale = glm::dot(bisector, v);
    const auto planar = scale > Base::kEpsilon ? bisector / scale : v;
    glm::vec3 rail{};
    for (auto edge = mesh.NextHalfedge(side); edge != next;
         edge = mesh.NextHalfedge(mesh.OppositeHalfedge(edge))) {
        const auto a = ToGLM(FaceNormal(mesh, mesh.GetFace(edge)));
        const auto b = ToGLM(FaceNormal(mesh, mesh.GetFace(mesh.OppositeHalfedge(edge))));
        const auto fold = glm::cross(a, b);
        if (glm::dot(fold, fold) < 1.e-10f) {
            continue;
        }
        const auto direction = Surface::Detail::SelectionNormal(ToGLM(mesh.HalfedgeDir(edge)));
        if (glm::dot(rail, rail) > 0 && std::abs(glm::dot(rail, direction)) < .99999f) {
            return planar;
        }
        rail = direction;
    }
    const float left = glm::dot(rail, u), right = glm::dot(rail, v);
    if (left * right <= 0.f || std::abs(left + right) < 1.e-5f) {
        return planar;
    }
    // Match the requested mean perpendicular width on the two rim edges.
    return rail * (2.f / (left + right));
}

/**
 * @brief Retains a reversed base when extruding a complete open component.
 * @param mesh Original sheet, still carrying its unmodified face loops.
 * @param cluster Connected cap polygons to duplicate with reversed winding.
 * @param rim Original perimeter whose empty opposite sides close the base.
 */
void CloseBase(
    Mesh&                            mesh,
    const MeshConnectedFacesCluster& cluster,
    const std::vector<OffsetCorner>& rim) {
    /*
     * Old perimeter vertices stay on the base. Interior vertices need their own
     * stationary copies because all original internal edges belong to the cap.
     */
    std::unordered_map<IndexType, Vertex>   base;
    std::unordered_map<IndexType, Halfedge> reversed;
    for (const auto& corner : rim) {
        base.emplace(corner.source_.Index(), corner.source_);
        reversed.emplace(corner.incoming_.Index(), mesh.OppositeHalfedge(corner.incoming_));
    }
    const auto bottom = [&](Vertex vertex) {
        auto& copy = base[vertex.Index()];
        if (!copy.IsValid()) {
            const auto point = mesh.GetPosition(vertex);
            copy             = mesh.AddVertex(point);
            mesh.CopyVertexCustomProperties(vertex, copy);
        }
        return copy;
    };

    /*
     * Both polygons adjacent to an interior edge share its reversed copy.
     * The original boundary side already has the required opposite orientation.
     */
    for (auto face : cluster.Faces()) {
        const auto duplicate = mesh.NewFace();
        mesh.CopyFaceCustomProperties(face, duplicate);
        Halfedge first, previous;
        for (auto side : mesh.Halfedges(face)) {
            const auto from = bottom(mesh.FromVertex(side));
            const auto to   = bottom(mesh.ToVertex(side));
            auto       copy = reversed[side.Index()];
            if (!copy.IsValid()) {
                copy                                          = mesh.NewEdge(to, from);
                reversed[mesh.OppositeHalfedge(side).Index()] = mesh.OppositeHalfedge(copy);
                mesh.CopyEdgeCustomProperties(mesh.GetEdge(side), mesh.GetEdge(copy));
            }
            mesh.CopyHalfedgeCustomProperties(mesh.PrevHalfedge(side), copy);
            mesh.SetHalfedge(to, copy);
            mesh.SetFace(copy, duplicate);
            if (previous.IsValid()) {
                mesh.SetNextHalfedge(copy, previous);
            } else {
                first = copy;
            }
            previous = copy;
        }
        mesh.SetNextHalfedge(first, previous);
        mesh.SetHalfedge(duplicate, first);
    }
}

/**
 * @brief Links a wall between successive outline corners. The old side stays on the base.
 * @param mesh Mesh with all cap loops already linked.
 * @param a Start of the directed base side.
 * @param b End of the directed base side.
 */
void LinkWall(Mesh& mesh, const OffsetCorner& a, const OffsetCorner& b) {
    const auto side = b.incoming_;
    const auto face = mesh.GetFace(side);
    const auto back = mesh.OppositeHalfedge(b.cap_);
    const auto down = mesh.OppositeHalfedge(a.up_);
    const auto wall = mesh.NewFace();
    mesh.CopyFaceCustomProperties(face, wall);
    mesh.SetHalfedge(face, b.cap_);
    mesh.SetHalfedge(wall, side);
    for (auto h : {side, b.up_, back, down}) {
        mesh.SetFace(h, wall);
    }
    mesh.SetNextHalfedge(side, b.up_);
    mesh.SetNextHalfedge(b.up_, back);
    mesh.SetNextHalfedge(back, down);
    mesh.SetNextHalfedge(down, side);

    mesh.SetHalfedge(a.moved_, down);
    mesh.SetHalfedge(b.moved_, back);
    mesh.SetHalfedge(a.source_, side);
    mesh.SetHalfedge(b.source_, b.up_);
}

}

/**
 * @brief Inserts a quad only where a selected face meets an unselected side.
 * @param mesh Manifold being edited.
 * @param cluster Selected faces connected through edges.
 * @param inset Whether to compute the offset from both incident boundary tangents.
 * @return Perimeter records in cyclic order, with one independent cycle per contour.
 */
std::vector<OffsetCorner>
ConnectRegion(Mesh& mesh, const MeshConnectedFacesCluster& cluster, bool inset) {
    Surface::Detail::SelectionMarks selected, visited;
    for (auto face : cluster.Faces()) {
        (void)selected.Insert(face.Index());
    }

    /*
     * Rotate through the selected fan until its other boundary is reached.
     * A repeated vertex in distinct sectors gets distinct spokes. Interior
     * edges have no spoke or wall, even at concave corners or hole boundaries.
     */
    std::vector<OffsetCorner> rim;
    rim.reserve(cluster.Borders().size());
    for (const auto seed : cluster.Borders()) {
        if (visited.Contains(seed.Index())) {
            continue;
        }
        const auto first = rim.size();
        auto       side  = seed;
        do {
            (void)visited.Insert(side.Index());
            auto& corner     = rim.emplace_back();
            corner.incoming_ = side;
            corner.source_   = mesh.ToVertex(side);
            auto next        = mesh.NextHalfedge(side);
            while (selected.Contains(mesh.GetFace(mesh.OppositeHalfedge(next)).Index())) {
                next = mesh.NextHalfedge(mesh.OppositeHalfedge(next));
            }
            if (inset) {
                corner.direction_ = InsetDirection(mesh, side, next);
            }
            corner.next_ = next == seed ? first : rim.size();
            side         = next;
        } while (side != seed);
    }

    /*
     * A completely selected open component becomes a closed shell. A partial
     * selection keeps its unselected neighbors as the original base instead.
     */
    if (!inset && !rim.empty() && std::all_of(rim.begin(), rim.end(), [&](const auto& corner) {
            return mesh.IsBoundary(mesh.OppositeHalfedge(corner.incoming_));
        })) {
        CloseBase(mesh, cluster, rim);
    }

    /*
     * Copy vertex and corner provenance before replacing any source face links.
     * A corner UV belongs to its face, including along a seam between two caps.
     */
    for (auto& corner : rim) {
        const auto point = mesh.GetPosition(corner.source_);
        corner.moved_    = mesh.AddVertex(point);
        mesh.CopyVertexCustomProperties(corner.source_, corner.moved_);
        corner.up_ = mesh.NewEdge(corner.source_, corner.moved_);
    }
    for (const auto& a : rim) {
        auto&      b    = rim[a.next_];
        const auto back = mesh.NewEdge(b.moved_, a.moved_);
        const auto prev = mesh.PrevHalfedge(b.incoming_);
        b.cap_          = mesh.OppositeHalfedge(back);
        mesh.SetFace(b.cap_, mesh.GetFace(b.incoming_));
        mesh.CopyEdgeCustomProperties(mesh.GetEdge(b.incoming_), mesh.GetEdge(back));
        mesh.CopyHalfedgeCustomProperties(b.incoming_, b.cap_);
        mesh.CopyHalfedgeCustomProperties(b.incoming_, b.up_);
        mesh.CopyHalfedgeCustomProperties(prev, back);
        mesh.CopyHalfedgeCustomProperties(prev, mesh.OppositeHalfedge(a.up_));
    }

    /*
     * Transfer every interior halfedge ending in the sector to the same new
     * vertex. Preserve its handle, opposite, face, UV and custom attributes.
     */
    for (const auto& a : rim) {
        const auto& b     = rim[a.next_];
        const auto  first = mesh.NextHalfedge(a.incoming_);
        if (first == b.incoming_) {
            mesh.SetNextHalfedge(a.cap_, b.cap_);
            continue;
        }
        auto side = first;
        do {
            const auto incoming = mesh.OppositeHalfedge(side);
            mesh.SetVertex(incoming, a.moved_);
            side = mesh.NextHalfedge(incoming);
        } while (side != b.incoming_);
        mesh.SetNextHalfedge(a.cap_, first);
        mesh.SetNextHalfedge(mesh.PrevHalfedge(b.incoming_), b.cap_);
    }
    for (const auto& a : rim) {
        LinkWall(mesh, a, rim[a.next_]);
    }
    for (const auto& corner : rim) {
        mesh.VertexAdjustOutgoingHalfedge(corner.source_);
    }
    return rim;
}

}
