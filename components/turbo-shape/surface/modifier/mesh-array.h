/**
 * @file mesh-array.h
 * @brief Creates ordered rigid copies with optional boundary stitching and per-copy UV shifts.
 */

#ifndef TS_SURFACE_MODIFIER_MESH_ARRAY_H
#define TS_SURFACE_MODIFIER_MESH_ARRAY_H

#include "array-copy.h"

#include <cstddef>
#include <memory>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Surface {

/**
 * @brief Repeats a cage from its original coordinates without cumulative transform drift.
 * @details Member i rotates by i times the angle, then translates by i times the step
 * in model space. The original is member zero. Compose linear arrays for a grid.
 * @code
 * MeshArray panels{.count_ = 5, .relative_offset_ = {1, 0, 0}};
 * panels.merge_ = true;
 * panels.require_closed_ = false;
 * ArrayMap map;
 * auto preview = panels.Preview(source, &map);
 * @endcode
 */
struct MeshArray {
    /**
     * @brief Total number of members including the original, at least one.
     */
    size_t count_ = 2;

    /**
     * @brief Step in model units plus component-wise factors of the original bounding size.
     */
    glm::dvec3 offset_{0};
    glm::dvec3 relative_offset_{0};

    /**
     * @brief Rotation center, axis direction and signed step angle in radians.
     */
    glm::dvec3 center_{0};
    glm::dvec3 axis_{0, 0, 1};
    double     angle_ = 0;

    /**
     * @brief Translation per member on all existing texture layers.
     */
    glm::dvec2 uv_offset_{0};

    /**
     * @brief Match adjacent boundary samples and optionally close the last to the first.
     * @details Matching is one to one within an absolute model-space distance.
     * The earlier member owns each shared position and edge.
     */
    bool   merge_          = false;
    bool   merge_ends_     = false;
    double merge_distance_ = 1e-6;

    /**
     * @brief Require closed output. Disable explicitly for editable open patches.
     */
    bool require_closed_ = true;

    /**
     * @brief Optional face budget applied before allocating the result. Zero is unlimited.
     */
    size_t max_faces_ = 0;

    /**
     * @brief Configures a full revolution, excluding a duplicate terminal member.
     * @param count Total number of members, including the original.
     * @param center Point on the axis in model space.
     * @param axis Rotation axis, normalized during evaluation.
     * @return Editable parameters. A zero count is rejected during evaluation.
     */
    [[nodiscard]] static MeshArray
    Radial(size_t count, glm::dvec3 center, glm::dvec3 axis = {0, 0, 1}) noexcept;

    /**
     * @brief Computes and verifies an independent array without modifying the source.
     * @param source Borrowed control cage with optional boundary cycles.
     * @param mapping Optional output lineage, replaced only on success.
     * @return Verified result or null on invalid parameters, unsafe joins or contacts.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Preview(const Mesh& source, ArrayMap* mapping = nullptr)
        const;

    /**
     * @brief Replaces a control mesh in one COW transaction.
     * @param mesh Borrowed active version, unchanged on failure.
     * @param mapping Optional output lineage for the complete array.
     * @return True only after successful publication.
     */
    [[nodiscard]] bool Apply(Mesh& mesh, ArrayMap* mapping = nullptr) const;

    /**
     * @brief Evaluates an isolated stage of a modifier stack.
     * @param work Private stage version, replaced only on success.
     * @return True for an accepted array.
     */
    [[nodiscard]] bool operator()(std::shared_ptr<Mesh>& work) const;
};

}

#endif
