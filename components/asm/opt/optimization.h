/**
 * @file optimization.h
 * @brief Selects the portable optimization passes for one compilation.
 */

#ifndef XOS_ASM_OPT_OPTIMIZATION_H
#define XOS_ASM_OPT_OPTIMIZATION_H

#include <cstdint>

namespace XOS::ASM {

/**
 * @brief Per-program policy. Omitting the level preserves the original instruction stream.
 */
enum class Optimization : std::uint8_t {
    /**
     * @brief Validate and emit directly without optimizer storage or passes.
     */
    NONE,
    /**
     * @brief Fold known integer expressions and remove trivial instructions.
     */
    FAST,
    /**
     * @brief Also propagate copies, eliminate dead results and reuse scalar registers.
     */
    BALANCED,
    /**
     * @brief Also reuse expressions and analyze branches, reachability and loop liveness.
     */
    AGGRESSIVE
};

}

#endif
