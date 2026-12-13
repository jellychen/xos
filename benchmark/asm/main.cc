/**
 * @file main.cc
 * @brief Exercises publication, ownership and native unsigned arithmetic.
 */

#include "asm/asm.h"
#include "asm/platform.h"

#include <cstdio>
#include <utility>

using namespace XOS::ASM;

/**
 * @brief Checks all emitted operations, including wraparound and operand order.
 * @param argc Argument count including the program name.
 * @param argv Supply a second argument to require native execution.
 * @return Zero when the selected backend meets its contract.
 */
int main(int argc, char** argv) {
    /*
     * Invalid inputs must never expose a callable address.
     */
    Code empty = Platform::Allocate({});
    if (empty.GetStatus() != Status::INVALID_ARGUMENT || empty.Entry<Binary>() ||
        Compile(static_cast<Op>(99)).GetStatus() != Status::INVALID_ARGUMENT) {
        return 1;
    }

    /*
     * Keep separate mappings alive during replacement to exercise both moves.
     */
    const auto support = IsCurrentSystemSupported();
#if defined(XOS_ASM_STUB) || defined(__EMSCRIPTEN__) || defined(__wasi__)
    if (support != XOS::SystemSupport::UNSUPPORTED) {
        return 10;
    }
#endif
    Code owner;
    for (auto op : {Op::ADD, Op::SUB, Op::AND, Op::OR, Op::XOR}) {
        Code original = Compile(op);
        Code moved(std::move(original));
        owner = std::move(moved);
        if (original.Entry<Binary>() || moved.Entry<Binary>() ||
            moved.GetStatus() != Status::EMPTY || original.GetStatus() != Status::EMPTY) {
            return 2;
        }

        /*
         * A policy refusal must be observable without calling a null pointer.
         */
        auto function = owner.Entry<Binary>();
        if (owner.GetStatus() == Status::UNSUPPORTED) {
            if (function || argc > 1 || support == XOS::SystemSupport::SUPPORTED) {
                return 3;
            }
            std::puts("UNSUPPORTED");
            continue;
        }
#if defined(XOS_ASM_STUB)
        return 4;
#endif
        if (support == XOS::SystemSupport::UNSUPPORTED || !function ||
            owner.GetStatus() != Status::READY) {
            return 5;
        }

        /*
         * Cross every pair of boundary values and complementary bit patterns.
         */
        constexpr std::uint32_t kValues[] = {
            0u, 1u, 7u, 35u, 0xffffffffu, 0x80000000u, 0x55555555u, 0xaaaaaaaau};
        for (auto left : kValues) {
            for (auto right : kValues) {
                /*
                 * The reference table follows the public opcode order.
                 */
                const std::uint32_t expected[] = {
                    left + right, left - right, left & right, left | right, left ^ right};
                if (function(left, right) != expected[static_cast<unsigned>(op)]) {
                    std::fprintf(
                        stderr, "%s failed operation %u\n", argv[0], static_cast<unsigned>(op));
                    return 6;
                }
            }
        }
        std::puts("READY");
    }
    /*
     * Exercise literal sequences, invalid tails and scratch storage beyond one page.
     */
    if (Compile({Op::ADD, static_cast<Op>(99)}).GetStatus() != Status::INVALID_ARGUMENT ||
        Compile(std::span<const Op>{}).GetStatus() != Status::INVALID_ARGUMENT) {
        return 7;
    }
    Code expression      = Compile({Op::ADD, Op::XOR});
    Op   additions[5000] = {};
    Code repeated        = Compile(additions);
    if (owner.GetStatus() == Status::UNSUPPORTED) {
        return expression.GetStatus() == Status::UNSUPPORTED &&
                       repeated.GetStatus() == Status::UNSUPPORTED
                   ? 0
                   : 8;
    }

    /*
     * Both entries must remain valid while their separate owners coexist.
     */
    auto evaluate   = expression.Entry<Binary>();
    auto accumulate = repeated.Entry<Binary>();
    if (!evaluate || !accumulate || evaluate(35, 7) != (42u ^ 7u) || accumulate(35, 7) != 35035u) {
        return 9;
    }
    return 0;
}
