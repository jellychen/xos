/**
 * @file topology.h
 * @brief Define the object-local polygon cage and immutable subdivision results.
 */

#ifndef APP_SR3D_MODEL_TOPOLOGY_H
#define APP_SR3D_MODEL_TOPOLOGY_H

#include "loader.h"
#include <glm/vec3.hpp>
#include <span>
#include <vector>
#include <stop_token>

#include "cage.h"

#include "mesh-version.h"

namespace XOS::Sr3d::Detail {

/** @brief Build exact control polygons without seam welding, dropping faces or splitting fans. */
[[nodiscard]] std::shared_ptr<TS::Surface::Mesh> EditSurface(const Cage& data);


/**
 * @brief Highest selectable live level. Stored level-six projects remain readable.
 */
inline constexpr int kMaxPreviewLevel = 5;

/**
 * @brief Maximum number of quads allocated by one subdivision pass.
 */
inline constexpr std::size_t kSubdivisionQuadLimit = 1500000;

/**
 * @brief Check the subdivision budget before allocating the next quad layer.
 * @param corners Number of source polygon corners.
 * @param level Requested number of Catmull-Clark iterations.
 * @return True for a safe preview or for level zero.
 */
[[nodiscard]] constexpr bool FitsSubdivision(std::size_t corners, int level) noexcept {
    if (level < 0 || level > 6) {
        return false;
    }
    for (int i = 0; i < level; ++i) {
        if (corners > kSubdivisionQuadLimit) {
            return false;
        }
        corners *= 4;
    }
    return true;
}

/**
 * @brief Independent actions shared by the command palette and mesh worker.
 */
enum class MeshAction {
    /** @brief Re-evaluate the current control cage. */
    PREVIEW,
    /** @brief Replace the cage with its subdivided surface. */
    APPLY,
    /** @brief Reflect the retained side across the local origin. */
    MIRROR,
    /** @brief Remove selected topology. */
    REMOVE,
    /** @brief Move selected elements along a local axis. */
    MOVE,
    /** @brief Merge selected vertices or adjacent faces. */
    MERGE,
    /** @brief Connect two vertices. */
    CONNECT,
    /** @brief Move selected vertices along their normals. */
    OFFSET,
    /** @brief Chamfer the selected elements. */
    BEVEL,
    /** @brief Bisect edges or split faces around their centers. */
    SPLIT,
    /** @brief Dissolve edges. */
    DISSOLVE,
    /** @brief Remove unnecessary coplanar edges. */
    COPLANAR,
    /** @brief Collapse the selection. */
    COLLAPSE,
    /** @brief Flip a triangle diagonal. */
    FLIP,
    /** @brief Bridge open loops. */
    BRIDGE,
    /** @brief Create a selected face offset with walls. */
    EXTRUDE,
    /** @brief Create an inset region. */
    INSET,
    /** @brief Make selected vertices coplanar. */
    PLANAR,
    /** @brief Regularize face perimeters. */
    CIRCLE,
    /** @brief Triangulate the selection. */
    TRIANGULATE,
    /** @brief Duplicate a face patch. */
    EXTRACT,
    /** @brief Add wall thickness. */
    SOLIDIFY,
    /** @brief Insert one positioned cut or multiple evenly spaced cuts. */
    RING_CUT,
    /** @brief Select every component in the current domain. */
    ALL,
    /** @brief Toggle the entire selection. */
    INVERT,
    /** @brief Expand to adjacent elements. */
    GROW,
    /** @brief Contract the selection. */
    SHRINK,
    /** @brief Select connected components. */
    LINKED,
    /** @brief Select open boundaries. */
    BOUNDARY,
    /** @brief Continue across opposite sides of quads. */
    RING,
    /** @brief Continue through valence-four vertices. */
    LOOP,
    /** @brief Select the fewest hops between two components. */
    PATH
};

/**
 * @brief Pack an undirected edge using the sorted endpoint ids.
 * @param a First vertex.
 * @param b Second vertex.
 * @return Stable edge key independent of the halfedge orientation.
 */
inline std::uint64_t EdgeId(std::uint32_t a, std::uint32_t b) {
    return a < b ? (std::uint64_t(a) << 32) | b : (std::uint64_t(b) << 32) | a;
}

/**
 * @brief Sorted unique vertex, packed edge, or polygon ids in a single domain.
 */
using PartIds = std::vector<std::uint64_t>;

/** @brief Expand selected boundaries or promote only complete edges and polygons. */
[[nodiscard]] PartIds ConvertSelection(const Cage& cage, int from, int to, const PartIds& ids);

/**
 * @brief Resolve a handle at the local selection bounds center, oriented by unit normals.
 * @param cage Retained polygon cage.
 * @param domain Vertex, edge or face mode.
 * @param parts Sorted selection identifiers.
 * @param center Local bounds center.
 * @param normal Unit direction with stable fallback for cancelling sides.
 * @param vertexLimit Optional safe drag distance from the vertex bevel kernel.
 * @return Whether every selected element has a valid position.
 */
[[nodiscard]] bool SelectionAxis(
    const Cage&    cage,
    int            domain,
    const PartIds& parts,
    glm::vec3&     center,
    glm::vec3&     normal,
    float*         vertexLimit = nullptr);

/**
 * @brief Copyable options for one isolated edit.
 */
struct MeshRequest {
    MeshAction action_       = MeshAction::PREVIEW;
    int        domain_       = 0;
    int        axis_         = 0;
    bool       positive_     = true;
    float      amount_       = 1;
    float      tolerance_    = .0001f;
    int        level_        = 0;
    int        segments_     = 1;
    float      cut_position_ = .5f;
    PartIds    selected_;
    bool       smooth_     = false;
    bool       individual_ = false;
};

/**
 * @brief Preserve the source polygons when they match the centered render positions.
 * @param cage Centered positions and triangle fallback.
 * @param source Original polygon buffers.
 */
void ReadPolygons(Cage& cage, const TS::Soup& source);

/**
 * @brief Tessellate only the highlighted faces using the display mesh's polygon rules.
 * @param cage Source control mesh.
 * @param faces Visible selection ids.
 * @return A lightweight overlay or null if tessellation failed.
 */
[[nodiscard]] std::shared_ptr<const Nerion::Geometry> HighlightFaces(
    const Cage&                    cage,
    std::span<const std::uint64_t> faces);

/**
 * @brief Evaluate an isolated candidate without mutating the current object.
 * @param original Last accepted control mesh.
 * @param request Domain and operation settings.
 * @param stop Window shutdown signal.
 * @param output Optional selection expressed in the new cage after a successful operation.
 * @return A complete version or null on cancellation or rejected geometry.
 */
[[nodiscard]] std::shared_ptr<const MeshVersion> EvaluateMesh(
    const std::shared_ptr<const Cage>& original,
    const MeshRequest&                 request,
    std::stop_token                    stop   = {},
    PartIds*                           output = nullptr);

/**
 * @brief Compute an ordered selection without modifying geometry.
 * @param cage Immutable polygon source.
 * @param request Selection operator and seed components.
 * @return Unique sorted component ids.
 */
[[nodiscard]] PartIds SelectParts(const Cage& cage, const MeshRequest& request);

}
#endif
