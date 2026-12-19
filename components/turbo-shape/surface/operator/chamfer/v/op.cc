/**
 * @file op.cc
 * @brief Op for halfedge mesh.
 */

#include "op.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this chamfer editing operation.
 * @param mesh Shared mesh handle passed by reference.
 * @throws std::invalid_argument operation mesh is invalid.
 */
OP::OP(std::shared_ptr<Mesh>& mesh) {
    if (!mesh) {
        throw std::invalid_argument("OP mesh is invalid");
    }
    mesh_ = mesh;
}

/**
 * @brief Tests whether the operation is selected.
 * @param vertex Vertex handle in the active mesh.
 * @return True when the input is selected.
 */
bool OP::IsSelected(const Vertex& vertex) const {
    assert(mesh_);
    if (!mesh_->Available(vertex)) {
        return false;
    }

    return vertices_bitset_.Get(vertex.Index());
}

/**
 * @brief Checks for selected vertices.
 * @return True if selected vertices is available.
 */
bool OP::HasSelectedVertices() const {
    return !selected_vertices_.empty();
}

/**
 * @brief Adds the selected vertex.
 * @param vertex Vertex handle in the active mesh.
 */
void OP::AddSelectedVertex(const Vertex& vertex) {
    assert(mesh_);
    if (!mesh_->Available(vertex)) {
        return;
    }
    if (context_ || mesh_->IsIsolated(vertex)) {
        return;
    }

    if (vertices_bitset_.Get(vertex.Index())) {
        return;
    }
    vertices_bitset_.Set(vertex.Index(), true);
    selected_vertices_.emplace_back(vertex);
}

/**
 * @brief Discards the current contents.
 */
void OP::Clear() {
    selected_vertices_.clear();
    vertices_bitset_.Reset(false);
    new_insert_faces_.clear();
    new_insert_edges_.clear();
    cache_inserted_vertices_.clear();
    cache_inserted_edges_.clear();
    context_ = nullptr;
}

/**
 * @brief Creates a bevel along the selected geometry.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool OP::Bevel(float offset) {
    if (!std::isfinite(offset) || offset <= 0 || selected_vertices_.empty()) {
        return false;
    }
    if (context_) {
        return context_->SetOffset(offset);
    }

    /*
     * An edge shared by two selected corners consumes the offset twice. Test
     * the entire selection before allocating any topology or changing positions.
     */
    float  limit = std::numeric_limits<float>::infinity();
    size_t total = 0, largest = 0;
    for (const auto vertex : selected_vertices_) {
        if (!mesh_->Available(vertex)) {
            return false;
        }
        size_t degree   = 0;
        bool   boundary = false;
        for (const auto side : mesh_->Halfedges(vertex)) {
            if (++degree > mesh_->HalfedgesSize() || (boundary && mesh_->IsBoundary(side))) {
                return false;
            }
            boundary |= mesh_->IsBoundary(side);
            const auto  other  = mesh_->ToVertex(side);
            const float length = glm::length(ToGLM(mesh_->HalfedgeDir(side)));
            const float travel = IsSelected(other) ? length * 0.5f : length;
            if (!std::isfinite(travel) || offset >= travel) {
                return false;
            }
            limit = std::min(limit, travel);
        }
        if (degree < 2) {
            return false;
        }
        largest = std::max(largest, degree);
        total += degree;
    }

    /*
     * The selected corners and their travel limits are fixed. Splitting a
     * corner preserves the handles and valences of all its neighbours.
     */
    cache_inserted_vertices_.reserve(largest);
    cache_inserted_edges_.reserve(largest);
    new_insert_edges_.reserve(total);
    new_insert_faces_.reserve(selected_vertices_.size());
    context_ = std::make_shared<OPBevelContext>(mesh_);
    context_->vs_.reserve(total);
    context_->offset_ = offset;
    context_->limit_  = limit;
    for (const auto vertex : selected_vertices_) {
        cache_inserted_vertices_.clear();
        cache_inserted_edges_.clear();
        if (!BevelVertex(vertex, offset)) {
            return false;
        }
    }
    cache_inserted_vertices_.clear();
    cache_inserted_edges_.clear();
    return true;
}

/**
 * @brief Retrieves the context.
 * @return Shared ownership of the resulting operation bevel context.
 */
std::shared_ptr<OPBevelContext> OP::GetContext() const {
    return context_;
}

/**
 * @brief Retrieves the inserted faces of the chamfer editing operation.
 * @return Borrowed inserted faces reference, valid while the underlying storage is unchanged.
 */
const std::vector<Face>& OP::InsertedFaces() const {
    return new_insert_faces_;
}

/**
 * @brief Applies the bevel vertex operation to the current selection.
 * @param vertex Vertex handle in the active mesh.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 * @throws std::runtime_error Edges count error.
 */
