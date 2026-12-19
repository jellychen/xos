/**
 * @file mirror-region.cc
 * @brief Builds open inset and extrusion strips directly on an editable symmetry cage.
 */

#include "mirror.h"

#include "surface/algorithms/normals.h"
#include "surface/doctor/doctor.h"
#include "surface/mesh-connected-faces-cluster.h"
#include "surface/operator/selection-marks.h"
#include "surface/scoped-recycler.h"
#include "surface/topology-exception.h"

#include <cmath>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

#include <glm/geometric.hpp>

namespace XOS::TS::Surface {
namespace {

using Vector = glm::dvec3;

/**
 * @brief Stores one region corner, including the optional connection to the old perimeter.
 */
struct Corner {
    /**
     * @brief Resulting control vertex and outward-to-inward side.
     */
    Vertex   moved_;
    Halfedge spoke_;

    /**
     * @brief Inward edge normals and the boundary slide or extrusion direction.
     */
    Vector   first_{0};
    Vector   second_{0};
    Vector   direction_{0};
    unsigned walls_ = 0;

    /**
     * @brief One-based connected region owning the extrusion, or zero before assignment.
     */
    size_t owner_ = 0;
};

/**
 * @brief Converts a control position or translation to working precision.
 * @param p Source value.
 * @return Vector in double precision.
 */
Vector Read(const Point& p) {
    return {p[0], p[1], p[2]};
}

/**
 * @brief Tests both endpoints in one and the same active mirror plane.
 * @param mirror Current modifier.
 * @param a Start position.
 * @param b End position.
 * @return True if extrusion must leave the edge open for the other half.
 */
bool Clipped(const Mirror& mirror, Vector a, Vector b) {
    for (int i = 0; i < 3; ++i) {
        const auto center = Scalar(mirror.origin_[i]);
        if (mirror.axes_[i] && std::abs(a[i] - center) <= mirror.merge_distance_ &&
            std::abs(b[i] - center) <= mirror.merge_distance_) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Computes an even inset or slides a strip endpoint along the uncut boundary.
 * @param corner Directions of incident walls and omitted edge.
 * @return Offset for unit thickness. Singular corners yield a nonfinite value.
 */
Vector Inward(const Corner& corner) {
    if (corner.walls_ == 0) {
        return Vector(0);
    }
    if (corner.walls_ == 1) {
        return corner.direction_ / glm::dot(corner.direction_, corner.first_);
    }
    return (corner.first_ + corner.second_) / (1 + glm::dot(corner.first_, corner.second_));
}

/**
 * @brief Links unoccupied sides at the two ends of each open strip.
 * @param mesh Private mesh with complete interior cycles.
 * @return True when every boundary vertex has exactly one outgoing empty side.
 */
bool LinkBoundaries(Mesh& mesh) {
    std::vector<Halfedge> outgoing(mesh.VerticesSize());
    std::vector<Halfedge> boundary;
    for (auto h : mesh.Halfedges()) {
        auto& current = outgoing[mesh.FromVertex(h).Index()];
        if (mesh.IsBoundary(h)) {
            if (current.IsValid() && mesh.IsBoundary(current)) {
                return false;
            }
            current = h;
            boundary.push_back(h);
        } else if (!current.IsValid()) {
            current = h;
        }
    }
    for (auto h : boundary) {
        const auto next = outgoing[mesh.ToVertex(h).Index()];
        if (!next.IsValid() || !mesh.IsBoundary(next)) {
            return false;
        }
        mesh.SetNextHalfedge(h, next);
    }
    for (auto v : mesh.Vertices()) {
        const auto h = outgoing[v.Index()];
        if (!h.IsValid()) {
            return false;
        }
        const auto old = mesh.GetHalfedge(v);
        if (!old.IsValid() || mesh.FromVertex(old) != v || mesh.IsBoundary(h)) {
            mesh.SetHalfedge(v, h);
        }
    }
    return true;
}

/**
 * @brief Inserts one rectangular strip element while retaining corner and face provenance.
 * @param source Unmodified control cage.
 * @param work Isolated version with the new perimeter vertices.
 * @param h Selected face halfedge on the original perimeter.
 * @param a Start corner of the strip.
 * @param b End corner of the strip.
 * @return New side to substitute for h on the original selected face.
 */
Halfedge Wall(const Mesh& source, Mesh& work, Halfedge h, const Corner& a, const Corner& b) {
    const auto inner = work.NewEdge(a.moved_, b.moved_);
    const auto back  = work.OppositeHalfedge(inner);
    const auto down  = work.OppositeHalfedge(a.spoke_);
    const auto face  = work.NewFace();
    const auto prev  = source.PrevHalfedge(h);
    work.CopyFaceCustomProperties(source.GetFace(h), face);
    work.CopyEdgeCustomProperties(source.GetEdge(h), work.GetEdge(inner));
    work.CopyHalfedgeCustomProperties(h, inner);
    work.CopyHalfedgeCustomProperties(h, b.spoke_);
    work.CopyHalfedgeCustomProperties(prev, back);
    work.CopyHalfedgeCustomProperties(prev, down);
    work.SetHalfedge(face, h);
    for (auto side : {h, b.spoke_, back, down}) {
        work.SetFace(side, face);
    }
    work.SetNextHalfedge(h, b.spoke_);
    work.SetNextHalfedge(b.spoke_, back);
    work.SetNextHalfedge(back, down);
    work.SetNextHalfedge(down, h);
    return inner;
}

/**
 * @brief Computes one displacement per connected region, before changing any corner.
 * @param mesh Validated control.
 * @param faces Selection without stale or repeated handles.
 * @param distance Signed extrusion distance.
 * @param corners Selection vertices receiving each region's translation.
 * @return False for ambiguous normals or separate regions meeting at a single vertex.
 */
bool RegionOffsets(
    Mesh&                                  mesh,
    std::span<const Face>                  faces,
    double                                 distance,
    std::unordered_map<IndexType, Corner>& corners) {
    const auto clusters = MeshConnectedFacesCluster::Divide(&mesh, faces.data(), faces.size());
    size_t     id       = 0;
    for (const auto& cluster : clusters) {
        ++id;
        Vector normal(0);
        for (auto f : cluster.Faces()) {
            normal += Read(LocalFaceNormal(mesh, f));
        }
        const double length = glm::length(normal);
        if (!(length > std::numeric_limits<Scalar>::epsilon() * cluster.Faces().size())) {
            return false;
        }

        /*
         * Distinct edge-connected groups must never reuse a single spoke.
         */
        const Vector step = normal * (distance / length);
        for (auto f : cluster.Faces()) {
            for (auto v : mesh.Vertices(f)) {
                auto& corner = corners.at(v.Index());
                if (corner.owner_ && corner.owner_ != id) {
                    return false;
                }
                corner.owner_     = id;
                corner.direction_ = step;
            }
        }
    }
    return !clusters.empty();
}

/**
 * @brief Displaces a selection with walls only along the effective border.
 * @param mirror Enabled symmetry and edit settings.
 * @param mesh Original control mesh, committed only after evaluating all reflected copies.
 * @param faces Selected control handles.
 * @param offset Extrusion translation. Zero for an inset.
 * @param thickness Inset distance. Zero for an extrusion.
 * @param boundary Include open boundary edges in the inset.
 * @param distance Per-region normal displacement replacing the common offset, if present.
 * @param verified Optional previous control that passed the full diagnostic checks.
 * @return Verified evaluated result and a corresponding editable control on success.
 */
std::shared_ptr<Mesh> Region(
    const Mirror&         mirror,
    Mesh&                 mesh,
    std::span<const Face> faces,
    Vector                offset,
    double                thickness,
    bool                  boundary,
    std::optional<double> distance = std::nullopt,
    const Mesh*           verified = nullptr) {
    if (faces.empty() || ((!verified || !mesh.SharesGeometryWith(*verified)) &&
                          !Doctor::Inspect(mesh).IsCleanSurface())) {
        return {};
    }
    Detail::SelectionMarks selected;
    for (auto f : faces) {
        if (!mesh.Available(f) || !selected.Insert(f.Index())) {
            return {};
        }
    }

    /*
     * A single polygon is already a connected component. Avoid allocating
     * a graph and collecting its boundary a second time.
     */
    if (distance && faces.size() == 1) {
        const auto normal = Read(LocalFaceNormal(mesh, faces.front()));
        const auto length = glm::length(normal);
        if (!(length > 0)) {
            return {};
        }
        offset = normal * (*distance / length);
        distance.reset();
    }

    /*
     * Interior edges move with the selected faces. A clipped seam behaves as
     * an interior edge even though it has only one real control polygon.
     */
    const bool                            inset = thickness > 0;
    std::unordered_map<IndexType, Corner> corners;
    corners.reserve(std::min(mesh.VerticesCount(), 4 * faces.size()));
    std::vector<Vertex>   order;
    std::vector<Halfedge> walls;
    order.reserve(std::min(mesh.VerticesCount(), 4 * faces.size()));
    walls.reserve(std::min(mesh.EdgesCount(), 4 * faces.size()));
    for (auto f : faces) {
        const Vector normal = inset ? Read(LocalFaceNormal(mesh, f)) : Vector(0);
        for (auto h : mesh.Halfedges(f)) {
            const auto u = mesh.FromVertex(h), v = mesh.ToVertex(h);
            for (auto vertex : {u, v}) {
                if (corners.try_emplace(vertex.Index()).second) {
                    order.push_back(vertex);
                }
            }
            auto&      a    = corners.at(u.Index());
            auto&      b    = corners.at(v.Index());
            const auto twin = mesh.OppositeHalfedge(h);
            const bool open = mesh.IsBoundary(twin);
            if (!open && selected.Contains(mesh.GetFace(twin).Index())) {
                continue;
            }
            const auto p = Read(mesh.GetPosition(u)), q = Read(mesh.GetPosition(v));
            if (open && (inset ? !boundary : mirror.clipping_ && Clipped(mirror, p, q))) {
                a.direction_ = q - p;
                b.direction_ = p - q;
                continue;
            }
            const auto inward = inset ? glm::normalize(glm::cross(normal, q - p)) : Vector(0);
            for (auto* corner : {&a, &b}) {
                if (corner->walls_ >= 2) {
                    return {};
                }
                (corner->walls_++ ? corner->second_ : corner->first_) = inward;
            }
            walls.push_back(h);
        }
    }
    if (walls.empty() || (distance && !RegionOffsets(mesh, faces, *distance, corners))) {
        return {};
    }
    const Detail::ScopedRecycler scope;
    auto                         work = mesh.MakeSnapshot();
    work->reserve(
        mesh.VerticesSize() + 2 * walls.size(),
        mesh.EdgesSize() + 3 * walls.size(),
        mesh.FacesSize() + walls.size());
    for (auto v : order) {
        auto&      corner = corners.at(v.Index());
        const auto p      = mesh.GetPosition(v);
        const auto step   = distance ? corner.direction_ : offset;
        const auto q      = Read(p) + (inset ? thickness * Inward(corner) : step);
        for (int i = 0; i < 3; ++i) {
            if (!(std::abs(q[i]) <= std::numeric_limits<Scalar>::max())) {
                return {};
            }
        }
        Point target(q.x, q.y, q.z);
        if (!inset) {
            target = mirror.ClipPosition(p, target);
        }
        if (!corner.walls_) {
            corner.moved_ = v;
            work->SetPosition(v, target);
        } else {
            corner.moved_ = work->AddVertex(target);
            work->CopyVertexCustomProperties(v, corner.moved_);
            corner.spoke_ = work->NewEdge(v, corner.moved_);
        }
    }

    /*
     * Keep selected face handles. Replace only the sides consumed by walls,
     * so a subsequent inset or extrusion can reuse the same selection.
     */
    std::unordered_map<IndexType, Halfedge> inner;
    inner.reserve(walls.size());
    for (auto h : walls) {
        const auto& a = corners.at(mesh.FromVertex(h).Index());
        const auto& b = corners.at(mesh.ToVertex(h).Index());
        if (!work->IsBoundary(b.spoke_) || !work->IsBoundary(work->OppositeHalfedge(a.spoke_))) {
            return {};
        }
        inner.emplace(h.Index(), Wall(mesh, *work, h, a, b));
    }
    const auto side = [&](Halfedge h) {
        const auto it = inner.find(h.Index());
        return it == inner.end() ? h : it->second;
    };
    for (auto f : faces) {
        work->SetHalfedge(f, side(mesh.GetHalfedge(f)));
        for (auto h : mesh.Halfedges(f)) {
            const auto s = side(h);
            work->SetFace(s, f);
            work->SetVertex(s, corners.at(mesh.ToVertex(h).Index()).moved_);
            work->SetVertex(
                work->OppositeHalfedge(s), corners.at(mesh.FromVertex(h).Index()).moved_);
            work->SetNextHalfedge(s, side(mesh.NextHalfedge(h)));
        }
    }
    if (!LinkBoundaries(*work) ||
        ((work->HasFaceProperty("f:normal") || work->HasVertexProperty("v:normal")) &&
         (!work->IsManifoldSurface() || !RefreshNormalCaches(*work)))) {
        return {};
    }
    auto result = mirror.Preview(*work);
    if (result) {
        mesh = *work;
    }
    return result;
}

}

/**
 * @brief Translates the selected faces as a single region on the mirror control.
 * @param cage Editable input, unchanged on refusal.
 * @param faces Selected control polygons.
 * @param offset Absolute displacement.
 * @return Evaluated mirror or null for an unsafe edit.
 */
std::shared_ptr<Mesh> Mirror::Extrude(Mesh& cage, std::span<const Face> faces, const Point& offset)
    const {
    try {
        return Region(*this, cage, faces, Read(offset), 0, false);
    } catch (const TopologyException&) {
        return {};
    }
}

/**
 * @brief Builds all component extrusions in a single transactional strip assembly.
 * @param cage Original control, unchanged on refusal.
 * @param faces Selected polygons.
 * @param distance Finite nonzero displacement along each component normal.
 * @return Checked full mesh or null on refusal.
 */
std::shared_ptr<Mesh>
Mirror::ExtrudeAlongNormals(Mesh& cage, std::span<const Face> faces, float distance) const {
    return Offset(cage, faces, distance, false, false, nullptr);
}

/**
 * @brief Insets the selected region evenly, with optional open-boundary participation.
 * @param cage Editable input, unchanged on refusal.
 * @param faces Selected control polygons.
 * @param thickness Positive distance in model space.
 * @param boundary Include open sides in the border.
 * @return Evaluated mirror or null for an unsafe edit.
 */
std::shared_ptr<Mesh>
Mirror::Inset(Mesh& cage, std::span<const Face> faces, double thickness, bool boundary) const {
    return Offset(cage, faces, thickness, true, boundary, nullptr);
}

/**
 * @brief Shares a checked starting version between ordinary and prepared region edits.
 * @param cage Control updated after full validation.
 * @param faces Selected control handles.
 * @param amount Inset thickness or signed extrusion distance.
 * @param inset True for an inset.
 * @param boundary Include open sides in the inset.
 * @param verified Previous control whose geometry was inspected, or null.
 * @return Independent display geometry or null without a commit.
 */
std::shared_ptr<Mesh> Mirror::Offset(
    Mesh&                 cage,
    std::span<const Face> faces,
    double                amount,
    bool                  inset,
    bool                  boundary,
    const Mesh*           verified) const {
    if (!std::isfinite(amount) || amount == 0 || (inset && amount < 0)) {
        return {};
    }
    try {
        return Region(
            *this,
            cage,
            faces,
            glm::dvec3(0),
            inset ? amount : 0,
            boundary,
            inset ? std::nullopt : std::optional(amount),
            verified);
    } catch (const TopologyException&) {
        return {};
    }
}

}
