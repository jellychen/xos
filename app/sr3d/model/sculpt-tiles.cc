/**
 * @file sculpt-tiles.cc
 * @brief Update spatial tiles from the sculpt kernel's touched vertex stream.
 */
#include "sculpt-tiles.h"
#include "tile-layout.h"
#include "sculpt-channels.h"
#include "sculpt.h"
#include "components/nerion/scene/geometry.h"
#include "sculpter/sculpter.h"
#include "sculpter/adapter/bridge.h"
#include "sculpter/geo/tile.h"
#include "common/threading/parallel.h"
#include <cmath>
#include <algorithm>
#include <glm/common.hpp>

namespace XOS::Sr3d::Detail {
namespace {
namespace S = TS::Surface;

/**
 * @brief Bind the engine index to immutable GPU triangle buffers without copying.
 * @param mesh Frozen sculpt snapshot.
 * @param order Optional permutation borrowed from the session.
 * @param stop Worker cancellation.
 * @return Renderer layout or null if the surface cannot be tiled.
 */
std::shared_ptr<const TileLayout>
Partition(const auto& mesh, std::span<const S::Vertex> order, std::stop_token stop) {
    auto index = TS::Sculpter::TileIndex::Build(mesh, order, stop);
    if (!index) {
        return {};
    }
    auto result    = std::make_shared<TileLayout>();
    result->index_ = std::move(*index);
    auto& map      = result->index_;
    result->triangles_.resize(map.sources_.size());
    for (size_t page = 0; page < map.sources_.size(); ++page) {
        if (stop.stop_requested()) {
            return {};
        }
        if (!map.sources_[page].empty() && map.quads_[page].empty()) {
            result->triangles_[page] = std::make_shared<const Nerion::TriangleLayout>(
                map.sources_[page].size(), std::move(map.indices_[page]));
        }
    }
    return result;
}

/** @brief Detect an attribute-only change without recomputing positions or normals. */
bool DifferentChannels(const auto& a, const auto& b, std::span<const uint32_t> ids) {
    const auto oldMask  = a.template GetVertexProperty<float>("v:sculpt:mask");
    const auto newMask  = b.template GetVertexProperty<float>("v:sculpt:mask");
    const auto oldColor = a.template GetVertexProperty<glm::vec3>("v:topo:color");
    const auto newColor = b.template GetVertexProperty<glm::vec3>("v:topo:color");
    const auto clearGroups =
        a.HasFaceProperty("f:sculpt:set") && !b.HasFaceProperty("f:sculpt:set");
    const auto sets = a.template GetFaceProperty<int>("f:sculpt:set");
    for (auto id : ids) {
        const S::Vertex v(id);
        if ((oldMask ? oldMask[v] : 0.f) != (newMask ? newMask[v] : 0.f) ||
            (oldColor ? oldColor[v] : glm::vec3(1)) != (newColor ? newColor[v] : glm::vec3(1))) {
            return true;
        }
        if (clearGroups && sets) {
            for (auto f : a.Faces(v)) {
                if (sets[f]) {
                    return true;
                }
            }
        }
    }
    return false;
}

/**
 * @brief Build one immutable render revision from fixed polygon connectivity.
 * @param mesh Current surface and optional paint channels.
 * @param layout Partition shared by the stroke and history.
 * @param index Page to rebuild.
 * @return New draw geometry independent of previous snapshots.
 */
template <class Mesh>
std::shared_ptr<const Nerion::Geometry>
BuildPiece(const Mesh& mesh, const TileLayout& layout, size_t index) {
    const auto&                 ids = layout.index_.sources_[index];
    std::vector<Nerion::Vertex> vertices(ids.size());
    std::vector<Nerion::Color>  colors;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto& p         = mesh.GetPosition(S::Vertex(ids[i]));
        vertices[i].position_ = {p[0], p[1], p[2]};
    }
    const auto mask  = mesh.template GetVertexProperty<float>("v:sculpt:mask");
    const auto paint = mesh.template GetVertexProperty<glm::vec3>("v:topo:color");
    const auto sets  = mesh.template GetFaceProperty<int>("f:sculpt:set");
    if (mask || paint || sets) {
        colors.resize(ids.size());
        for (size_t i = 0; i < ids.size(); ++i) {
            const S::Vertex v(ids[i]);

            auto c = paint ? paint[v] : glm::vec3(1);
            if (mask) {
                c *= 1.f - .83f * mask[v];
            }
            if (sets) {
                for (auto f : mesh.Faces(v)) {
                    if (sets[f] > 0) {
                        c *= GroupColor(sets[f]);
                        break;
                    }
                }
            }
            colors[i] = {c.r, c.g, c.b, 1};
        }
    }
    const auto& fixed = layout.triangles_[index];
    const auto  triangles =
        fixed ? fixed->Indices() : std::span<const uint32_t>(layout.index_.indices_[index]);
    const auto point = [&](uint32_t id) {
        const auto& p = vertices[id].position_;
        return glm::dvec3(p.x_, p.y_, p.z_);
    };
    TS::Sculpter::TileNormals(
        mesh, layout.index_, index, triangles, point, [&](size_t i, glm::vec3 n) {
            vertices[i].normal_ = {n.x, n.y, n.z};
        });
    if (fixed) {
        return std::make_shared<Nerion::Geometry>(fixed, std::move(vertices), std::move(colors));
    }
    auto indices = TS::Sculpter::TileTriangles(layout.index_, index, point);
    return std::make_shared<Nerion::Geometry>(
        std::move(vertices),
        std::move(indices),
        std::vector<Nerion::SkinVertex>{},
        std::vector<Nerion::MorphTarget>{},
        std::vector<Nerion::Geometry::SecondaryUv>{},
        std::move(colors));
}

/**
 * @brief Update page-local geometry and aggregate bounds on isolated display storage.
 * @param pages New layout or shallow copy of the previous display.
 * @param source Shared cage describing the mesh.
 * @param mesh Frozen positions and channels for the new frame.
 * @param previous Optional prior frame used for channel comparisons.
 * @param touched Sparse vertex changes.
 * @param stop Cooperative cancellation.
 * @param refreshAll Compare channels outside the changed spatial region.
 * @param changed Dense changed vertex mask.
 * @return Fully shaded frame or empty on failure or cancellation.
 */
std::shared_ptr<const MeshVersion> UpdateTiles(
    std::shared_ptr<SculptTiles>              pages,
    std::shared_ptr<const Cage>               source,
    std::shared_ptr<const TS::Surface::Mesh>  mesh,
    const std::shared_ptr<const MeshVersion>& previous,
    std::span<const uint32_t>                 touched,
    std::stop_token                           stop,
    bool                                      refreshAll,
    std::span<const uint64_t>                 changed) {
    if (!pages->layout_ || (!mesh && !pages->geometry_) || stop.stop_requested()) {
        return {};
    }
    /*
     * Old draw buffers stay alive through undo. Jobs only write distinct
     * shared_ptr slots and read a single immutable surface snapshot.
     */
    const auto& map   = pages->layout_->index_;
    const auto  dirty = pages->pieces_.empty() ? std::vector<uint8_t>(map.sources_.size(), 1)
                                               : map.Dirty(touched, changed);
    pages->pieces_.resize(dirty.size());
    std::vector<size_t> jobs;
    for (size_t i = 0; i < dirty.size(); ++i) {
        if (!map.sources_[i].empty() && (dirty[i] || refreshAll)) {
            jobs.push_back(i);
        }
    }
    Common::Threading::ParallelForEach(jobs, [&](size_t i) {
        if (stop.stop_requested()) {
            return;
        }
        if (pages->geometry_) {
            if (dirty[i] || DifferentChannels(
                                *previous->tiles_->geometry_, *pages->geometry_, map.sources_[i])) {
                pages->pieces_[i] = BuildPiece(*pages->geometry_, *pages->layout_, i);
            }
        } else if (
            dirty[i] || !previous->sculpt_ ||
            DifferentChannels(*previous->sculpt_, *mesh, map.sources_[i])) {
            pages->pieces_[i] = BuildPiece(*mesh, *pages->layout_, i);
        }
    });
    if (stop.stop_requested()) {
        return {};
    }
    glm::vec3 low(INFINITY), high(-INFINITY);
    for (size_t i = 0; i < dirty.size(); ++i) {
        if (map.sources_[i].empty()) {
            continue;
        }
        const auto& box = pages->pieces_[i]->LocalBounds();
        if (!box) {
            return {};
        }
        low  = glm::min(low, glm::vec3(box->minimum_.x_, box->minimum_.y_, box->minimum_.z_));
        high = glm::max(high, glm::vec3(box->maximum_.x_, box->maximum_.y_, box->maximum_.z_));
    }
    auto result     = std::make_shared<MeshVersion>();
    result->center_ = (low + high) * .5f;
    auto size       = high - low;
    result->size_   = {size.x, size.y, size.z};
    result->smooth_ = true;
    result->tiles_  = std::move(pages);
    result->cage_   = std::move(source);
    result->sculpt_ = std::move(mesh);
    return result;
}

}

