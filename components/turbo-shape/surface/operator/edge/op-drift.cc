/**
 * @file op-drift.cc
 * @brief Op drift for halfedge mesh.
 */

#include "op.h"

#include "op-drift-context.h"
#include "selected-vertex.h"
#include "rail-targets.h"
#include "slide-vertex.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace XOS::TS::Surface::EdgeOps {

namespace {
using Detail::RailTargets;
using Detail::SelectedVertex;
using Detail::SlideVertex;

/**
 * @brief Two incident rails per selected vertex, indexed by the original mesh slot.
 */
using SlideGraph = std::unordered_map<IndexType, SelectedVertex>;

/**
 * @brief Slide epsilon.
 */
constexpr float kSlideEpsilon = 1.0e-7F;

/**
 * @brief Tests whether the edge editing is finite.
 * @param value Value to store or compare.
 * @return True when the input is finite.
 */
[[nodiscard]] bool IsFinite(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

/**
 * @brief Adds the neighbor.
 * @param data Underlying values or storage.
 * @param vertex Vertex handle in the active mesh.
 * @param neighbor Neighbor.
 * @param edge Edge to process.
 * @return True on success, false if the input or operation is invalid.
 */
[[nodiscard]] bool AddNeighbor(SlideGraph& data, Vertex vertex, Vertex neighbor, Edge edge) {
    SelectedVertex& selected = data[vertex.Index()];
    for (std::uint8_t index = 0U; index < selected.degree_; ++index) {
        if (selected.edges_[index] == edge) {
            return true;
        }
    }
    if (selected.degree_ >= selected.neighbors_.size()) {
        return false;
    }
    selected.neighbors_[selected.degree_] = neighbor;
    selected.edges_[selected.degree_]     = edge;
    ++selected.degree_;
    return true;
}

/**
 * @brief Finds the component start.
 * @param graph Graph.
 * @param seed Seed.
 * @param edgeCount Edge count.
 * @return Handle of the requested vertex.
 */
[[nodiscard]] Vertex
FindComponentStart(const SlideGraph& graph, Vertex seed, std::size_t edgeCount) {
    if (graph.at(seed.Index()).degree_ == 1U) {
        return seed;
    }
    Vertex previous;
    Vertex current = seed;
    for (std::size_t step = 0U; step <= edgeCount; ++step) {
        const SelectedVertex& selected = graph.at(current.Index());
        const Vertex          next =
            selected.neighbors_[0] != previous ? selected.neighbors_[0] : selected.neighbors_[1];
        previous = current;
        current  = next;
        if (graph.at(current.Index()).degree_ == 1U) {
            return current;
        }
        if (current == seed) {
            return seed;
        }
    }

    return Vertex();
}

/**
 * @brief Builds the rail targets.
 * @param mesh Surface mesh borrowed for the operation.
 * @param halfedge Directed halfedge in the active mesh.
 * @param result Destination for the result.
 * @return True on success, false if the input or operation is invalid.
 */
[[nodiscard]] bool BuildRailTargets(const Mesh* mesh, Halfedge halfedge, RailTargets* result) {
    if (mesh == nullptr || result == nullptr || !mesh->IsValid(halfedge) ||
        mesh->IsBoundary(halfedge)) {
        return false;
    }
    const Halfedge opposite = mesh->OppositeHalfedge(halfedge);
    if (mesh->IsBoundary(opposite)) {
        return false;
    }

    result->start_[0] = ToGLM(mesh->GetPosition(mesh->FromVertex(mesh->PrevHalfedge(halfedge))));
    result->end_[0]   = ToGLM(mesh->GetPosition(mesh->ToVertex(mesh->NextHalfedge(halfedge))));
    result->start_[1] = ToGLM(mesh->GetPosition(mesh->ToVertex(mesh->NextHalfedge(opposite))));
    result->end_[1]   = ToGLM(mesh->GetPosition(mesh->FromVertex(mesh->PrevHalfedge(opposite))));
    return IsFinite(result->start_[0]) && IsFinite(result->end_[0]) &&
           IsFinite(result->start_[1]) && IsFinite(result->end_[1]);
}

/**
 * @brief Tests inside destination cone for the supplied edge editing data.
 * @param origin Origin in model coordinates.
 * @param first First element or initial index.
 * @param second Second element or index.
 * @param candidate Candidate.
 * @return True if the requested operation succeeds.
 */
[[nodiscard]] bool InsideDestinationCone(
    const glm::vec3& origin,
    const glm::vec3& first,
    const glm::vec3& second,
    const glm::vec3& candidate) {
    const glm::vec3 firstDelta   = first - origin;
    const glm::vec3 secondDelta  = second - origin;
    const float     firstLength  = glm::length(firstDelta);
    const float     secondLength = glm::length(secondDelta);
    if (firstLength <= kSlideEpsilon || secondLength <= kSlideEpsilon) {
        return false;
    }
    const glm::vec3 firstDirection  = firstDelta / firstLength;
    const glm::vec3 secondDirection = secondDelta / secondLength;
    const float     alignment       = glm::dot(firstDirection, secondDirection);
    const float     denominator     = 1.0F - alignment * alignment;
    if (denominator <= kSlideEpsilon) {
        return false;
    }
    const glm::vec3 delta        = candidate - origin;
    const float     firstDot     = glm::dot(delta, firstDirection);
    const float     secondDot    = glm::dot(delta, secondDirection);
    const float     firstWeight  = (firstDot - alignment * secondDot) / denominator;
    const float     secondWeight = (secondDot - alignment * firstDot) / denominator;
    return firstWeight >= -kSlideEpsilon && secondWeight >= -kSlideEpsilon;
}

/**
 * @brief Resolves the corner target.
 * @param previous Previous.
 * @param next Next.
 * @param side Side.
 * @param origin Origin in model coordinates.
 * @return Resolve corner target.
 */
[[nodiscard]] glm::vec3 ResolveCornerTarget(
    const RailTargets& previous,
    const RailTargets& next,
    std::size_t        side,
    const glm::vec3&   origin) {
    const glm::vec3& incoming = previous.end_[side];
    const glm::vec3& outgoing = next.start_[side];
    if (glm::dot(incoming - outgoing, incoming - outgoing) <= kSlideEpsilon * kSlideEpsilon) {
        return (incoming + outgoing) * 0.5F;
    }

    const glm::vec3 previousDirection = previous.end_[side] - previous.start_[side];
    const glm::vec3 nextDirection     = next.end_[side] - next.start_[side];
    const glm::vec3 between           = previous.start_[side] - next.start_[side];
    const float     a                 = glm::dot(previousDirection, previousDirection);
    const float     b                 = glm::dot(previousDirection, nextDirection);
    const float     c                 = glm::dot(nextDirection, nextDirection);
    const float     d                 = glm::dot(previousDirection, between);
    const float     e                 = glm::dot(nextDirection, between);
    const float     denominator       = a * c - b * b;
    if (a > kSlideEpsilon && c > kSlideEpsilon && std::abs(denominator) > kSlideEpsilon * a * c) {
        const float     previousFactor = (b * e - c * d) / denominator;
        const float     nextFactor     = (a * e - b * d) / denominator;
        const glm::vec3 first          = previous.start_[side] + previousFactor * previousDirection;
        const glm::vec3 second         = next.start_[side] + nextFactor * nextDirection;
        const glm::vec3 candidate      = (first + second) * 0.5F;
        if (IsFinite(candidate) && InsideDestinationCone(origin, incoming, outgoing, candidate)) {
            return candidate;
        }
    }

    return (incoming + outgoing) * 0.5F;
}

/**
 * @brief Appends the component slides.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertices Vertex data in traversal order.
 * @param halfedges Halfedges.
 * @param closed Flag controlling closed.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
[[nodiscard]] bool AppendComponentSlides(
    const Mesh*               mesh,
    std::span<const Vertex>   vertices,
    std::span<const Halfedge> halfedges,
    bool                      closed,
    std::vector<SlideVertex>* result) {
    if (mesh == nullptr || result == nullptr || vertices.size() < 2U ||
        halfedges.size() != vertices.size() - (closed ? 0U : 1U)) {
        return false;
    }
    std::vector<RailTargets> rails(halfedges.size());
    for (std::size_t index = 0U; index < halfedges.size(); ++index) {
        if (!BuildRailTargets(mesh, halfedges[index], &rails[index])) {
            return false;
        }
    }

    result->reserve(result->size() + vertices.size());
    for (std::size_t index = 0U; index < vertices.size(); ++index) {
        const bool        hasPrevious   = closed || index > 0U;
        const bool        hasNext       = closed || index < halfedges.size();
        const std::size_t previousIndex = index == 0U ? rails.size() - 1U : index - 1U;
        const std::size_t nextIndex     = index == rails.size() ? 0U : index;
        SlideVertex       slide;
        slide.vertex_     = vertices[index];
        slide.start_      = ToGLM(mesh->GetPosition(slide.vertex_));
        const auto target = [&](std::size_t side) {
            if (hasPrevious && hasNext) {
                return ResolveCornerTarget(
                    rails[previousIndex], rails[nextIndex], side, slide.start_);
            }

            return hasPrevious ? rails[previousIndex].end_[side] : rails[nextIndex].start_[side];
        };
        slide.side_0_ = target(0U) - slide.start_;
        slide.side_1_ = target(1U) - slide.start_;
        if (!IsFinite(slide.start_) || !IsFinite(slide.side_0_) || !IsFinite(slide.side_1_) ||
            glm::dot(slide.side_0_, slide.side_0_) <= kSlideEpsilon * kSlideEpsilon ||
            glm::dot(slide.side_1_, slide.side_1_) <= kSlideEpsilon * kSlideEpsilon) {
            return false;
        }
        result->push_back(slide);
    }

    return true;
}

}

/**
 * @brief Applies the drift operation to the current selection.
 * @param halfedge Directed halfedge in the active mesh.
 * @param context Shared operation drift context handle.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool OP::Drift(const Halfedge halfedge, std::shared_ptr<OPDriftContext> context, float offset) {
    return Drift(&halfedge, 1U, std::move(context), offset);
}

/**
 * @brief Applies the drift operation to the current selection.
 * @param halfedges Halfedges.
 * @param count Number of entries to process.
 * @param context Shared operation drift context handle.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool OP::Drift(
    const Halfedge*                 halfedges,
    size_t                          count,
    std::shared_ptr<OPDriftContext> context,
    float                           offset) {
    if (!mesh_ || halfedges == nullptr || count == 0U || !std::isfinite(offset) || offset < -1.0F ||
        offset > 1.0F || (XOS::TS::Base::IsZero(offset) && !context) ||
        (context && context->related_mesh_.get() != mesh_.get())) {
        return false;
    }

    std::vector<SlideVertex> slides;
    if (count == 1) {
        const auto h = halfedges[0];
        if (!mesh_->Available(h) || mesh_->IsBoundary(mesh_->GetEdge(h))) {
            return false;
        }
        const auto       edge = mesh_->GetEdge(h);
        const std::array vertices{mesh_->GetVertex(edge, 0), mesh_->GetVertex(edge, 1)};
        const std::array sides{mesh_->FindHalfedge(vertices[0], vertices[1])};
        if (!AppendComponentSlides(mesh_.get(), vertices, sides, false, &slides)) {
            return false;
        }
    } else {
        /*
         * The unvisited edges are also the deduplication set. Reuse both
         * ordered scratch ranges between separate selected components.
         */
        std::unordered_set<IndexType> pending;
        SlideGraph                    graph;
        pending.reserve(count);
        graph.reserve(2 * count);
        std::vector<Edge> selectedEdges;
        selectedEdges.reserve(count);
        for (std::size_t index = 0U; index < count; ++index) {
            const Halfedge halfedge = halfedges[index];
            if (!mesh_->IsValid(halfedge) || mesh_->IsDeleted(halfedge)) {
                return false;
            }
            const Edge edge = mesh_->GetEdge(halfedge);
            if (!mesh_->IsValid(edge) || mesh_->IsDeleted(edge) || mesh_->IsBoundary(edge)) {
                return false;
            }
            if (!pending.insert(edge.Index()).second) {
                continue;
            }
            const Vertex first  = mesh_->GetVertex(edge, 0U);
            const Vertex second = mesh_->GetVertex(edge, 1U);
            if (!AddNeighbor(graph, first, second, edge) ||
                !AddNeighbor(graph, second, first, edge)) {
                return false;
            }
            selectedEdges.push_back(edge);
        }
        if (selectedEdges.empty()) {
            return false;
        }

        std::vector<Vertex>   vertices;
        std::vector<Halfedge> orientedHalfedges;
        slides.reserve(selectedEdges.size() + 1U);
        for (const Edge seedEdge : selectedEdges) {
            if (!pending.contains(seedEdge.Index())) {
                continue;
            }
            const Vertex start =
                FindComponentStart(graph, mesh_->GetVertex(seedEdge, 0U), selectedEdges.size());
            if (!start.IsValid()) {
                return false;
            }

            vertices.clear();
            orientedHalfedges.clear();
            Vertex previous;
            Vertex current = start;
            bool   closed  = false;
            for (std::size_t step = 0U; step <= selectedEdges.size(); ++step) {
                vertices.push_back(current);
                const SelectedVertex& selected = graph.at(current.Index());
                Edge                  nextEdge;
                Vertex                nextVertex;
                for (std::uint8_t slot = 0U; slot < selected.degree_; ++slot) {
                    if (selected.neighbors_[slot] != previous &&
                        pending.contains(selected.edges_[slot].Index())) {
                        nextEdge   = selected.edges_[slot];
                        nextVertex = selected.neighbors_[slot];
                        break;
                    }
                }
                if (!nextEdge.IsValid()) {
                    break;
                }
                const Halfedge oriented = mesh_->FindHalfedge(current, nextVertex);
                if (!oriented.IsValid() || mesh_->GetEdge(oriented) != nextEdge) {
                    return false;
                }
                pending.erase(nextEdge.Index());
                orientedHalfedges.push_back(oriented);
                previous = current;
                current  = nextVertex;
                if (current == start) {
                    closed = true;
                    break;
                }
                if (graph.at(current.Index()).degree_ == 1U) {
                    vertices.push_back(current);
                    break;
                }
            }
            if (!AppendComponentSlides(mesh_.get(), vertices, orientedHalfedges, closed, &slides)) {
                return false;
            }
        }
    }

    /*
     * A one-shot slide already has its complete endpoint list. Only an
     * interactive session needs the starting state for later absolute drags.
     */
    if (!context && !mesh_->HasVertexProperty("v:normal") && !mesh_->HasFaceProperty("f:normal")) {
        const float factor = std::abs(offset);
        for (const auto& slide : slides) {
            const auto p = slide.start_ + factor * (offset < 0 ? slide.side_0_ : slide.side_1_);
            mesh_->SetPosition(slide.vertex_, Point(p.x, p.y, p.z));
        }
        return true;
    }

    OPDriftContext pending(mesh_);
    pending.vs_.reserve(slides.size());
    for (const auto& slide : slides) {
        pending.vs_.push_back({slide.vertex_, slide.start_, slide.side_0_, slide.side_1_});
    }
    if (!pending.normals_.Bind(*mesh_, pending.vs_)) {
        return false;
    }
    pending.Apply(offset);
    if (context) {
        context->vs_             = std::move(pending.vs_);
        context->normals_        = std::move(pending.normals_);
        context->percent_offset_ = offset;
    }
    return true;
}

}
