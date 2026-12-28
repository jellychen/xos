/**
 * @file op.cc
 * @brief Op for halfedge mesh.
 */

#include "op.h"
#include "vertex-travel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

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

namespace {
/**
 * @brief Intersect a corner fan with a common plane before splitting any edge.
 * @details Newell's normal on unit rays is independent of neighbor distances.
 * Scale the plane so the longest displacement is one. The existing overlap
 * limit then remains conservative, including adjacent selected vertices.
 */
bool PlanarDirections(std::span<const VertexTravel::Ray> fan, std::vector<glm::vec3>& out) {
    const size_t first = out.size();
    glm::dvec3 normal(0), mean(0);
    for (size_t i = 0; i < fan.size(); ++i) {
        const glm::dvec3 ray(glm::normalize(fan[i].delta_));
        if (i) {
            normal += glm::cross(glm::dvec3(out.back()), ray);
        }
        mean += ray;
        out.emplace_back(ray);
    }
    normal += glm::cross(glm::dvec3(out.back()), glm::dvec3(out[first]));
    if (!(glm::length(normal) > 1e-10)) {
        return false;
    }
    normal = glm::normalize(normal);
    if (glm::dot(normal, mean) < 0) {
        normal = -normal;
    }
    double low = 1, high = -1;
    for (size_t i = first; i < out.size(); ++i) {
        const auto projection = glm::dot(normal, glm::dvec3(out[i]));
        low = std::min(low, projection);
        high = std::max(high, projection);
    }
    // Flat fans and symmetric corners already give a plane at equal travel.
    if (high - low < 1e-6) {
        return true;
    }
    if (low <= 1e-7) {
        // A skewed fan may need a tilted plane. Project into each ray's
        // positive half-space. Reject saddles with no forward intersection.
        for (int pass = 0; pass < 64 && low <= 1e-7; ++pass) {
            for (size_t i = first; i < out.size(); ++i) {
                const glm::dvec3 ray(out[i]);
                normal += ray * std::max(0., 1. - glm::dot(normal, ray));
            }
            low = std::numeric_limits<double>::infinity();
            for (size_t i = first; i < out.size(); ++i) {
                low = std::min(low, glm::dot(normal, glm::dvec3(out[i])));
            }
        }
        if (!(low > 1e-7)) {
            return false;
        }
    }
    for (size_t i = first; i < out.size(); ++i) {
        out[i] *= float(low / glm::dot(normal, glm::dvec3(out[i])));
    }
    return true;
}
}

float VertexTravel::Maximum() const {
    return std::isfinite(limit_) ? limit_ * .9999f : 0.f;
}

bool VertexTravel::Include(size_t id, std::span<const Ray> fan, std::vector<glm::vec3>& out) {
    const auto start = out.size();
    if (fan.size() > 3 && !PlanarDirections(fan, out)) {
        return false;
    }
    for (size_t i = 0; i < fan.size(); ++i) {
        const auto& ray = fan[i];
        const float length = glm::length(ray.delta_);
        float rate = fan.size() > 3 ? glm::length(out[start + i]) : 1.f;
        if (!(rate > 0 && length > 0 && std::isfinite(length))) {
            return false;
        }
        // Both endpoints consume the same edge. A planar cut on a skew fan
        // can move more slowly along this particular edge than its neighbor.
        if (ray.shared_) {
            const auto key = std::minmax(id, ray.id_);
            rate = (rates_[key] += rate);
        }
        limit_ = std::min(limit_, length / rate);
    }
    return true;
}

void VertexTravel::Corner(size_t id, Ray previous, Ray next) {
    wedges_[id].emplace(previous.id_, std::pair{previous, next});
}

