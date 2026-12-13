/**
 * @file storage.h
 * @brief Owns a private instruction copy for one optimized native compilation.
 */

#ifndef XOS_ASM_OPT_STORAGE_H
#define XOS_ASM_OPT_STORAGE_H

#include "../asm.h"
#include "../instruction.h"

#include <array>
#include <memory>
#include <optional>

namespace XOS::ASM::Detail {

/**
 * @brief Holds short rewrites inline, allocating a separate buffer only for large functions.
 */
class Storage {
public:

    /**
     * @brief Validates an input and optionally replaces the view with private optimized slots.
     * @param program Borrowed input. On success the view remains valid while storage is alive.
     * @param targets Initially empty owner of the final resolved branches.
     * @param level Policy for this compilation. NONE leaves the input view unchanged.
     * @return READY, INVALID_ARGUMENT or OUT_OF_MEMORY.
     */
    [[nodiscard]] Status Prepare(
        std::span<const Instruction>&   program,
        std::unique_ptr<std::size_t[]>& targets,
        Optimization                    level) noexcept;

private:

    /**
     * @brief Disengaged on the default path. Large programs use the array owner instead.
     */
    static constexpr std::size_t                             inline_capacity_ = 64;
    std::optional<std::array<Instruction, inline_capacity_>> local_;
    std::unique_ptr<Instruction[]>                           heap_;
};

}

#endif
