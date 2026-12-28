/**
 * @file render-mesh.h
 * @brief Holds GPU-ready indexed triangles and their geometric seam correspondence.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_RENDER_MESH_H
#define TS_SOLID_TESSELLATION_RENDER_MESH_H

#include <cstdint>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Tessellation status, with all buffers empty on failure.
 */
enum class MeshStatus {
    /**
     * @brief All produced triangles passed the requested sampling checks.
     */
    SUCCESS,
    /**
     * @brief Surface or bounds are invalid.
     */
    INVALID_INPUT,
    /**
     * @brief The surface or its normal could not be evaluated.
     */
    SINGULAR,
    /**
     * @brief Refinement would exceed the configured limits.
     */
    BUDGET,
    /**
     * @brief Float positions cannot preserve the requested accuracy.
     */
    PRECISION,
    /**
     * @brief Invalid incidence or winding would be published.
     */
    TOPOLOGY,
    /**
     * @brief Pending buffers were discarded at a cooperative stop.
     */
    CANCELLED
};

/**
 * @brief A render patch with independently indexed seam and pole attributes.
 */
struct RenderMesh {
    /**
     * @brief Completion status and origin of the local float position buffer.
     */
    MeshStatus status_ = MeshStatus::INVALID_INPUT;
    glm::dvec3 origin_{};

    /**
     * @brief Parallel GPU streams of positions, unit normals and normalized UVs.
     */
    std::vector<glm::vec3> positions_, normals_;
    std::vector<glm::vec2> uvs_;

    /**
     * @brief Counterclockwise triangles indexed into the attribute streams.
     */
    std::vector<glm::uvec3> triangles_;

    /**
     * @brief Source face per triangle for curved solid meshes, empty on a standalone surface.
     */
    std::vector<std::uint32_t> triangle_faces_;

    /**
     * @brief Canonical position index for each render vertex, including duplicate UV seams.
     */
    std::vector<std::uint32_t> weld_;

    /**
     * @brief Axial chord bound or largest refinement probe error, including vertex packing.
     */
    double deviation_ = 0.;

    /**
     * @brief Tests whether rendering may use all buffers.
     * @return True only for a completed mesh.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == MeshStatus::SUCCESS;
    }
};

}

#endif
