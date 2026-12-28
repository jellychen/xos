/**
 * @file assembly-history.h
 * @brief Carries a checked one-operand provenance table.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLY_HISTORY_H
#define TS_SOLID_HELD_ASSEMBLY_HISTORY_H

#include "assembly-edge-history.h"
#include "assembly-face-history.h"

#include <optional>
#include <span>

namespace XOS::TS::Solid {

/**
 * @brief Histories indexed by the final body's face and edge indices.
 */
struct AssemblyHistory {
    /**
     * @brief Face transitions and edge origins in canonical order.
     */
    std::vector<AssemblyFaceHistory> faces_;
    std::vector<AssemblyEdgeHistory> edges_;
};

class HeldBody;
struct AssembledBody;
struct BodyAssembly;

namespace Detail {

/**
 * @brief Traces roots of surviving edges and new intersections of independent faces.
 * @param assembly Original slots before canonical numbering.
 * @param from Single source operand supplying history limits.
 * @param faces Histories of retained faces in assembly order.
 * @param result Canonical indices and checked output.
 * @return Valid history, empty if an origin is outside its operand.
 */
[[nodiscard]] std::optional<AssemblyHistory> TraceAssembly(
    const BodyAssembly&                  assembly,
    const HeldBody&                      from,
    std::span<const AssemblyFaceHistory> faces,
    const AssembledBody&                 result);

}

}

#endif
