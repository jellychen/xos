/**
 * @file compile.cc
 * @brief Encodes register-only leaf functions for the host calling convention.
 */

#include "asm.h"

#include "arch/select.h"
#include "platform.h"

#include <cstddef>
#include <limits>
#include <memory>
#include <new>

namespace XOS::ASM {
namespace {

/**
 * @brief Hands the finished instruction stream to the system memory implementation.
 * @param operations Validated instructions to encode.
 * @param output Temporary buffer reserved by Compile.
 * @return Executable owner or an unavailable entry.
 */
[[nodiscard]] Code Publish(std::span<const Op> operations, std::uint8_t* output) noexcept {
    /*
     * An empty result means the CPU or ABI has no compatible encoder.
     */
    const auto bytes = Detail::Encode(operations, output);
    return bytes.empty() ? Code{} : Platform::Allocate(bytes);
}

}

/**
 * @brief Validates the complete sequence before allocating or executing code.
 * @param operations Operations in accumulator order.
 * @return Published owner or a failure with no callable entry.
 */
Code Compile(std::span<const Op> operations) noexcept {
    if (operations.empty()) {
        return Code(std::span<const std::uint8_t>{});
    }
    for (auto operation : operations) {
        if (operation < Op::ADD || operation > Op::XOR) {
            return Code(std::span<const std::uint8_t>{});
        }
    }

    /*
     * All backends use at most four bytes per operation and sixteen bytes
     * of fixed framing. Keep short expressions entirely on the stack.
     */
    std::uint8_t local[128];
    if (operations.size() <= (sizeof(local) - 16) / 4) {
        return Publish(operations, local);
    }

    /*
     * Guard the byte count before allocating scratch space for longer programs.
     */
    Code failure;
    failure.status_ = Status::OUT_OF_MEMORY;
    if (operations.size() > (std::numeric_limits<std::size_t>::max() - 16) / 4) {
        return failure;
    }

    /*
     * Only the sealed mapping survives compilation.
     */
    std::unique_ptr<std::uint8_t[]> scratch(new (std::nothrow)
                                                std::uint8_t[operations.size() * 4 + 16]);
    if (!scratch) {
        return failure;
    }
    return Publish(operations, scratch.get());
}

/**
 * @brief Compiles a single operation through the sequence encoder.
 * @param op Operation to emit.
 * @return Native binary function or a failure.
 */
Code Compile(Op op) noexcept {
    return Compile(std::span<const Op>(&op, 1));
}

/**
 * @brief Borrows a literal list for the duration of compilation.
 * @param operations Instructions in execution order.
 * @return Native binary function or a failure.
 */
Code Compile(std::initializer_list<Op> operations) noexcept {
    return Compile(std::span<const Op>(operations));
}

}
