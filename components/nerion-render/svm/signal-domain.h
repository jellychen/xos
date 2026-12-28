/**
 * @file signal-domain.h
 * @brief Describe the evaluation requirements shared by a node's outgoing links.
 */

#ifndef NXR_NERION_RENDER_SVM_SIGNAL_DOMAIN_H
#define NXR_NERION_RENDER_SVM_SIGNAL_DOMAIN_H

namespace XOS::Nerion::Detail {

/**
 * @brief Per-producer facts for choosing on-hit computation or UV sampling.
 * @details A live coordinate may still feed a separate texture through the
 * original immutable graph. No instruction addresses enter the node pool.
 */
struct SignalDomain {
    /**
     * @brief Operation with a register implementation.
     */
    bool numeric_{};

    /**
     * @brief Depends on a path event, geometry or shading direction.
     */
    bool hit_{};

    /**
     * @brief A consumer reads Generated from this coordinate node alongside its UV output.
     */
    bool generated_{};

    /**
     * @brief All spatial operands can run as shader instructions or sampled image views.
     */
    bool analytic_{};

    /**
     * @brief A numeric dependency reads one or more native texture channels.
     */
    bool image_{};

    /**
     * @brief Image or sky sample with explicit program coordinates, or a numeric consumer.
     */
    bool explicit_uv_{};

    /**
     * @brief Contains a discontinuous checker with a native sampler path.
     */
    bool checker_{};

    /**
     * @brief A downstream expression requested this value in registers.
     */
    bool live_{};

    /**
     * @brief At least one consumer needs the complete value before shading.
     */
    bool intermediate_{};
};

}

#endif
