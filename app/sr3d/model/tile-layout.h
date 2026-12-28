/**
 * @file tile-layout.h
 * @brief Topology shared by all brush frames and document versions for a dense object.
 */
#ifndef APP_SR3D_MODEL_TILE_LAYOUT_H
#define APP_SR3D_MODEL_TILE_LAYOUT_H
#include "components/nerion/scene/triangle-layout.h"
#include "components/turbo-shape/sculpter/spatial/tiles.h"
#include <memory>
#include <vector>

namespace XOS::Sr3d::Detail {
/** @brief Position indices are per tile. A triangle belongs to exactly one tile. */
struct TileLayout {
    TS::Sculpter::TileIndex index_;

    /**
     * @brief Pure triangle pages share this index stream across all display snapshots.
     */
    std::vector<std::shared_ptr<const Nerion::TriangleLayout>> triangles_;
};
}
#endif
