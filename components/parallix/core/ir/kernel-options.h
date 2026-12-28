/**
 * @file kernel-options.h
 * @brief Configure graph compilation independently for each kernel.
 */

#ifndef PARALLIX_CORE_IR_KERNEL_OPTIONS_H
#define PARALLIX_CORE_IR_KERNEL_OPTIONS_H

#include <cstdint>
#include <optional>

namespace XOS::Parallix {

/**
 * @brief Select the scalar math contract when recording a kernel.
 */
enum class MathMode {
    /**
     * @brief Lower functions to the shared expressions used by general devices.
     */
    PORTABLE,

    /**
     * @brief Use host math library calls as in Warp CPU. Reject non-CPU targets.
     */
    WARP_CPU
};

/**
 * @brief Share recording options between node and instruction-list frontends.
 */
struct KernelOptions {
    /**
     * @brief Leave empty to infer the block width from the recorded operations.
     */
    std::optional<std::int64_t> block_size_{};

    /**
     * @brief Select the numerical contract before optional optimization.
     */
    MathMode math_ = MathMode::PORTABLE;

    /**
     * @brief Enable optional IR passes after validation, differentiation and required lowering.
     */
    bool optimize_ = true;
};

}  // namespace XOS::Parallix

#endif