std::shared_ptr<const MeshVersion> PrepareTiles(
    std::shared_ptr<const Cage>  source,
    const TS::Sculpter::Session& session,
    std::stop_token              stop) {
    auto mesh = session.Preview();
    if ((!mesh && !session.Geometry()) || stop.stop_requested()) {
        return {};
    }
    const auto order = session.VertexOrder();
    auto       pages = std::make_shared<SculptTiles>();
    pages->geometry_ = session.Geometry();
    const auto slots = order ? std::span(*order) : std::span<const S::Vertex>{};
    pages->layout_ =
        mesh ? Partition(*mesh, slots, stop) : Partition(*pages->geometry_, slots, stop);
    return UpdateTiles(
        std::move(pages), std::move(source), std::move(mesh), {}, {}, stop, false, {});
}

std::shared_ptr<const MeshVersion> RenderTiles(
    std::shared_ptr<const Cage>               source,
    std::shared_ptr<const TS::Surface::Mesh>  mesh,
    const std::shared_ptr<const MeshVersion>& previous,
    std::span<const uint32_t>                 touched,
    std::stop_token                           stop,
    bool                                      refreshAll,
    std::span<const uint64_t>                 changed,
    SculptGeometry                            geometry) {
    auto pages = std::make_shared<SculptTiles>();
    if (previous && previous->tiles_ && bool(previous->tiles_->geometry_) == bool(geometry)) {
        *pages = *previous->tiles_;
    } else if (geometry) {
        pages->layout_ = Partition(*geometry, {}, stop);
    } else if (mesh) {
        pages->layout_ = Partition(*mesh, {}, stop);
    }
    pages->geometry_ = std::move(geometry);
    return UpdateTiles(
        std::move(pages),
        std::move(source),
        std::move(mesh),
        previous,
        touched,
        stop,
        refreshAll,
        changed);
}

