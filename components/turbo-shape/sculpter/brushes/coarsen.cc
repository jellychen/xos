/**
 * @file coarsen.cc
 * @brief Reduce oversampled interior patches without modifying protected charts or rims.
 */
#include "operations.h"
#include "surface/mesh.h"

#include <cmath>
#include <unordered_set>

namespace XOS::TS::Sculpter::Detail {
namespace {
using namespace Surface;

/**
 * @brief Keep a dead band between subdivision and simplification.
 * @param brush Frozen stroke settings.
 * @return Maximum length allowed for a contraction.
 */
double Limit(const Brush& brush) noexcept {
    const double size = brush.detail_ > 0 ? brush.detail_ : .25 * brush.radius_;
    return size * (brush.tool_ == Tool::DENSITY ? .55 : .25);
}

/**
 * @brief Reject a contraction that flattens or reverses any surviving incident polygon.
 * @param mesh Current candidate with stable indices.
 * @param from Vertex being removed.
 * @param to Retained endpoint.
 * @return True when every local area vector keeps its orientation.
 */
bool KeepsOrientation(const Mesh& mesh, Vertex from, Vertex to) {
    const auto origin = Position(mesh, to);
    for (const auto face : mesh.Faces(from)) {
        glm::dvec3 before(0.), after(0.);
        size_t     count    = 0;
        bool       adjacent = false;
        for (const auto side : mesh.Halfedges(face)) {
            const auto a = mesh.FromVertex(side), b = mesh.ToVertex(side);
            adjacent |= a == to;
            ++count;
            const auto area = glm::cross(Position(mesh, a) - origin, Position(mesh, b) - origin);
            before += area;
            if (a != from && b != from) {
                after += area;
            }
        }
        if (count == 3 && adjacent) {
            continue;
        }
        if (!(glm::dot(before, after) > 1.e-8 * glm::dot(before, before))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Protect seams, open edges and discontinuities in labels or channels.
 * @param mesh Uncompacted stroke candidate.
 * @param h Proposed directed collapse.
 * @return True when the retained vertex can represent both endpoints.
 */
bool Continuous(const Mesh& mesh, Halfedge h) {
    const auto a = mesh.FromVertex(h), b = mesh.ToVertex(h);
    if (mesh.IsBoundary(a) || mesh.IsBoundary(b)) {
        return false;
    }
    const auto color = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto mask  = mesh.GetVertexProperty<float>("v:sculpt:mask");
    if ((color && color[a] != color[b]) || (mask && mask[a] != mask[b])) {
        return false;
    }
    if (const auto groups = mesh.GetFaceProperty<int>("f:sculpt:set")) {
        const auto label = groups[mesh.GetFace(h)];
        for (auto v : {a, b}) {
            for (auto f : mesh.Faces(v)) {
                if (groups[f] != label) {
                    return false;
                }
            }
        }
    }
    return true;
}
}

/**
 * @brief Gather a bounded set of short edges under a single non-mirrored tip.
 * @param source Live candidate before slot compaction.
 * @param footprint Current mask, surface reachability and brush settings.
 * @param edges Ordered union across the stroke.
 */
void ShortEdges(const Mesh& source, const Footprint& footprint, std::set<Edge>& edges) {
    /*
     * Never pair asymmetric contractions by handle order. Mirrored brushes
     * retain the existing symmetric subdivision path. Preserve UV seams.
     */
    const auto& brush = footprint.brush_;
    if (footprint.count_ != 1 || source.HasHalfedgeProperty("h:topo:uv") ||
        source.HasVertexProperty("v:topo:uv")) {
        return;
    }
    const auto   mask  = source.GetVertexProperty<float>("v:sculpt:mask");
    const double limit = Limit(brush);
    for (const auto& [a, bits] : footprint.candidates_) {
        if (!(bits & 1) || source.IsBoundary(a) || footprint.Freedom(mask ? mask[a] : 0.) <= 0) {
            continue;
        }
        const auto p = Position(source, a);
        if (footprint.Weight(p, 0) <= 0) {
            continue;
        }
        for (auto side : source.Halfedges(a)) {
            const auto b = source.ToVertex(side);
            if (a.Index() >= b.Index() || source.IsBoundary(b)) {
                continue;
            }
            const auto q = Position(source, b);
            if (glm::distance(p, q) >= limit || footprint.Weight(q, 0) <= 0) {
                continue;
            }
            if (brush.front_faces_only_) {
                const auto r = Position(source, source.ToVertex(source.NextHalfedge(side)));
                if (glm::dot(glm::cross(q - p, r - p), footprint.view_) <= 0) {
                    continue;
                }
            }
            edges.insert(source.GetEdge(side));
        }
    }
}

/**
 * @brief Recheck each collapse after earlier edits, then compact and validate.
 * @param source Unchanged input with stable candidate ids.
 * @param origin Original, unrefined displacement reference.
 * @param brush Frozen target edge size.
 * @param edges Candidate edges in deterministic order.
 * @return Detached compacted version, or null when rejected or unchanged.
 */
std::shared_ptr<Mesh>
Coarsen(const Mesh& source, const Mesh& origin, const Brush& brush, const std::set<Edge>& edges) {
    auto target = source.MakeSnapshot();
    if (!target->HasVertexProperty("v:sculpt:base") &&
        !target->AddPositionReference("v:sculpt:base", origin)) {
        return {};
    }
    std::unordered_set<IndexType> blocked;
    const double                  limit = Limit(brush);
    for (const auto edge : edges) {
        if (target->IsDeleted(edge)) {
            continue;
        }
        const auto h = target->GetHalfedge(edge, 0);
        const auto a = target->FromVertex(h), b = target->ToVertex(h);
        if (blocked.contains(a.Index()) || blocked.contains(b.Index()) ||
            glm::distance(Position(*target, a), Position(*target, b)) >= limit ||
            !Continuous(*target, h) || !target->IsCollapseOk(h) ||
            !KeepsOrientation(*target, a, b)) {
            continue;
        }
        for (auto v : {a, b}) {
            for (auto n : target->Vertices(v)) {
                blocked.insert(n.Index());
            }
        }
        target->Collapse(h);
    }
    if (target->VerticesCount() >= source.VerticesCount()) {
        return {};
    }
    target->GarbageCollection();
    return target->IsManifoldSurface() ? target : nullptr;
}

}
