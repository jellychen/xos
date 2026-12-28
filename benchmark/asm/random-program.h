/**
 * @file random-program.h
 * @brief Builds reproducible register programs and owns all mutable test operands.
 */

#ifndef XOS_BENCHMARK_ASM_RANDOM_PROGRAM_H
#define XOS_BENCHMARK_ASM_RANDOM_PROGRAM_H

#include "asm/assembler.h"

#include <array>
#include <atomic>

namespace XOS::ASM::Benchmark {

/**
 * @brief Number of contiguous public operations, including the last vector division.
 */
inline constexpr unsigned kOperations = unsigned(Opcode::V_FDIV) + 1;

/**
 * @brief Observable effects of one invocation, copied back before each replay.
 * @details The two ordinary pointers may overlap. Atomic accesses always use a
 * separate live object of the exact operand type and alignment.
 */
struct Effects {
    /**
     * @brief Byte ranges with untouched space surrounding each possible vector store.
     */
    alignas(64) std::array<std::uint8_t, 192> bytes_{};

    /**
     * @brief Properly typed storage for the four supported atomic widths.
     */
    alignas(std::atomic_ref<std::uint8_t>::required_alignment) std::uint8_t byte_   = 0;
    alignas(std::atomic_ref<std::uint16_t>::required_alignment) std::uint16_t half_ = 0;
    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t word_ = 0;
    alignas(std::atomic_ref<Word>::required_alignment) Word full_                   = 0;

    /**
     * @brief Ordered callback arguments and the number of calls made during this invocation.
     */
    std::array<std::array<Word, 4>, 2> calls_{};
    unsigned                           count_ = 0;

    /**
     * @brief Compares observable fields without inspecting alignment padding.
     * @param other Reference effects from the unoptimized program.
     * @return True when all bytes, atomic values and callback arguments agree.
     */
    [[nodiscard]] bool operator==(const Effects& other) const noexcept = default;
};

/**
 * @brief Constructs one self-contained, terminating program indexed by its replay number.
 * @details The builder owns instruction storage until destruction. External addresses
 * refer to the stable working copy supplied by the caller of Generate.
 */
class RandomProgram {
public:

    /**
     * @brief Generates one program with a guaranteed reachable operation and random dependencies.
     * @param index Unique program number, independent of worker scheduling.
     * @param memory Live working storage kept at the same address through all replays.
     * @param args Four ABI arguments initialized for this program.
     * @return Borrowed program, empty on builder overflow.
     */
    [[nodiscard]] std::span<const Instruction>
    Generate(Word index, Effects& memory, std::array<Word, 4>& args) noexcept;

private:

    /**
     * @brief Advances the deterministic stream for the current case.
     * @return A mixed word used for operands and instruction selection.
     */
    [[nodiscard]] Word Next() noexcept;

    /**
     * @brief Builds a scalar dependency chain with aliases and occasional high registers.
     * @param length Number of randomly chosen arithmetic steps.
     */
    void Chain(unsigned length) noexcept;

    /**
     * @brief Adds a rewrite opportunity or a deliberately invalid near match.
     * @param atomic True when argument three is reserved for a typed atomic object.
     */
    void Pattern(bool atomic) noexcept;

    /**
     * @brief Constructs a bounded loop or conditional region without skipping the anchor.
     */
    void Control() noexcept;

    /**
     * @brief Places a floating operation between integer computations.
     * @param op Requested scalar operation.
     */
    void Floating(Opcode op) noexcept;

    /**
     * @brief Constructs valid vector groups, including overlapping results.
     * @param op Requested vector operation.
     */
    void Vector(Opcode op) noexcept;

    /**
     * @brief Emits the designated operation, preserving all inputs required for replay.
     * @param op Public opcode selected for this case.
     */
    void Anchor(Opcode op) noexcept;

    /**
     * @brief Per-case random state and fixed bound on instruction storage.
     */
    Word           state_ = 0;
    Assembler<128> code_;
};

/**
 * @brief Records an external call in the current worker's effects object.
 * @param a First callback argument.
 * @param b Second callback argument.
 * @param c Third callback argument.
 * @param d Fourth callback argument.
 * @return A deterministic value affected by all four arguments and call order.
 */
[[nodiscard]] Word RecordCall(Word a, Word b, Word c, Word d) noexcept;

}

#endif
