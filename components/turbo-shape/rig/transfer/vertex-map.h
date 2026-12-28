/**
 * @file vertex-map.h
 * @brief Carries editable mesh correspondence across topology changes.
 */

#ifndef TS_RIG_TRANSFER_VERTEX_MAP_H
#define TS_RIG_TRANSFER_VERTEX_MAP_H

#include "source.h"
#include "soup/soup.h"

#include <span>
#include <vector>

namespace XOS::TS::Rig {

/**
 * @brief Builds one convex combination per target vertex in target order.
 * @details Construct with the exact rest version obtained from Session::Rest, even if
 * the editor uses an independent mutable copy. Failed appends leave existing rows intact.
 */
class VertexMap final {
public:

    /**
     * @brief Starts an empty map tied to a particular immutable rest version.
     * @param rest Source borrowed only to capture its identity and vertex count.
     */
    explicit VertexMap(const Soup& rest);

    /**
     * @brief Appends unchanged vertices in order, useful before extrusion or cuts.
     * @return False unless the map was empty.
     */
    [[nodiscard]] bool Identity();

    /**
     * @brief Copies one source row, including explicit zero entries.
     * @param vertex Original vertex index.
     * @return False for an invalid source.
     */
    [[nodiscard]] bool Copy(uint32_t vertex);

    /**
     * @brief Interpolates a point on an original edge.
     * @param first Start vertex.
     * @param second End vertex.
     * @param t Fraction along the edge in [0, 1].
     * @return False for invalid endpoints or fraction.
     */
    [[nodiscard]] bool Edge(uint32_t first, uint32_t second, double t);

    /**
     * @brief Appends arbitrary face, weld or refinement coefficients.
     * @param sources Borrowed nonempty row summing to one within rounding tolerance.
     * @return False for nonfinite, negative, unnormalized or out-of-range sources.
     */
    [[nodiscard]] bool Blend(std::span<const Source> sources);

    /**
     * @brief Queries an individual stencil.
     * @param vertex Destination index.
     * @return Borrowed row valid until the next append, or empty for a missing row.
     */
    [[nodiscard]] std::span<const Source> Row(uint32_t vertex) const noexcept;

    /**
     * @brief Checks version identity and complete target coverage.
     * @param rest Current rest mesh.
     * @param count Destination vertex count.
     * @return True only for an exact match.
     */
    [[nodiscard]] bool Matches(const Soup& rest, size_t count) const noexcept;

private:

    /**
     * @brief UID and vertex capacity captured before editing.
     */
    uint64_t version_;
    size_t   count_;

    /**
     * @brief Packed variable-length stencils delimited by prefix sums.
     */
    std::vector<size_t> offsets_{0};
    std::vector<Source> sources_;
};

}

#endif
