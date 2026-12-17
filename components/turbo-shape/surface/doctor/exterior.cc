/**
 * @file exterior.cc
 * @brief Reconciles intersections and subdivides coincident sides before connecting faces.
 */

#include "exterior.h"

#include "geometry.h"
#include "base/math/spatial/aabb/box-tree.h"
#include "surface/scoped-recycler.h"

#include <algorithm>

namespace XOS::TS::Surface::Doctor::Detail {

namespace {

using XOS::TS::Detail::Bounds;

/**
 * @brief Shares precisely coincident cut points without welding separate nearby walls.
 */
class Seam final {
public:

    /**
     * @brief Indexes cut vertices and gives matching original vertices priority.
     * @param skin Retained planar fragments.
     * @param mesh Source mesh.
     */
    Seam(const Exterior& skin, const Mesh& mesh) : epsilon_(skin.epsilon_) {
        for (const auto& piece : skin.pieces_) {
            for (const auto& p : piece.second) {
                points_.emplace_back().Extend(p);
            }
        }
        tree_.Build(points_);
        vertices_.resize(points_.size());
        for (auto face : skin.affected_) {
            for (auto v : mesh.Vertices(face)) {
                const auto index = Find(Position(mesh, v));
                if (index < vertices_.size() && !vertices_[index].IsValid()) {
                    vertices_[index] = v;
                }
            }
        }
    }

    /**
     * @brief Returns a shared vertex, creating a new point only for a genuine cut.
     * @param mesh Private candidate.
     * @param p Coordinate before scalar conversion.
     * @param original Original vertex when the point is outside the seam index.
     * @return Vertex belonging to the candidate.
     */
    Vertex Get(Mesh& mesh, const glm::dvec3& p, Vertex original = {}) {
        const auto i = Find(p);
        if (i == points_.size()) {
            return original;
        }
        if (!vertices_[i].IsValid()) {
            const auto q = points_[i].low_;
            vertices_[i] = mesh.AddVertex(q.x, q.y, q.z);
        }
        return vertices_[i];
    }

    /**
     * @brief Splits a directed edge at all intermediate cut vertices to prevent T junctions.
     * @param mesh Private version where generated vertices live.
     * @param a First endpoint.
     * @param b Last endpoint.
     * @param ring Destination with the first endpoint already present.
     */
    void Insert(Mesh& mesh, const glm::dvec3& a, const glm::dvec3& b, std::vector<Vertex>& ring) {
        const auto d      = b - a;
        const auto length = glm::length(d);
        if (length <= 2 * epsilon_) {
            return;
        }
        Bounds bounds;
        bounds.Extend(a);
        bounds.Extend(b);
        interior_.clear();
        tree_.Overlap(bounds, epsilon_, [&](uint32_t j) {
            const auto&  p = points_[j].low_;
            const double s = glm::dot(p - a, d) / length;
            if (s <= epsilon_ || s >= length - epsilon_ ||
                glm::length(p - a - (s / length) * d) > epsilon_) {
                return;
            }
            interior_.emplace_back(s, Get(mesh, p));
        });
        std::sort(interior_.begin(), interior_.end());
        for (const auto& [parameter, v] : interior_) {
            if (ring.back() != v) {
                ring.push_back(v);
            }
        }
    }

private:

    /**
     * @brief Chooses the first record within a scale-relative roundoff neighborhood.
     * @param p Requested location.
     * @return Stable representative or the record count.
     */
    size_t Find(const glm::dvec3& p) const {
        Bounds point;
        point.Extend(p);
        auto id = points_.size();
        tree_.Overlap(point, epsilon_, [&](uint32_t j) {
            if (j < id && points_[j].DistanceSquared(p) <= epsilon_ * epsilon_) {
                id = j;
            }
        });
        return id;
    }

    /**
     * @brief Geometric tolerance and index over only the new fragments.
     */
    double                   epsilon_;
    XOS::TS::Detail::BoxTree tree_;
    std::vector<Bounds>      points_;
    std::vector<Vertex>      vertices_;

    /**
     * @brief Reusable sorted edge events.
     */
    std::vector<std::pair<double, Vertex>> interior_;
};

}

/**
 * @brief Reuses existing vertex slots and removes only obsolete edges and polygons.
 * @param mesh Unpublished mesh.
 * @param shells Original shell topology.
 * @return True when the resulting halfedge graph is a closed manifold.
 */
bool Exterior::Assemble(Mesh& mesh, const Shells& shells) const {
    if (kept_.empty() && pieces_.empty()) {
        return false;
    }
    const auto original = mesh.MakeSnapshot();
    Seam       seam(*this, *original);
    {
        const Surface::Detail::ScopedRecycler discard;
        for (auto face : affected_) {
            for (auto h : original->Halfedges(face)) {
                mesh.SetHalfedge(original->ToVertex(h), Halfedge());
                mesh.DeleteEdgeUnchecked(original->GetEdge(h));
            }
            mesh.DeleteFaceUnchecked(face);
        }
    }
    const Surface::Detail::ScopedRecycler append;
    std::vector<Vertex>                   ring, source;
    Loop                                  contour;
    const auto                            emit = [&](Face owner, const Loop& loop) {
        ring.clear();
        for (size_t i = 0; i < loop.size(); ++i) {
            const auto v = seam.Get(mesh, loop[i], source.empty() ? Vertex() : source[i]);
            if (!v.IsValid()) {
                return false;
            }
            if (ring.empty() || ring.back() != v) {
                ring.push_back(v);
            }
            seam.Insert(mesh, loop[i], loop[(i + 1) % loop.size()], ring);
        }
        if (!ring.empty() && ring.back() == ring.front()) {
            ring.pop_back();
        }
        if (ring.size() < 3) {
            return false;
        }
        const auto face = mesh.AddFace(ring);
        mesh.CopyFaceCustomProperties(owner, face);
        for (auto side : mesh.Halfedges(face)) {
            const auto a = mesh.FromVertex(side), b = mesh.ToVertex(side);
            if (!original->Available(b)) {
                continue;
            }
            for (auto old : original->Halfedges(owner)) {
                if (original->ToVertex(old) == b) {
                    mesh.CopyHalfedgeCustomProperties(old, side);
                    if (original->FromVertex(old) == a) {
                        mesh.CopyEdgeCustomProperties(original->GetEdge(old), mesh.GetEdge(side));
                    }
                    break;
                }
            }
        }
        return true;
    };

    for (auto face : kept_) {
        contour.clear();
        source.clear();
        for (auto v : original->Vertices(face)) {
            contour.push_back(Position(*original, v));
            source.push_back(v);
        }
        if (shells.volumes_[shells.labels_[face.Index()]] < 0) {
            std::reverse(contour.begin(), contour.end());
            std::reverse(source.begin(), source.end());
        }
        if (!emit(face, contour)) {
            return false;
        }
    }
    source.clear();
    for (const auto& [owner, loop] : pieces_) {
        if (!emit(owner, loop)) {
            return false;
        }
    }
    for (auto v : mesh.Vertices()) {
        if (!mesh.GetHalfedge(v).IsValid()) {
            mesh.DeleteVertexUnchecked(v);
        }
    }
    mesh.GarbageCollection();
    return mesh.IsManifoldSurface(true);
}

}
