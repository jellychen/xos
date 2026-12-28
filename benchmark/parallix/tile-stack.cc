/**
 * @file tile-stack.cc
 * @brief Check masked, saturated and empty stacks across complete and partial workgroups.
 */

#include "tile-stack.h"
#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/tile-stack.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Two full groups and a five-lane tail. Each lane records twenty words.
 */
constexpr std::uint32_t kThreads = 2 * kGroupSize + 5;
constexpr std::uint32_t kFields  = 20;

/**
 * @brief The larger stack crosses a group boundary, the smaller saturates in every group.
 */
constexpr std::uint32_t kLarge = kGroupSize + 9;
constexpr std::uint32_t kSmall = 3;

}  // namespace

/**
 * @brief Record the stack operations used by execution and shader checks.
 * @param names Optional inventory of exercised Warp names.
 * @return One probe with two workgroup stacks and one observation buffer.
 * @throws std::logic_error For invalid recorded operations or result counts.
 */
std::vector<Kernel> TileStackProbes(std::set<std::string_view>* names) {
    return {Kernel([&] {
        /*
         * Record complete words so rejected slots and floating payloads
         * survive transport without cast or rounding.
         */
        const auto    output = AtomicBuffer("stackTrace", kThreads * kFields);
        std::uint32_t field  = 0;
        const auto    save   = [&](Value word) {
            (void)AtomicExchange(output, UInt(field++ * kThreads) + Tid(), word);
        };
        const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
            if (names) {
                names->insert(name);
            }
            return Exercised::Apply(name, args);
        };
        const auto apply = [&](std::string_view name, Value stack) {
            if (names) {
                names->insert(name);
            }
            return Exercised::ApplyComponents(name, std::array{stack});
        };

        /*
         * Both stacks stay live during the first two rounds. Every pop
         * records the payload and its original index before reading the count.
         */
        const auto large = call("tile_stack", {UInt(kLarge)});
        const auto small = call("tile_stack", {UInt(kSmall)});
        const auto count = [&](Value stack) { save(call("tile_stack_count", {stack})); };
        const auto push  = [&](Value stack, Value value, Value enabled) {
            save(call("tile_stack_push", {stack, value, enabled}));
            count(stack);
        };
        const auto pop = [&](Value stack, bool traceCount) {
            const auto result = apply("tile_stack_pop", stack);
            if (result.size() != 2) {
                throw std::logic_error("Expected stack payload and original slot");
            }
            save(AsUInt(result[0]));
            save(result[1]);
            if (traceCount) {
                count(stack);
            }
        };

        /*
         * The final group pushes three even lanes and five more values.
         * It must retain three valid entries after the first pop.
         */
        const auto value = Float(Tid()) + 0.25f;
        const auto all   = TileLane() < UInt(kGroupSize);
        push(large, value, (TileLane() & UInt(1)) < UInt(1));
        push(small, -value, all);
        push(large, value + 1000.0f, all);
        pop(large, true);
        pop(large, true);

        /*
         * Clear a nonempty stack. Empty pops must hide stale values and
         * leave the other stack's negative payloads untouched.
         */
        push(large, value + 2000.0f, all);
        if (!apply("tile_stack_clear", large).empty()) {
            throw std::logic_error("Expected a void stack clear");
        }
        count(large);
        pop(large, false);
        pop(small, true);
        if (field != kFields) {
            throw std::logic_error("Incomplete stack probe");
        }
    })};
}

/**
 * @brief Compare all accepted and rejected slots, values and counts against host vectors.
 * @param computer Selected execution adapter.
 * @throws std::runtime_error For inconsistent stack behavior.
 */
void TestTileStack(const Computer& computer) {
    /*
     * A sentinel detects omitted writes, including valid zeros.
     */
    std::array<std::uint32_t, kThreads * kFields> trace{};
    trace.fill(0xdeadbeefu);
    const std::array buffers{std::span<std::uint32_t>(trace)};
    const auto       programs = TileStackProbes();
    computer.Run(programs.front(), Dispatch{kThreads, {}, {}, {}, {}, buffers});

    /*
     * Model pushes and pops sequentially in lane order. Counts are visible
     * uniformly to the group only after its final contributing lane.
     */
    for (std::uint32_t base = 0; base < kThreads; base += kGroupSize) {
        const auto         width = std::min(kGroupSize, kThreads - base);
        std::vector<float> large, small;
        std::uint32_t      field = 0;
        const auto check = [&](std::uint32_t column, std::uint32_t lane, std::uint32_t expected) {
            const auto actual = trace[column * kThreads + base + lane];
            ObserveWord("tile.stack", actual);
            if (actual != expected) {
                throw std::runtime_error(
                    "Stack mismatch at thread " + std::to_string(base + lane) + " field " +
                    std::to_string(column) + " got " + std::to_string(actual) + " expected " +
                    std::to_string(expected));
            }
        };
        const auto count = [&](const std::vector<float>& values) {
            for (std::uint32_t lane = 0; lane < width; ++lane) {
                check(field, lane, static_cast<std::uint32_t>(values.size()));
            }
            ++field;
        };
        const auto push = [&](std::vector<float>& values,
                              std::uint32_t       capacity,
                              bool                evenOnly,
                              float               offset,
                              bool                negate) {
            for (std::uint32_t lane = 0; lane < width; ++lane) {
                auto slot = UINT32_MAX;
                if ((!evenOnly || lane % 2 == 0) && values.size() < capacity) {
                    slot             = static_cast<std::uint32_t>(values.size());
                    const auto value = float(base + lane) + 0.25f + offset;
                    values.push_back(negate ? -value : value);
                }
                check(field, lane, slot);
            }
            ++field;
            count(values);
        };
        const auto pop = [&](std::vector<float>& values, bool traceCount) {
            for (std::uint32_t lane = 0; lane < width; ++lane) {
                float value = 0;
                auto  slot  = UINT32_MAX;
                if (!values.empty()) {
                    value = values.back();
                    values.pop_back();
                    slot = static_cast<std::uint32_t>(values.size());
                }
                check(field, lane, std::bit_cast<std::uint32_t>(value));
                check(field + 1, lane, slot);
            }
            field += 2;
            if (traceCount) {
                count(values);
            }
        };

        /*
         * Replay the same interleaving on two independently sized vectors.
         */
        push(large, kLarge, true, 0, false);
        push(small, kSmall, false, 0, true);
        push(large, kLarge, false, 1000, false);
        pop(large, true);
        pop(large, true);
        push(large, kLarge, false, 2000, false);
        large.clear();
        count(large);
        pop(large, false);
        pop(small, true);
    }
}

}  // namespace XOS::Parallix
