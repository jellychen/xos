/**
 * @file incidence.h
 * @brief Shares oriented shell assembly between planar and parametric bodies.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_INCIDENCE_H
#define TS_SOLID_TOPO_INCIDENCE_H

#include "boundary.h"

#include <span>
#include <unordered_map>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Maps explicit identities or unordered endpoint pairs to dense edge indices within one
 * private candidate.
 */
using ShellEdges = std::unordered_map<std::uint64_t, std::uint32_t>;

/**
 * @brief Packs two unordered vertex indices for identity-based pairing.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @param id Explicit identity or zero to use the endpoint pair.
 * @return Unique key. The upper word of an endpoint pair cannot be the invalid index.
 */
[[nodiscard]] inline std::uint64_t
EdgeKey(std::uint32_t a, std::uint32_t b, std::uint32_t id = 0) noexcept {
    if (id) {
        return 0xffffffff00000000ULL | id;
    }
    return a < b ? (std::uint64_t(a) << 32) | b : (std::uint64_t(b) << 32) | a;
}

/**
 * @brief Appends a loop and pairs each oriented edge with at most one opposite use.
 * @param shell Candidate with the parent face already present.
 * @param ring Verified dense vertex indices.
 * @param uv Optional corner coordinates, computed later for tensor patch loops.
 * @param edges Candidate-wide identity table.
 * @param ids Optional explicit outgoing identities in ring order.
 * @return False for repeated or inconsistently oriented edges.
 */
[[nodiscard]] bool AddLoop(
    Boundary&                      shell,
    std::span<const std::uint32_t> ring,
    std::span<const glm::dvec2>    uv,
    ShellEdges&                    edges,
    std::span<const std::uint32_t> ids = {});
}

}

#endif
