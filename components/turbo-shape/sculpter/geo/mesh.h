/**
 * @file mesh.h
 * @brief Fixed-topology brush geometry. No live mesh, halfedges or property lookup.
 */
#ifndef TS_SCULPTER_GEO_MESH_H
#define TS_SCULPTER_GEO_MESH_H

#include "rings.h"
#include "channel.h"
#include <string_view>
#include <memory>
#include <optional>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief A brush version owns its page directories and shares its immutable rings.
 * @details The page format also permits zero-copy exchanges with the model editor.
 * Snapshots never retain borrowed mesh or property handles.
 */
struct SculptMesh {
    using Vertex                      = Rings::Vertex;
    using Face                        = Rings::Face;
    using Corner                      = Rings::Corner;
    using Point                       = Surface::Point;
    static constexpr size_t kPageSize = kSculptPage;
    using Positions                   = Pages<Point>;

    std::shared_ptr<const Rings> rings_;
    Positions                    positions_;
    Pages<float>                 mask_;
    Pages<glm::vec3>             colors_;
    Pages<int>                   groups_;
    std::optional<Positions>     base_;

    /** @brief Indexed position in the original precision. */
    [[nodiscard]] const Point& GetPosition(Vertex v) const {
        return positions_[v.Index()];
    }

    /** @brief Write only the affected position page. */
    void SetPosition(Vertex v, const Point& point) {
        positions_[v.Index()] = point;
    }

    /** @brief Number of addressable vertex slots, including deleted ones. */
    [[nodiscard]] size_t VerticesSize() const {
        return rings_->offsets_.size() - 1;
    }

    /** @brief Number of live vertices in this version. */
    [[nodiscard]] size_t VerticesCount() const {
        return rings_->live_;
    }

    /** @brief True for a live vertex handle. */
    [[nodiscard]] bool Available(Vertex v) const {
        return IsValid(v) && !rings_->deleted_[v.Index()];
    }

    /** @brief Number of addressable polygon slots. */
    [[nodiscard]] size_t FacesSize() const {
        return rings_->faces_.size() - 1;
    }

    /** @brief Check a handle retained across a refinement. */
    [[nodiscard]] bool IsValid(Vertex v) const {
        return v.Index() < VerticesSize();
    }

    /** @brief Deleted faces have no corners. */
    [[nodiscard]] bool IsDeleted(Face f) const {
        return Vertices(f).empty();
    }

    /** @brief Range of every live slot in the original order. */
    [[nodiscard]] auto Vertices() const {
        return std::views::iota(size_t(0), VerticesSize()) |
               std::views::filter([this](size_t i) { return !rings_->deleted_[i]; }) |
               std::views::transform([](size_t i) { return Vertex(i); });
    }

    /** @brief Ordered polygon loop. */
    [[nodiscard]] std::span<const Vertex> Vertices(Face f) const {
        return rings_->Vertices(f);
    }

    /** @brief All adjacent vertices including the other side of an open boundary. */
    [[nodiscard]] auto Vertices(Vertex v) const {
        return rings_->Fan(v) |
               std::views::transform([this](Corner c) { return rings_->ToVertex(c); });
    }

    /** @brief Incident polygons, excluding the exterior of an open rim. */
    [[nodiscard]] auto Faces(Vertex v) const {
        return rings_->Fan(v) | std::views::filter([](Corner c) { return c.first.IsValid(); }) |
               std::views::transform([](Corner c) { return c.first; });
    }

    /** @brief Enumerate corners without allocating a temporary ring. */
    [[nodiscard]] auto Corners(Face f) const {
        return std::views::iota(rings_->faces_[f.Index()], rings_->faces_[f.Index() + 1]) |
               std::views::transform([f](auto i) { return Corner{f, i}; });
    }

    /** @brief The original starting corner fixes floating-point reduction order. */
    [[nodiscard]] Corner First(Face f) const {
        return {f, rings_->faces_[f.Index()]};
    }

    /** @brief Compact versions expose the same three attribute keys as the document adapter. */
    template <class T>
    [[nodiscard]] Channel<const T> GetVertexProperty(std::string_view key) const {
        if constexpr (std::is_same_v<T, float>) {
            return {key == "v:sculpt:mask" ? &mask_ : nullptr};
        } else {
            static_assert(std::is_same_v<T, glm::vec3>);
            return {key == "v:topo:color" ? &colors_ : nullptr};
        }
    }

    /** @brief Allocate the requested vertex channel only on the first edit. */
    template <class T>
    Channel<T> EnsureVertexProperty(std::string_view key, const T& initial) {
        Pages<T>* data = nullptr;
        if constexpr (std::is_same_v<T, float>) {
            if (key == "v:sculpt:mask") {
                data = &mask_;
            }
        } else {
            static_assert(std::is_same_v<T, glm::vec3>);
            if (key == "v:topo:color") {
                data = &colors_;
            }
        }
        if (data && !data->size()) {
            data->resize(VerticesSize(), initial);
        }
        return {data};
    }

    /** @brief Face sets are integer polygon labels independent of tessellation. */
    template <class T>
    [[nodiscard]] Channel<const T> GetFaceProperty(std::string_view key) const {
        static_assert(std::is_same_v<T, int>);
        return {key == "f:sculpt:set" ? &groups_ : nullptr};
    }

    /** @brief Lazily create a writable face-set channel. */
    template <class T>
    Channel<T> EnsureFaceProperty(std::string_view key, T initial) {
        static_assert(std::is_same_v<T, int>);
        if (key != "f:sculpt:set") {
            return {};
        }
        if (!groups_.size()) {
            groups_.resize(FacesSize(), initial);
        }
        return {&groups_};
    }

    /** @brief Release only this version's channel. */
    template <class T>
    void RemoveVertexProperty(Channel<T> channel) {
        if (channel) {
            if constexpr (std::is_same_v<std::remove_const_t<T>, float>) {
                mask_ = {};
            } else {
                colors_ = {};
            }
        }
    }

    /** @brief Release this version's face sets. */
    void RemoveFaceProperty(Channel<const int> groups) {
        if (groups) {
            groups_ = {};
        }
    }

    [[nodiscard]] bool HasVertexProperty(std::string_view name) const {
        return (name == "v:sculpt:mask" && mask_.size()) ||
               (name == "v:topo:color" && colors_.size());
    }

    [[nodiscard]] bool HasFaceProperty(std::string_view name) const {
        return name == "f:sculpt:set" && groups_.size();
    }

    /** @brief Native Soup slots are dense, editor slots may contain tombstones. */
    [[nodiscard]] auto Faces() const {
        return std::views::iota(size_t(0), FacesSize()) |
               std::views::transform([](size_t i) { return Face(i); }) |
               std::views::filter([this](Face f) { return !IsDeleted(f); });
    }

    [[nodiscard]] size_t FacesCount() const {
        return FacesSize();
    }

    [[nodiscard]] bool IsBoundary(Vertex vertex) const {
        return rings_->IsBoundary(vertex);
    }

    [[nodiscard]] std::shared_ptr<SculptMesh> MakeSnapshot() const {
        return std::make_shared<SculptMesh>(*this);
    }
};
}
#endif
