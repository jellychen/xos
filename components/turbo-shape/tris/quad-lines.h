/**
 * @file quad-lines.h
 * @brief Traces the integer isoline graph of a rotational grid before forming polygons.
 */

#ifndef TS_TRIS_QUAD_LINES_H
#define TS_TRIS_QUAD_LINES_H

#include "quad-atlas.h"

#include <unordered_map>
#include <unordered_set>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Holds a transient chart intersection graph with triangle provenance.
 * @details Every graph is private to one extraction. Positions are in model units.
 */
struct GridLines {
    using Address = std::array<int64_t, 3>;
    using Label   = std::array<int, 4>;
    using Ring    = std::vector<Index>;
    using Links   = std::unordered_map<Index, std::unordered_set<Index>>;

    /**
     * @brief Borrowed solved charts, intersection coordinates and originating triangles.
     */
    const Atlas&     atlas_;
    std::vector<Vec> points_;
    Ring             source_;

    /**
     * @brief Hashes quantized positions without altering the first sample chosen at each key.
     */
    class AddressHash {
    public:

        /**
         * @brief Mixes all three signed spatial coordinates.
         * @param p Quantized model coordinates.
         * @return Lookup hash, with full equality checked by the table.
         */
        [[nodiscard]] size_t operator()(const Address& p) const noexcept {
            const auto key = uint64_t(p[0]) * 0x9e3779b97f4a7c15ULL ^
                             uint64_t(p[1]) * 0xbf58476d1ce4e5b9ULL ^
                             uint64_t(p[2]) * 0x94d049bb133111ebULL;
            return size_t(key ^ (key >> 32));
        }
    };

    /**
     * @brief Number and exclusive-or of neighbors per sample until junction tracing.
     */
    Ring degree_, adjacent_;

    /**
     * @brief Position welding table, undirected edge labels and neighboring graph nodes.
     * @details A label stores the source triangle, axis, integer level and direction mask.
     */
    std::unordered_map<Address, Index, AddressHash> nodes_;
    std::unordered_map<uint64_t, Label>             labels_;
    Links                                           graph_;

    /**
     * @brief Creates an empty graph for the supplied charts.
     * @param atlas Parameterized island, borrowed until polygon generation completes.
     */
    explicit GridLines(const Atlas& atlas) : atlas_(atlas) {
    }

    /**
     * @brief Intersects both families of lines with the source triangles.
     * @return True if the graph contains finite, connected edges.
     */
    [[nodiscard]] bool Trace();

    /**
     * @brief Extends single-ended isolines at cones to a nearby junction.
     * @return Number of reconnected cones.
     */
    size_t ContinueLines();

    /**
     * @brief Removes degree-two samples, tiny edges, triangular cycles and open branches.
     */
    void Simplify();

    /**
     * @brief Traces consistently oriented closed rings, preferring quadrilaterals.
     * @param polygons Extracted cycles indexed into the graph positions.
     */
    void Cells(std::vector<Ring>& polygons) const;

private:

    /**
     * @brief Finds the chart junction at a world-space position.
     * @param p Position in input units.
     * @param face Source triangle.
     * @return Existing or newly inserted node.
     */
    Index Insert(Vec p, Index face);

    /**
     * @brief Adds an undirected edge with the original chart's line identity.
     * @param a First graph node.
     * @param b Second graph node.
     * @param info Original face, coordinate and level.
     */
    void Connect(Index a, Index b, Label info);
};
}

#endif
