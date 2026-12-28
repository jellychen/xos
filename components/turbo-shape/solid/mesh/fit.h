/**
 * @file fit.h
 * @brief Converts indexed source triangles into repair diagnostics or a verified editable body.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_FIT_H
#define TS_SOLID_MESH_FIT_H

#include "reconstruction.h"
#include "repair.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <span>

namespace XOS::TS::Solid {

/**
 * @brief Chooses the representation of a complete circular extrusion.
 */
enum class RoundWalls {
    /**
     * @brief Preserve one periodic face per complete cylindrical wall.
     */
    PERIODIC,
    /**
     * @brief Keep the two half-turn charts used by legacy split-face edits.
     */
    SPLIT
};

/**
 * @brief Repairs an independent triangle buffer without modifying or publishing the input.
 * @param positions Finite source points in mm.
 * @param triangles Source triangles using zero-based indices.
 * @param stop Optional cooperative cancellation check in addition to WorkScope.
 * @return Diagnostic result or no value for malformed, unsafe, cancelled or excessive work.
 */
[[nodiscard]] std::optional<MeshRepair> RepairMesh(
    std::span<const glm::dvec3>  positions,
    std::span<const glm::uvec3>  triangles,
    const std::function<bool()>& stop = {});

/**
 * @brief Fits a closed shell with periodic cylinders and checks it before publication.
 * @param positions Finite source points in mm.
 * @param triangles Source triangles using zero-based indices.
 * @param tolerance Maximum fitting tolerance in mm, from 1e-6 to 1.
 * @return Verified editable body or no value if conversion cannot certify a solid.
 */
[[nodiscard]] std::optional<MeshReconstruction> ReconstructMesh(
    std::span<const glm::dvec3> positions,
    std::span<const glm::uvec3> triangles,
    double                      tolerance);

/**
 * @brief Rebuilds a mesh with an explicit full-turn wall representation.
 * @param positions Finite source points in mm.
 * @param triangles Zero-based triangle indices.
 * @param tolerance Maximum fitting tolerance in mm, from 1e-6 to 1.
 * @param walls Representation for a complete cylinder or coaxial through bore.
 * @return Verified editable result or no value for invalid or uncertified input.
 */
[[nodiscard]] std::optional<MeshReconstruction> ReconstructMesh(
    std::span<const glm::dvec3> positions,
    std::span<const glm::uvec3> triangles,
    double                      tolerance,
    RoundWalls                  walls);

}

#endif
