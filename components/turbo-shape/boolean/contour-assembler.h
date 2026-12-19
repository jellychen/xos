/**
 * @file contour-assembler.h
 * @brief Constructs the vertex links of a solid as oriented contour fragments arrive.
 */

#ifndef TS_BOOLEAN_CONTOUR_ASSEMBLER_H
#define TS_BOOLEAN_CONTOUR_ASSEMBLER_H

#include "boundary.h"

#include <cstddef>
#include <stdexcept>

namespace XOS::TS::Detail {

/**
 * @brief A geometric weld would need multiple independent fans or an overloaded edge.
 */
class SingularWeld final : public std::domain_error {
public:

    /**
     * @brief Signals that the requested set cannot be one embedded manifold.
     */
    SingularWeld() : std::domain_error("Singular solid contact") {
    }
};

/**
 * @brief Joins paths in vertex links, admitting exactly one cycle at each occupied point.
 * @details Own one assembler for the lifetime of one clipping operation. The caller appends
 * welded indices to the pending ring. A ring is published only through AddFace.
 */
struct ContourAssembler {
    /**
     * @brief Reserves contiguous link and incidence arrays before emitting the first ring.
     * @param points Estimated number of welded points.
     * @param corners Estimated total number of corners in all fragments.
     */
    void Reserve(size_t points, size_t corners);

    /**
     * @brief Reserves a point strictly inside a retained polygon against a second surface fan.
     * @param point Weld table entry of a tangency without a perimeter edge.
     * @throws SingularWeld If a corner already occupies this point.
     */
    void ClaimInterior(int point);

    /**
     * @brief Consumes one oriented ring starting at the current end offset.
     * @param mesh Private boundary with a pending ring.
     * @throws std::domain_error On a degenerate ring or incompatible incidence.
     * @throws std::length_error If the corner index limit would be exceeded.
     */
    void AddFace(Boundary& mesh);

    /**
     * @brief Completes the assembly and removes points left unused by collapsed clips.
     * @param mesh Boundary built by this instance.
     * @throws std::domain_error When one or more link paths still have exposed endpoints.
     */
    void Finish(Boundary& mesh);

private:

    /**
     * @brief Finds the representative of a connected path in a vertex link.
     * @param corner Corner index from a ring under construction.
     * @return Root index after path compression.
     */
    int Root(int corner);

    /**
     * @brief Glues two free ends at the same point or closes its final cycle.
     * @param a Corner in the incoming ring.
     * @param b Opposing corner in a previously admitted ring.
     * @param point Shared original vertex index.
     * @throws SingularWeld If another disjoint fan already occupies this point.
     */
    void Join(int a, int b, int point);

    /**
     * @brief Per-point incidence head, unfinished path count and last face using the point.
     * A negative count seals the point against later fan insertion.
     */
    std::vector<int> heads_, paths_, last_;

    /**
     * @brief Per-corner union sizes, incidence chains and next indices in each ring.
     * A negative successor marks an edge already glued to its unique opposite side.
     */
    std::vector<int> parents_, chains_, next_;

    /**
     * @brief Number of unglued directed sides and occupied points respectively.
     */
    std::size_t open_     = 0;
    std::size_t occupied_ = 0;
};

}

#endif