bool OP::BevelVertex(const Vertex& vertex, float offset) {
    assert(mesh_);
    assert(context_);
    if (!mesh_->Available(vertex)) {
        return false;
    }

    size_t edgesCount = 0;
    for (const auto& h : mesh_->Halfedges(vertex)) {
        edgesCount++;
    }

    if (edgesCount < 2) {
        throw std::runtime_error("edges count error");
    }

    if (2 == edgesCount) {
        /*
         * Outgoing halfedge.
         */
        auto h0 = mesh_->GetHalfedge(vertex);
        auto f0 = mesh_->GetFace(h0);

        /*
         * Incoming halfedge.
         */
        auto h1         = mesh_->PrevHalfedge(h0);
        auto h0Opposite = mesh_->OppositeHalfedge(h0);
        auto f1         = mesh_->GetFace(h0Opposite);
        auto h1Opposite = mesh_->OppositeHalfedge(h1);

        auto v0  = vertex;
        auto v1  = mesh_->NewVertex();
        auto eh0 = mesh_->NewEdge();
        auto eh1 = mesh_->OppositeHalfedge(eh0);

        new_insert_edges_.emplace_back(eh0);

        mesh_->SetPosition(v1, mesh_->GetPosition(v0));

        mesh_->SetHalfedge(v0, eh1);
        mesh_->SetHalfedge(v1, h1Opposite);

        /*
         * H0.
         */
        mesh_->SetVertex(h1, v1);
        mesh_->SetNext(h1, eh0);

        /*
         * H0.
         */
        mesh_->SetPrev(h0, eh0);

        /*
         * Eh0.
         */
        mesh_->SetVertex(eh0, v0);
        mesh_->SetNext(eh0, h0);
        mesh_->SetPrev(eh0, h1);
        mesh_->SetFace(eh0, f0);

        /*
         * Eh1.
         */
        mesh_->SetVertex(eh1, v1);
        mesh_->SetNext(eh1, h1Opposite);
        mesh_->SetPrev(eh1, h0Opposite);
        mesh_->SetFace(eh1, f1);

        mesh_->VertexAdjustOutgoingHalfedge(v0);
        mesh_->VertexAdjustOutgoingHalfedge(v1);

        /*
         * V0.
         */
        {
            auto p = ToGLM(mesh_->GetPosition(v0));

            auto dir = glm::normalize(ToGLM(mesh_->HalfedgeDir(h0)));

            auto position = p + dir * offset;
            mesh_->SetPosition(v0, Point{position.x, position.y, position.z});

            OPBevelContext::V v;
            v.vertex_ = v0;
            v.start_  = p;
            v.dir_    = dir;
            context_->vs_.emplace_back(v);
        }

        /*
         * V1.
         */
        {
            auto p = ToGLM(mesh_->GetPosition(v1));

            auto dir = glm::normalize(ToGLM(mesh_->HalfedgeDir(h1Opposite)));

            auto position = p + dir * offset;
            mesh_->SetPosition(v1, Point{position.x, position.y, position.z});

            OPBevelContext::V v;
            v.vertex_ = v1;
            v.start_  = p;
            v.dir_    = dir;
            context_->vs_.emplace_back(v);
        }

    } else {
        auto p        = mesh_->GetPosition(vertex);
        auto position = ToGLM(p);

        cache_inserted_vertices_.emplace_back(vertex);
        for (int i = 1; i < edgesCount; ++i) {
            auto v = mesh_->NewVertex();
            mesh_->SetPosition(v, p);
            cache_inserted_vertices_.emplace_back(v);
        }

        for (int i = 0; i < edgesCount; ++i) {
            auto edge = mesh_->NewEdge();
            cache_inserted_edges_.emplace_back(edge);
            new_insert_edges_.emplace_back(edge);
        }

        auto newFace = mesh_->NewFace();

        new_insert_faces_.emplace_back(newFace);

        auto current = mesh_->GetHalfedge(vertex);
        for (int i = 0; i < edgesCount; ++i) {
            auto prev = mesh_->PrevHalfedge(current);

            auto v0 = cache_inserted_vertices_[i];
            auto v1 = cache_inserted_vertices_[(i + 1) % edgesCount];
            auto h0 = cache_inserted_edges_[i];
            auto h1 = mesh_->OppositeHalfedge(h0);

            /*
             * Halfedge ending at this vertex.
             */
            auto hs = prev;

            /*
             * Outgoing halfedge.
             */
            auto ht = current;
            auto f0 = mesh_->GetFace(hs);

            mesh_->SetHalfedge(v0, h1);

            /*
             * Hs.
             */
            mesh_->SetVertex(hs, v0);
            mesh_->SetNext(hs, h1);

            /*
             * H0.
             */
            mesh_->SetVertex(h0, v0);

            /*
             * H1.
             */
            mesh_->SetVertex(h1, v1);
            mesh_->SetNext(h1, ht);
            mesh_->SetFace(h1, f0);

            if (mesh_->Available(f0)) {
                mesh_->SetHalfedge(f0, h1);
            }

            current = mesh_->NextHalfedge(mesh_->OppositeHalfedge(current));

            auto dir         = -1.0f * glm::normalize(ToGLM(mesh_->HalfedgeDir(hs)));
            auto newPosition = position + dir * offset;
            mesh_->SetPosition(v0, Point{newPosition.x, newPosition.y, newPosition.z});

            OPBevelContext::V v;
            v.vertex_ = v0;
            v.start_  = position;
            v.dir_    = dir;
            context_->vs_.emplace_back(v);
        }

        for (int i = 0; i < edgesCount; ++i) {
            mesh_->SetVertex(cache_inserted_edges_[i], cache_inserted_vertices_[i]);
        }

        for (int i = 0; i < edgesCount; ++i) {
            auto h0 = cache_inserted_edges_[i];
            auto h1 = cache_inserted_edges_[(i + 1) % edgesCount];
            mesh_->SetNext(h1, h0);
            mesh_->SetFace(h0, newFace);
        }

        mesh_->SetHalfedge(newFace, cache_inserted_edges_[0]);

        for (const auto& v : cache_inserted_vertices_) {
            mesh_->VertexAdjustOutgoingHalfedge(v);
        }
    }

    return true;
}

}
