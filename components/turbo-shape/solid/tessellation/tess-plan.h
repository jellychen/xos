/**
 * @file tess-plan.h
 * @brief Shares surface data, native display parameters and ordered edge samples.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_TESS_PLAN_H
#define TS_SOLID_TESSELLATION_TESS_PLAN_H

#include "display-mesh.h"
#include "face-plan.h"
#include "solid/surface/surface.h"

#include <optional>
#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief An immutable viewport plan holding its own surface handles independently of its source.
 */
struct TessPlan {
    /**
     * @brief Parameter charts and their triangulations in boundary face order.
     */
    std::vector<Surface>  surfaces_;
    std::vector<FacePlan> faces_;

    /**
     * @brief World polylines and adjacent distinct faces in the order of each edge's uses.
     */
    std::vector<std::vector<glm::dvec3>>    edges_;
    std::vector<std::vector<std::uint32_t>> edge_faces_;

    /**
     * @brief Counts all vertices including the copies of shared nodes on neighbouring faces.
     * @return Number of native parameter pairs.
     */
    [[nodiscard]] std::size_t VertexCount() const noexcept;

    /**
     * @brief Checks coverage using only local indices, without evaluating any support.
     * @param count Number of faces in the caller's record.
     * @return One flag per requested face index.
     */
    [[nodiscard]] std::vector<bool> FacesWithTriangles(std::size_t count) const;

    /**
     * @brief Evaluates one native chart node with its fixed position and oriented surface normal.
     * @param face Index into the plan's face table.
     * @param node Local index in that face.
     * @return Position and normal or no value for an invalid or unresolved node.
     */
    [[nodiscard]] std::optional<std::pair<glm::dvec3, glm::dvec3>> Node(
        std::size_t face,
        std::size_t node) const noexcept;

    /**
     * @brief Evaluates all face buffers in deterministic order without changing this plan.
     * @return Complete CPU mesh or no value on an invalid chart or index.
     */
    [[nodiscard]] std::optional<DisplayMesh> Evaluate() const;
};

}

#endif
