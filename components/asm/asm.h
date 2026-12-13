/**
 * @file asm.h
 * @brief Publishes native instructions as move-only executable functions.
 */

#ifndef XOS_ASM_ASM_H
#define XOS_ASM_ASM_H

#include "opt/optimization.h"
#include "system-support.h"

#include <cstdint>
#include <initializer_list>
#include <span>
#include <type_traits>

namespace XOS::ASM {

struct Instruction;

/**
 * @brief Describes the outcome of publishing a function.
 */
enum class Status {
    /**
     * @brief The entry point is ready to call.
     */
    READY,
    /**
     * @brief The target or process policy prevents execution.
     */
    UNSUPPORTED,
    /**
     * @brief The input was empty or the operation was unknown.
     */
    INVALID_ARGUMENT,
    /**
     * @brief The system could not allocate the mapping.
     */
    OUT_OF_MEMORY,
    /**
     * @brief The instruction cache could not be synchronized.
     */
    CACHE_ERROR,
    /**
     * @brief Ownership has been transferred.
     */
    EMPTY
};

/**
 * @brief Selects a two-operand unsigned 32-bit function.
 */
enum class Op {
    /**
     * @brief Addition modulo 2 to the power of 32.
     */
    ADD,
    /**
     * @brief Left operand minus right operand with wraparound.
     */
    SUB,
    /**
     * @brief Bitwise intersection.
     */
    AND,
    /**
     * @brief Bitwise union.
     */
    OR,
    /**
     * @brief Bitwise exclusive or.
     */
    XOR
};

/**
 * @brief Native signature produced by Compile.
 */
using Binary = std::uint32_t(std::uint32_t, std::uint32_t);

/**
 * @brief Owns a single immutable mapping created from bytes or by Compile.
 * @details Concurrent calls require thread-safe code and a stable owner.
 * Finish all calls before replacing or destroying the owner.
 */
class Code {
public:

    /**
     * @brief Represents an unsupported instruction set without allocating memory.
     */
    Code() noexcept = default;

    /**
     * @brief Copies a complete native function into private executable storage.
     * @param bytes Trusted position-independent instructions for the host ABI.
     * @details Input is borrowed only during this call. No instruction validation is performed.
     */
    explicit Code(std::span<const std::uint8_t> bytes) noexcept;

    /**
     * @brief Releases the mapping after the last caller has returned.
     */
    ~Code();

    /**
     * @brief Transfers ownership without moving instructions.
     * @param other Owner left empty.
     */
    Code(Code&& other) noexcept;

    /**
     * @brief Replaces the current mapping.
     * @param other Owner left empty unless assigning to itself.
     * @return This owner.
     */
    Code& operator=(Code&& other) noexcept;

    /**
     * @brief Reports whether the mapping can be called.
     * @return READY on success or a specific failure.
     */
    [[nodiscard]] Status GetStatus() const noexcept {
        return status_;
    }

    /**
     * @brief Reports the native instruction size excluding allocation page padding.
     * @return Published byte count, or zero without a ready entry.
     */
    [[nodiscard]] std::size_t GetSize() const noexcept {
        return status_ == Status::READY ? size_ : 0;
    }

    /**
     * @brief Borrows the first instruction as a native function.
     * @return A callable pointer valid until release, or null on failure.
     * @pre Signature must match the complete native calling convention.
     */
    template <typename Signature>
        requires std::is_function_v<Signature>
    [[nodiscard]] Signature* Entry() const& noexcept {
        return reinterpret_cast<Signature*>(GetAddress());
    }

    /**
     * @brief Prevents borrowing from a temporary owner.
     */
    template <typename Signature>
    Signature* Entry() const&& = delete;

private:

    /**
     * @brief Allows the encoder to report scratch allocation failures.
     * @param operations Instructions in execution order.
     * @return Published code or an error.
     */
    friend Code Compile(std::span<const Op> operations) noexcept;

    /**
     * @brief Carries validation and layout failures to the caller.
     * @param program Trusted instruction stream.
     * @param level Per-compilation optimization policy.
     * @return A native function or a precise error status.
     */
    friend Code CompileFunction(std::span<const Instruction> program, Optimization level) noexcept;

    /**
     * @brief Applies ABI entry tagging after publication.
     * @return The callable address or null.
     */
    [[nodiscard]] void* GetAddress() const noexcept;

    /**
     * @brief Base address, original byte count and publication state.
     */
    void*       base_   = nullptr;
    std::size_t size_   = 0;
    Status      status_ = Status::UNSUPPORTED;
};

/**
 * @brief Emits and publishes a leaf function with the Binary signature.
 * @param op Integer operation to perform.
 * @return Owner with a callable Entry<Binary>() or a failure status.
 */
[[nodiscard]] Code Compile(Op op) noexcept;

/**
 * @brief Folds operations into the left operand, reusing the right operand.
 * @param operations Nonempty sequence borrowed during compilation.
 * @return One native function or a failure status.
 */
[[nodiscard]] Code Compile(std::span<const Op> operations) noexcept;

/**
 * @brief Accepts a literal instruction sequence such as {Op::ADD, Op::XOR}.
 * @param operations Nonempty sequence borrowed for this call.
 * @return One native function or a failure status.
 */
[[nodiscard]] Code Compile(std::initializer_list<Op> operations) noexcept;

}

#endif
