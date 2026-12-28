/**
 * @file planar-stitch.h
 * @brief Declares local working storage for sewing planar sheets.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_PLANAR_STITCH_H
#define TS_SOLID_HELD_PLANAR_STITCH_H

#include "held-sheet.h"

#include "solid/topo/planar-face.h"
#include "solid/topo/seam-line.h"

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Working copy of the trim loops, independent of all input snapshots.
 */
struct PlanarStitch {
    /**
     * @brief Maximum directed corners accepted by Body::FromFaces.
     */
    static constexpr std::size_t kMaxUses = 1u << 21;

    /**
     * @brief World positions in local numbering.
     */
    std::vector<glm::dvec3> points_;
    /**
     * @brief Planar supports and their directed rings, in input face order.
     */
    std::vector<PlanarFace> faces_;

    /**
     * @brief Whether a source walk had to turn to form the outward shell.
     */
    std::vector<unsigned char> turned_;
    /**
     * @brief Incident edge counts of free vertices, zero for interior vertices.
     */
    std::vector<std::uint32_t> degree_;

    /**
     * @brief Number of paired incident edges before each pass.
     */
    std::vector<std::uint32_t> paired_;

    /**
     * @brief Spatial bounds locked at entry to the current stitch pass.
     */
    std::array<glm::dvec3, 2> bounds_{};

    /**
     * @brief Vertex zones propagated across the two glue passes.
     */
    std::vector<double> radii_;

    /**
     * @brief Original trim points displaced by welding, keyed by face and vertex.
     */
    std::unordered_map<std::uint64_t, glm::dvec3> displaced_;

    /**
     * @brief Source parameters lost to rounding when subtracting the plane origin.
     */
    std::unordered_map<std::uint64_t, glm::dvec2> parameters_;

    /**
     * @brief Split spans indexed by owner and undirected edge until a side is selected.
     */
    std::map<std::pair<std::uint32_t, std::uint64_t>, SeamLine> lines_;

    /**
     * @brief Ordering of incident face corners after up to two vertex glue passes.
     */
    std::unordered_map<std::uint64_t, std::uint64_t> order_;

    /**
     * @brief Preserves original trims while applying the final vertex renumbering.
     * @param parent Surviving vertex for each source vertex.
     * @param compact New dense index for each survivor.
     * @param ranks Append order of each incoming vertex at its surviving vertex.
     * @return False on a collapsed face corner.
     */
    bool Remap(
        std::span<const std::uint32_t> parent,
        std::span<const std::uint32_t> compact,
        std::span<const std::uint32_t> ranks);

    /**
     * @brief Publishes the closed shell with its retained geometry.
     * @return Verified solid or a failed construction.
     */
    [[nodiscard]] Body Finish();

    /**
     * @brief First incident face and sense, with a sentinel for a paired edge.
     */
    std::unordered_map<std::uint64_t, std::pair<std::uint32_t, bool>> edges_;

    /**
     * @brief Identifies an undirected edge by the ordered pair of its endpoints.
     * @param a First corner.
     * @param b Next corner.
     * @return Packed key.
     */
    [[nodiscard]] static std::uint64_t Key(std::uint32_t a, std::uint32_t b) noexcept;

    /**
     * @brief Splits free segments and merges coincident free vertices.
     * @param tolerance Current pass distance.
     * @return False on invalid or excessive subdivision.
     */
    bool Weld(double tolerance);
};

/**
 * @brief Constructs one checked solid from independently owned planar sheets.
 * @param sheets Disjoint face selections.
 * @param tolerance Stitch distance or a nonpositive value for the native default.
 * @return Closed connected shell or invalid body.
 */
[[nodiscard]] Body StitchPlanes(std::span<const HeldSheet> sheets, double tolerance);

}

#endif
