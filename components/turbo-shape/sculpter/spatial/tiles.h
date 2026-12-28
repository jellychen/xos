/**
 * @file tiles.h
 * @brief Spatial partitions and normal dependencies for fixed-topology sculpting.
 */

#ifndef TS_SCULPTER_SPATIAL_TILES_H
#define TS_SCULPTER_SPATIAL_TILES_H

#include <cstdint>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace XOS::TS::Surface {
class Mesh;
class Vertex;
}

namespace XOS::TS::Sculpter {
namespace Detail {
struct SculptMesh;
}

/** @brief Immutable after construction. Rebuild when vertex slots or face rings change. */
struct TileIndex {
    /**
     * @brief Assign each triangle or quad to one page and map its shared boundary.
     * @param mesh Validated manifold mesh with stable vertex slots.
     * @param order Optional permutation from Session::VertexOrder, otherwise computed here.
     * @param stop Cancel without publishing a partial index.
     * @return Complete index or nullopt for unsupported topology, invalid order or cancellation.
     */
    [[nodiscard]] static std::optional<TileIndex> Build(
        const Surface::Mesh&             mesh,
        std::span<const Surface::Vertex> order = {},
        std::stop_token                  stop  = {});

    /** @brief Build directly from the active compact version without a model conversion. */
    [[nodiscard]] static std::optional<TileIndex> Build(
        const Detail::SculptMesh&        mesh,
        std::span<const Surface::Vertex> order = {},
        std::stop_token                  stop  = {});

    /**
     * @brief Mark every page reading a changed position, including indirect normal reads.
     * @param touched Sparse global vertex slots.
     * @param changed Optional bit set of global slots, low bit first.
     * @return One byte per page. Out-of-range changes throw std::out_of_range.
     */
    [[nodiscard]] std::vector<uint8_t> Dirty(
        std::span<const uint32_t> touched,
        std::span<const uint64_t> changed = {}) const;

    /**
     * @brief Each source vertex affects the pages in [starts_[v], starts_[v + 1]).
     * Includes adjacent faces so a seam normal changes on every copy of its vertex.
     */
    std::vector<uint32_t> starts_;
    std::vector<uint32_t> readers_;

    /**
     * @brief Render vertices, local indices and six-slot quad starts per page.
     */
    std::vector<std::vector<uint32_t>> quads_;
    std::vector<std::vector<uint32_t>> sources_;
    std::vector<std::vector<uint32_t>> indices_;

    /**
     * @brief Local slots that can read faces owned by a neighboring tile.
     */
    std::vector<std::vector<uint32_t>> seams_;
};
}

#endif
