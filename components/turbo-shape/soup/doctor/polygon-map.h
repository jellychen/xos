/**
 * @file polygon-map.h
 * @brief Tracks original polygon slots through orientation, splitting and repair.
 */

#ifndef TS_SOUP_DOCTOR_POLYGON_MAP_H
#define TS_SOUP_DOCTOR_POLYGON_MAP_H

#include "arena.h"
#include "doctor.h"
#include "polygon.h"

#include <array>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Phase-local cyclic ring lookup shared by import and checked triangulation.
 */
using RingIndex = std::pmr::vector<uint64_t>;

/**
 * @brief Computes a power-of-two extent with at least one empty probing slot.
 * @param count Maximum number of distinct rings in this phase.
 * @return Slot count for a load factor at most two thirds.
 */
[[nodiscard]] size_t RingCapacity(size_t count) noexcept;

/**
 * @brief Temporary working mesh. All source ids refer to the unmodified Soup.
 */
struct PolygonMap {
    /**
     * @brief Backing pages for imported rings, destroyed after every borrowed corner buffer.
     */
    std::optional<Arena> rings_;

    /**
     * @brief Editable model-space positions, including split fan copies.
     */
    std::vector<glm::vec3> points_;

    /**
     * @brief Live output polygons. A split may yield several rings from one owner.
     */
    std::vector<Polygon> polygons_;

    /**
     * @brief Original vertex for each point, or UINT32_MAX for an intersection point.
     */
    std::vector<uint32_t> source_vertices_;

    /**
     * @brief Original face number for each owner, independent of current polygon order.
     */
    std::vector<uint32_t> source_faces_;

    /**
     * @brief Physical slots of retained source corners in original winding order.
     */
    std::vector<uint32_t> corners_;

    /**
     * @brief Start of each source ring in corners_, followed by the end offset.
     */
    std::vector<uint32_t> offsets_;

    /**
     * @brief Original first UV per polygon for padded and tightly packed charts.
     */
    std::vector<uint32_t> uv_starts_;

    /**
     * @brief Effective minimum edge length and face altitude in model units.
     */
    double length_ = 0.;

    /**
     * @brief Per-vertex length floors for assemblies. Empty for one connected component.
     */
    std::vector<double> lengths_;

    /**
     * @brief Looks up the component threshold for an original or separated vertex.
     * @param vertex Working vertex number.
     * @return Local length floor or the conservative common floor for new cut points.
     */
    [[nodiscard]] double Length(uint32_t vertex) const noexcept;

    /**
     * @brief Effective polygon area floor in squared model units.
     */
    double area_ = 0.;

    /**
     * @brief Working corners of the temporary cap triangle containing a new cut point.
     */
    std::unordered_map<uint32_t, std::array<uint32_t, 3>> cap_samples_;

    /**
     * @brief Other source triangle supplying a corner after a coplanar diagonal change.
     */
    std::unordered_map<uint32_t, uint32_t> paired_charts_;

    /**
     * @brief Checks raw ranges and records UV offsets without normalizing a single ring.
     * @param soup Original buffers to triangulate.
     * @return False on invalid positions, missing storage or unsupported attribute lengths.
     */
    [[nodiscard]] bool ReadLayout(const Soup& soup);

    /**
     * @brief Cancels exact out-and-back walks in the last imported ring.
     * @param indices Original corner-to-vertex map.
     * @param begin First working corner of this source ring.
     * @param face Original face number for chart alignment.
     * @return Number of redundant corners removed from the working stream.
     */
    size_t TrimSpurs(std::span<const uint32_t> indices, size_t begin, uint32_t face);

    /**
     * @brief Finds a cyclic copy or registers the ring at the specified offset.
     * @param indices Source indices addressed through the validated corner slots.
     * @param face Current ring number in the working layout.
     * @param index Table of previously closed rings in this map.
     * @return First matching ring id and whether its winding is opposite.
     */
    [[nodiscard]] std::pair<uint32_t, bool>
    IndexRing(std::span<const uint32_t> indices, uint32_t face, RingIndex& index) const;

    /**
     * @brief Imports all usable faces, separating disconnected fans without moving coordinates.
     * @param soup Immutable input buffers.
     * @param report Diagnostics on original indices.
     * @param options Model-space length and area thresholds.
     * @param slivers Sorted ids of redundant strips certified on a private retry.
     * @return False for unreadable or unrepresentable incidence.
     */
    [[nodiscard]] bool Build(
        const Soup&               soup,
        Report&                   report,
        const Options&            options,
        std::span<const uint32_t> slivers = {});

    /**
     * @brief Exports final indexed polygons and transfers supported attributes.
     * @param source Immutable input.
     * @param target New private buffers.
     * @param changes Receives changed original polygon ids.
     * @return False if a polygon or attribute cannot be recovered.
     */
    [[nodiscard]] bool Pack(const Soup& source, Soup& target, Report& changes) const;
};

/**
 * @brief Removes paired interior patches only when the whole perimeter has exterior support.
 * @param indices Source vertex indices.
 * @param duplicates Unique ring ids paired with reverse-copy flags.
 * @param map Working source slots to compact after patch classification.
 * @param report Receives raw excess incidence before any removal.
 */
void RemoveWalls(
    std::span<const uint32_t> indices,
    const std::vector<Edge>&  duplicates,
    PolygonMap&               map,
    Report&                   report);

}

#endif
