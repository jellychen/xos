/**
 * @file tiles.cc
 * @brief Build the reverse map from changed vertices to dependent sculpt pages.
 */

#include "tiles.h"
#include "order.h"
#include "surface/mesh.h"

#include <algorithm>
#include <bit>
#include <numeric>
#include <stdexcept>

namespace XOS::TS::Sculpter {
namespace S = Surface;

namespace {
std::optional<TileIndex>
BuildIndex(const auto& mesh, std::span<const S::Vertex> order, std::stop_token stop) {
    if (stop.stop_requested() || !mesh.VerticesCount()) {
        return {};
    }
    const auto generated = order.empty() ? Detail::SpatialOrder(mesh) : nullptr;
    if (generated) {
        order = *generated;
    }
    if (order.size() != mesh.VerticesCount()) {
        return {};
    }
    /*
     * Keep vertices spatially close. Assign a face to its first vertex only.
     * Global ids are converted to page-local ids after the sequential face walk.
     */
    constexpr size_t kPage = 4096;
    TileIndex        result;
    const size_t     count = (order.size() + kPage - 1) / kPage;
    result.sources_.resize(count);
    result.indices_.resize(count);
    result.quads_.resize(count);
    result.seams_.resize(count);
    std::vector<uint8_t>  shared(mesh.VerticesSize());
    std::vector<uint32_t> slot(mesh.VerticesSize(), UINT32_MAX);
    for (size_t i = 0; i < order.size(); ++i) {
        const auto v = order[i];
        if (!mesh.Available(v) || slot[v.Index()] != UINT32_MAX) {
            return {};
        }
        slot[v.Index()] = i / kPage;
    }
    for (size_t i = 0; i < mesh.FacesSize(); ++i) {
        const S::Face face(i);
        if (mesh.IsDeleted(face)) {
            continue;
        }
        if (stop.stop_requested()) {
            return {};
        }
        auto       ring    = mesh.Vertices(face);
        const auto page    = slot[(*ring.begin()).Index()];
        auto&      indices = result.indices_[page];
        const auto start   = indices.size();
        if (start > UINT32_MAX - 6) {
            return {};
        }
        for (auto v : ring) {
            indices.push_back(v.Index());
            if (slot[v.Index()] != page) {
                shared[v.Index()] = 1;
            }
        }
        if (indices.size() == start + 4) {
            /*
             * The first four slots hold the ordered ring. The consumer chooses
             * the current diagonal without changing the authored topology.
             */
            result.quads_[page].push_back(start);
            indices.push_back(indices[start + 2]);
            indices.push_back(indices[start + 3]);
        } else if (indices.size() != start + 3) {
            return {};
        }
    }

    /*
     * Each rendered vertex needs its complete fan. Invert that relation here
     * instead of visiting two rings of halfedges for every dab of every stroke.
     * Include diagonally opposite quad corners, even across a page boundary.
     */
    std::fill(slot.begin(), slot.end(), UINT32_MAX);
    std::vector<std::vector<uint32_t>> support(count);
    std::vector<uint32_t>              seen(mesh.VerticesSize(), UINT32_MAX);
    auto&                              starts = result.starts_;
    starts.resize(size_t(mesh.VerticesSize()) + 1);
    uint64_t links = 0;
    for (size_t page = 0; page < count; ++page) {
        if (stop.stop_requested()) {
            return {};
        }
        auto& vertices = result.sources_[page];
        for (auto& id : result.indices_[page]) {
            auto& local = slot[id];
            if (local == UINT32_MAX) {
                local = vertices.size();
                if (shared[id]) {
                    result.seams_[page].push_back(local);
                }
                vertices.push_back(id);
            }
            id = local;
        }
        const auto include = [&](uint32_t id) {
            if (seen[id] != page) {
                seen[id] = page;
                support[page].push_back(id);
                ++starts[id + 1];
            }
        };
        for (auto id : vertices) {
            slot[id] = UINT32_MAX;
            include(id);
        }
        // Every neighbor of an interior vertex is already a source in this tile.
        // Only shared vertices can read an incident face assigned to another tile.
        for (auto local : result.seams_[page]) {
            const auto id = vertices[local];
            for (auto face : mesh.Faces(S::Vertex(id))) {
                for (auto v : mesh.Vertices(face)) {
                    include(v.Index());
                }
            }
        }
        links += support[page].size();
        if (links > UINT32_MAX) {
            return {};
        }
    }
    std::partial_sum(starts.begin(), starts.end(), starts.begin());
    result.readers_.resize(starts.back());
    for (size_t page = 0; page < count; ++page) {
        if (stop.stop_requested()) {
            return {};
        }
        for (auto id : support[page]) {
            auto& cursor = slot[id];
            if (cursor == UINT32_MAX) {
                cursor = starts[id];
            }
            result.readers_[cursor++] = page;
        }
    }
    return result;
}

}

std::optional<TileIndex>
TileIndex::Build(const S::Mesh& mesh, std::span<const S::Vertex> order, std::stop_token stop) {
    return BuildIndex(mesh, order, stop);
}

std::optional<TileIndex> TileIndex::Build(
    const Detail::SculptMesh&  mesh,
    std::span<const S::Vertex> order,
    std::stop_token            stop) {
    return BuildIndex(mesh, order, stop);
}

/**
 * @brief Mark all position and shading dependencies for one display update.
 * @param touched Sparse changed vertex slots.
 * @param changed Dense vertex changes in increasing bit order.
 * @return One flag per display tile, including readers across tile seams.
 * @throws std::out_of_range If a changed slot is outside the reverse index.
 * @throws std::bad_alloc If the flag array cannot be allocated.
 */
std::vector<uint8_t> TileIndex::Dirty(
    std::span<const uint32_t> touched,
    std::span<const uint64_t> changed) const {
    std::vector<uint8_t> dirty(sources_.size());
    const auto           mark = [&](size_t first, size_t last) {
        if (starts_.empty() || last >= starts_.size() - 1) {
            throw std::out_of_range("Vertex outside sculpt tile index");
        }
        /*
         * Reader lists are packed in source order. The union for an unbroken
         * run needs only its two outer offsets, even across empty source slots.
         */
        for (auto i = starts_[first]; i < starts_[last + 1]; ++i) {
            dirty[readers_[i]] = 1;
        }
    };
    for (auto id : touched) {
        mark(id, id);
    }

    /*
     * Dense strokes often change a whole word. Keep disjoint runs separate
     * so an untouched gap never invalidates an unrelated draw buffer.
     */
    for (size_t i = 0; i < changed.size(); ++i) {
        auto bits = changed[i];
        if (!bits) {
            continue;
        }
        /*
         * Isolated edits are cheaper to visit one bit at a time. Merge
         * only words containing at least four consecutive changed slots.
         */
        const auto pairs = bits & (bits >> 1);
        if (!(pairs & (pairs >> 2))) {
            for (; bits; bits &= bits - 1) {
                const auto id = 64 * i + std::countr_zero(bits);
                mark(id, id);
            }
            continue;
        }
        while (bits) {
            const auto first  = std::countr_zero(bits);
            const auto length = std::countr_one(bits >> first);
            const auto last   = first + length - 1;
            mark(64 * i + first, 64 * i + last);

            /*
             * Adding the lowest set bit carries past exactly this run.
             * Unsigned wrap clears a run ending at bit 63 without a shift by 64.
             */
            bits &= bits + (uint64_t{1} << first);
        }
    }
    return dirty;
}
}