float VertexTravel::CageMaximum() {
    rates_.clear();
    limit_ = std::numeric_limits<float>::infinity();
    std::vector<Ray> fan;
    std::vector<glm::vec3> directions;
    for (auto& [id, wedges] : wedges_) {
        fan.clear();
        directions.clear();
        // Start at the open end for a boundary vertex, otherwise anywhere
        // on the closed ring. Each wedge contributes its incoming ray once.
        auto first = wedges.begin();
        const bool open = std::any_of(wedges.begin(), wedges.end(), [&](const auto& item) {
            return !wedges.contains(item.second.second.id_);
        });
        if (open) {
            std::set<size_t> outgoing;
            for (const auto& [key, wedge] : wedges) {
                outgoing.insert(wedge.second.id_);
            }
            first = std::find_if(wedges.begin(), wedges.end(), [&](const auto& item) {
                return !outgoing.contains(item.first);
            });
        }
        auto it = first;
        while (it != wedges.end() && fan.size() < wedges.size()) {
            fan.push_back(it->second.first);
            const auto& next = it->second.second;
            it = wedges.find(next.id_);
            if (it == wedges.end()) {
                fan.push_back(next);
            } else if (it == first) {
                break;
            }
        }
        if (fan.size() != wedges.size() + open || (!open && it != first) ||
            !Include(id, fan, directions)) {
            return 0;
        }
    }
    return Maximum();
}

/**
 * @brief Creates a bevel along the selected geometry.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool OP::Bevel(float offset) {
    return ApplyBevel(offset, false);
}

bool OP::BevelClamped(float offset) {
    return ApplyBevel(offset, true);
}

bool OP::ApplyBevel(float offset, bool clamp) {
    if (!std::isfinite(offset) || offset <= 0 || selected_vertices_.empty()) {
        return false;
    }
    if (context_) {
        if (clamp) {
            offset = std::min(offset, context_->maximum_);
            if (offset == context_->Offset()) {
                return std::all_of(context_->vs_.begin(), context_->vs_.end(), [&](const auto& v) {
                    return mesh_->Available(v.vertex_);
                });
            }
        }
        return context_->SetOffset(offset);
    }

    /*
     * Shared edges close at the sum of the two endpoint travel rates. Test
     * the entire selection before allocating any topology or changing positions.
     */
    VertexTravel bounds;
    std::vector<VertexTravel::Ray> fan;
    size_t total = 0, largest = 0;
    std::vector<glm::vec3> directions;
    std::vector<size_t>    starts;
    starts.reserve(selected_vertices_.size());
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
        }
        if (degree < 2) {
            return false;
        }
        auto side = mesh_->GetHalfedge(vertex);
        fan.clear();
        for (size_t i = 0; i < degree; ++i) {
            const auto incoming = mesh_->PrevHalfedge(side);
            const auto other = mesh_->FromVertex(incoming);
            fan.push_back({other.Index(), -ToGLM(mesh_->HalfedgeDir(incoming)), IsSelected(other)});
            side = mesh_->NextHalfedge(mesh_->OppositeHalfedge(side));
        }
        starts.push_back(degree > 3 ? directions.size() : size_t(-1));
        if (!bounds.Include(vertex.Index(), fan, directions) ||
            (!clamp && offset >= bounds.Collision())) {
            return false;
        }
        largest = std::max(largest, degree);
        total += degree;
    }

    /*
     * The selected corners and their travel limits are fixed. Splitting a
     * corner preserves the handles and valences of all its neighbours.
     */
    if (clamp) {
        offset = std::min(offset, bounds.Maximum());
        if (!(offset > 0)) {
            return false;
        }
    }
    cache_inserted_vertices_.reserve(largest);
    cache_inserted_edges_.reserve(largest);
    new_insert_edges_.reserve(total);
    new_insert_faces_.reserve(selected_vertices_.size());
    context_ = std::make_shared<OPBevelContext>(mesh_);
    context_->vs_.reserve(total);
    context_->offset_ = offset;
    context_->limit_  = bounds.Collision();
    context_->maximum_ = bounds.Maximum();
    size_t index = 0;
    for (const auto vertex : selected_vertices_) {
        cache_inserted_vertices_.clear();
        cache_inserted_edges_.clear();
        const size_t start = starts[index++];
        const auto* travel = start == size_t(-1) ? nullptr : &directions[start];
        if (!BevelVertex(vertex, offset, travel)) {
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
 * @param travel Per-edge displacements, or null for corners with at most three edges.
 * @param vertex Vertex handle in the active mesh.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 * @throws std::runtime_error Edges count error.
 */
bool OP::BevelVertex(const Vertex& vertex, float offset, const glm::vec3* travel) {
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

            const auto dir =
                travel ? travel[i] : -glm::normalize(ToGLM(mesh_->HalfedgeDir(hs)));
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