std::shared_ptr<const Cage> ResolveCage(const MeshVersion& version) {
    if (!version.tiles_) {
        return version.cage_;
    }
    auto current = std::make_shared<Cage>(*version.cage_);
    current->channels_.reset();
    if (const auto& geometry = version.tiles_->geometry_) {
        for (size_t i = 0; i < current->points_.size(); ++i) {
            const auto& p       = geometry->positions_[i];
            current->points_[i] = {p[0], p[1], p[2]};
        }
        if (geometry->mask_.size() || geometry->groups_.size() || geometry->colors_.size()) {
            auto channels = SculptSurface(*current);
            if (!channels || !TS::Sculpter::Detail::RestoreChannels(*geometry, *channels)) {
                throw std::runtime_error("Incompatible sculpt channels");
            }
            current->channels_ = std::move(channels);
        }
        return current;
    }
    const auto& mesh = *version.sculpt_;
    for (auto v : mesh.Vertices()) {
        auto& p                     = mesh.GetPosition(v);
        current->points_[v.Index()] = {p[0], p[1], p[2]};
    }
    if (mesh.HasVertexProperty("v:sculpt:mask") || mesh.HasVertexProperty("v:topo:color") ||
        mesh.HasFaceProperty("f:sculpt:set")) {
        current->channels_ = version.sculpt_;
    }
    return current;
}
}
