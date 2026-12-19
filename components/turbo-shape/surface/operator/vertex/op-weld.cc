/**
 * @file op-weld.cc
 * @brief Op weld for halfedge mesh.
 */

#include "op.h"

#include "loop-hash.h"
#include "weld-face.h"
#include "convert/soup.h"
#include "soup/soup.h"
#include "surface/remap-properties.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace XOS::TS::Surface::VertexOps {

namespace {
using Detail::LoopHash;
using Detail::WeldFace;

/**
 * @brief Applies the canonical loop operation to the current selection.
 * @param vertices Vertex data in traversal order.
 * @return Canonical loop.
 */
std::vector<IndexType> CanonicalLoop(std::span<const Vertex> vertices) {
    const size_t count = vertices.size();
    size_t       start = 0U;
    for (size_t index = 1U; index < count; ++index) {
        if (vertices[index].Index() < vertices[start].Index()) {
            start = index;
        }
    }
    const bool forward =
        vertices[(start + 1U) % count].Index() < vertices[(start + count - 1U) % count].Index();
    std::vector<IndexType> result;
    result.reserve(count);
    for (size_t offset = 0U; offset < count; ++offset) {
        result.push_back(vertices[(start + (forward ? offset : count - offset)) % count].Index());
    }

    return result;
}

/**
 * @brief Packs the two endpoint indices into one undirected edge identifier.
 * @param first First element or initial index.
 * @param second Second element or index.
 * @return Edge key.
 */
uint64_t EdgeKey(IndexType first, IndexType second) noexcept {
    return (uint64_t(std::min(first, second)) << 32U) | std::max(first, second);
}

}

/**
 * @brief Rebuilds the welded mesh with one connected fan at each contracted vertex.
 * @param targets One canonical target per source vertex slot.
 * @param replacements Receives the rebuilt vertex mapping only on success.
 * @return Shared ownership of the valid result, or null on rejection.
 */
