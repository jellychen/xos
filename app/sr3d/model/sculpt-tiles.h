/**
 * @file sculpt-tiles.h
 * @brief Retained, spatially grouped render buffers for dense triangle and quad meshes.
 */
#ifndef APP_SR3D_MODEL_SCULPT_TILES_H
#define APP_SR3D_MODEL_SCULPT_TILES_H
#include "mesh-version.h"
#include <stop_token>

namespace XOS::TS::Sculpter {
class Session;

namespace Detail {
struct SculptMesh;
}
}

namespace XOS::Sr3d::Detail {
struct TileLayout;
using SculptGeometry = std::shared_ptr<const TS::Sculpter::Detail::SculptMesh>;

/** @brief Consecutive versions share unchanged draw buffers and polygon connectivity. */
struct SculptTiles {
    SculptGeometry                                       geometry_;
    std::shared_ptr<const TileLayout>                    layout_;
    std::vector<std::shared_ptr<const Nerion::Geometry>> pieces_;
};

/**
 * @brief Prepare initial draw buffers in the same spatial order as the picking tree.
 * @param source Normalized topology shared with the session.
 * @param session Freshly prepared session before the first stroke.
 * @param stop Worker cancellation.
 * @return Immutable initial revision, or empty if cancelled or unsupported.
 */
[[nodiscard]] std::shared_ptr<const MeshVersion> PrepareTiles(
    std::shared_ptr<const Cage>  source,
    const TS::Sculpter::Session& session,
    std::stop_token              stop);

/** @brief Rebuild only affected draw buffers, including normals on both sides of a tile seam. */
[[nodiscard]] std::shared_ptr<const MeshVersion> RenderTiles(
    std::shared_ptr<const Cage>               source,
    std::shared_ptr<const TS::Surface::Mesh>  mesh,
    const std::shared_ptr<const MeshVersion>& previous,
    std::span<const uint32_t>                 touched,
    std::stop_token                           stop,
    bool                                      refreshAll = false,
    std::span<const uint64_t>                 changed    = {},
    SculptGeometry                            geometry   = {});
/** @brief Materialize edited coordinates only when a polygon consumer needs them. */
[[nodiscard]] std::shared_ptr<const Cage> ResolveCage(const MeshVersion& version);
}
#endif