std::shared_ptr<Mesh> OP::Weld(std::span<const Vertex> targets, std::vector<Vertex>* replacements) {
    try {
        if (!mesh_ || !replacements || targets.size() != mesh_->VerticesSize()) {
            return {};
        }
        const Surface::Detail::ScopedRecycler scope;
        std::vector<Vertex>                   mapped(targets.size());
        std::vector<size_t>                   vertexSources;
        std::vector<uint8_t>                  touchedRoots(targets.size(), 0U);
        for (const Vertex vertex : mesh_->Vertices()) {
            const Vertex target = targets[vertex.Index()];
            if (!mesh_->Available(target) || targets[target.Index()] != target) {
                return {};
            }
            if (target == vertex) {
                mapped[vertex.Index()] = Vertex(static_cast<IndexType>(vertexSources.size()));
                vertexSources.push_back(vertex.Index());
            } else {
                touchedRoots[target.Index()] = 1U;
            }
        }
        if (vertexSources.empty()) {
            return {};
        }

        for (const Vertex vertex : mesh_->Vertices()) {
            mapped[vertex.Index()] = mapped[targets[vertex.Index()].Index()];
        }

        std::vector<WeldFace>                                        faces;
        std::unordered_map<std::vector<IndexType>, size_t, LoopHash> faceKeys;
        faceKeys.reserve(mesh_->FacesCount());
        std::vector<IndexType> stamps(targets.size(), std::numeric_limits<IndexType>::max());
        std::vector<uint8_t>   touched(vertexSources.size(), 0U);
        size_t                 cornersCount = 0U;
        for (const Face sourceFace : mesh_->Faces()) {
            WeldFace face;
            face.source_ = sourceFace;
            for (const Halfedge halfedge : mesh_->Halfedges(sourceFace)) {
                const Vertex source = mesh_->ToVertex(halfedge);
                const Vertex target = targets[source.Index()];
                face.touched_       = face.touched_ || touchedRoots[target.Index()] != 0U;
                if (!face.vertices_.empty() && face.vertices_.back() == target) {
                    if (source == target) {
                        face.corners_.back() = halfedge;
                    }
                    continue;
                }
                face.vertices_.push_back(target);
                face.corners_.push_back(halfedge);
            }
            if (face.vertices_.size() > 1U && face.vertices_.front() == face.vertices_.back()) {
                if (mesh_->ToVertex(face.corners_.back()) == face.vertices_.front()) {
                    face.corners_.front() = face.corners_.back();
                }
                face.vertices_.pop_back();
                face.corners_.pop_back();
            }
            if (face.touched_) {
                for (const Vertex source : mesh_->Vertices(sourceFace)) {
                    touched[mapped[source.Index()].Index()] = 1U;
                }
            }
            if (face.vertices_.size() < 3U) {
                continue;
            }

            for (const Vertex vertex : face.vertices_) {
                if (stamps[vertex.Index()] == sourceFace.Index()) {
                    return {};
                }
                stamps[vertex.Index()] = sourceFace.Index();
            }
            auto       key      = CanonicalLoop(face.vertices_);
            const auto previous = faceKeys.find(key);
            if (previous != faceKeys.end() && (face.touched_ || faces[previous->second].touched_)) {
                continue;
            }
            faceKeys.emplace(std::move(key), faces.size());
            cornersCount += face.vertices_.size();
            faces.push_back(std::move(face));
        }

        for (size_t index = 0U; index < vertexSources.size(); ++index) {
            touched[index] = touched[index] || touchedRoots[vertexSources[index]] != 0U;
        }

        std::unordered_set<uint64_t> surfaceEdges;
        for (const auto& face : faces) {
            for (size_t index = 0U; index < face.vertices_.size(); ++index) {
                surfaceEdges.insert(EdgeKey(
                    mapped[face.vertices_[index].Index()].Index(),
                    mapped[face.vertices_[(index + 1U) % face.vertices_.size()].Index()].Index()));
            }
        }
        std::unordered_map<uint64_t, Edge> edgeSources;
        edgeSources.reserve(mesh_->EdgesCount());
        bool hadBoundary = false;
        for (const Edge edge : mesh_->Edges()) {
            hadBoundary |= mesh_->IsBoundary(edge);
            const Vertex first  = mapped[mesh_->GetVertex(edge, 0U).Index()];
            const Vertex second = mapped[mesh_->GetVertex(edge, 1U).Index()];
            if (first == second) {
                continue;
            }
            const uint64_t key = EdgeKey(first.Index(), second.Index());
            if (!edgeSources.emplace(key, edge).second) {
                continue;
            }
            if (!surfaceEdges.contains(key)) {
                return {};
            }
        }

        auto soup = std::make_shared<XOS::TS::Soup>(
            vertexSources.size(), 0U, 0U, 0U, 0U, cornersCount, 0U, faces.size(), 0U, 0U);
        for (size_t index = 0U; index < vertexSources.size(); ++index) {
            const auto& point =
                mesh_->GetPosition(Vertex(static_cast<IndexType>(vertexSources[index])));
            if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])) {
                return {};
            }
            soup->Vertices()[index] = glm::vec3(point[0], point[1], point[2]);
        }
        size_t corner = 0U;
        for (size_t index = 0U; index < faces.size(); ++index) {
            soup->FacesVerticesCount()[index] =
                static_cast<uint32_t>(faces[index].vertices_.size());
            for (const Vertex vertex : faces[index].vertices_) {
                soup->FacesIndices()[corner++] = mapped[vertex.Index()].Index();
            }
        }

        auto rebuilt = XOS::TS::Convert::SoupConversion::ToMesh(soup.get());
        if (!rebuilt || rebuilt->VerticesCount() != vertexSources.size() ||
            rebuilt->FacesCount() != faces.size() || rebuilt->EdgesCount() != edgeSources.size()) {
            return {};
        }

        std::vector<size_t> incidents(vertexSources.size(), 0U);
        std::vector<size_t> surfaceBoundaries(vertexSources.size(), 0U);
        std::vector<size_t> edgeSlots(rebuilt->EdgesSize());
        std::vector<size_t> halfedgeSlots(rebuilt->HalfedgesSize());
        for (const Edge edge : rebuilt->Edges()) {
            const Halfedge firstHalf  = rebuilt->GetHalfedge(edge, 0U);
            const Halfedge secondHalf = rebuilt->OppositeHalfedge(firstHalf);
            const Vertex   first      = rebuilt->FromVertex(firstHalf);
            const Vertex   second     = rebuilt->ToVertex(firstHalf);
            ++incidents[first.Index()];
            ++incidents[second.Index()];
            const bool firstFace  = rebuilt->GetFace(firstHalf).IsValid();
            const bool secondFace = rebuilt->GetFace(secondHalf).IsValid();
            if ((!firstFace && !secondFace) || (!hadBoundary && firstFace != secondFace)) {
                return {};
            }
            if (firstFace != secondFace) {
                ++surfaceBoundaries[first.Index()];
                ++surfaceBoundaries[second.Index()];
            }
            const auto original = edgeSources.find(EdgeKey(first.Index(), second.Index()));
            if (original == edgeSources.end()) {
                return {};
            }
            edgeSlots[edge.Index()] = original->second.Index();
            Halfedge sourceHalf     = mesh_->GetHalfedge(original->second, 0U);
            if (mapped[mesh_->FromVertex(sourceHalf).Index()] != first) {
                sourceHalf = mesh_->OppositeHalfedge(sourceHalf);
            }
            halfedgeSlots[firstHalf.Index()]  = sourceHalf.Index();
            halfedgeSlots[secondHalf.Index()] = mesh_->OppositeHalfedge(sourceHalf).Index();
        }

        for (const Vertex vertex : rebuilt->Vertices()) {
            if (touched[vertex.Index()] != 0U &&
                ((surfaceBoundaries[vertex.Index()] != 0U &&
                  surfaceBoundaries[vertex.Index()] != 2U) ||
                 rebuilt->Valence(vertex) != incidents[vertex.Index()])) {
                return {};
            }
        }
        std::vector<size_t> faceSlots(rebuilt->FacesSize());
        size_t              faceIndex = 0U;
        for (const Face face : rebuilt->Faces()) {
            const auto& original    = faces[faceIndex++];
            faceSlots[face.Index()] = original.source_.Index();
            for (size_t index = 0U; index < original.vertices_.size(); ++index) {
                const Halfedge halfedge =
                    rebuilt->FindHalfedgePointTo(face, mapped[original.vertices_[index].Index()]);
                if (!rebuilt->Available(halfedge)) {
                    return {};
                }
                halfedgeSlots[halfedge.Index()] = original.corners_[index].Index();
            }
        }

        if (!rebuilt->FacesCount()) {
            return {};
        }
        Surface::Detail::RemapProperties(mesh_->vprops_, &rebuilt->vprops_, vertexSources);
        Surface::Detail::RemapProperties(mesh_->eprops_, &rebuilt->eprops_, edgeSlots);
        Surface::Detail::RemapProperties(mesh_->hprops_, &rebuilt->hprops_, halfedgeSlots);
        Surface::Detail::RemapProperties(mesh_->fprops_, &rebuilt->fprops_, faceSlots);
        *replacements = std::move(mapped);
        mesh_         = std::move(rebuilt);
        return mesh_;
    } catch (...) {
        return {};
    }
}

}
