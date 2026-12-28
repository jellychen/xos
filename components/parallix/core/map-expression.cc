/**
 * @file map-expression.cc
 * @brief Bind element-wise expressions without exposing kernel or storage internals.
 */

#include "map-expression.h"

#include "computer.h"
#include "dispatch.h"
#include "ir/kernel.h"
#include "nodes/atomic.h"
#include "nodes/float64.h"
#include "nodes/tile-access.h"
#include "nodes/tile-view.h"

#include <bit>

#include <limits>
#include <stdexcept>
#include <string>

namespace XOS::Parallix::Detail {

/**
 * @brief Snapshot a shared tile result before exporting it to a float array.
 * @param result A scalar expression or shared tile in the current graph.
 * @return The scalar or the logical element at this lane, zero outside a tile.
 * @throws std::logic_error For an invalid snapshot or recording.
 */
Value MapElement(Value result) {
    return IsTile(result) ? TileRead(result) : result;
}

/**
 * @brief Snapshot borrowed sources and record all scalar results in one kernel.
 * @param computer Bound execution target.
 * @param options Per-kernel compilation policy.
 * @param inputs One or more equal-length float ranges valid through the call.
 * @param outputs Empty owned result vectors, one per output.
 * @param record Callback receiving input nodes and filling the requested result nodes.
 * @throws std::logic_error For invalid extents, graphs or result types.
 * @throws std::runtime_error For backend failures.
 */
void MapColumns(
    const Computer&                                                      computer,
    KernelOptions                                                        options,
    std::span<const std::span<const float>>                              inputs,
    std::span<std::vector<float>>                                        outputs,
    const std::function<void(std::span<const Value>, std::span<Value>)>& record) {
    /*
     * Reject mismatches before recording or copying anything. An empty
     * domain still records once so type errors are independent of length.
     */
    if (inputs.empty() || outputs.empty()) {
        throw std::invalid_argument("Map needs at least one input and one result");
    }
    const auto count = inputs.front().size();
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("Map input exceeds 32-bit indexing");
    }
    for (const auto input : inputs) {
        if (input.size() != count) {
            throw std::invalid_argument("Map array lengths must match");
        }
    }

    /*
     * Reuse each result as an input slot when possible. Take every
     * per-lane snapshot before writing any result, even for a permutation.
     */
    const auto slots  = std::max(inputs.size(), outputs.size());
    const auto kernel = Kernel(
        [&] {
            std::vector<Value> buffers(slots), values(inputs.size()), results(outputs.size());
            for (std::size_t i = 0; i < slots; ++i) {
                const auto name = "column" + std::to_string(i);
                buffers[i]      = i < outputs.size() ? Buffer(name) : Input(name);
            }
            const auto lane = Tid();
            for (std::size_t i = 0; i < values.size(); ++i) {
                values[i] = buffers[i][lane];
            }
            record(values, results);
            for (std::size_t i = 0; i < results.size(); ++i) {
                buffers[i].Store(lane, MapElement(results[i]));
            }
        },
        options);

    /*
     * Only sources without an output slot need separate staging. Each
     * binding owns disjoint storage even for overlapping input spans.
     */
    std::vector<std::vector<float>> staging(slots - outputs.size());
    std::vector<std::span<float>>   bindings(slots);
    for (std::size_t i = 0; i < slots; ++i) {
        auto& storage = i < outputs.size() ? outputs[i] : staging[i - outputs.size()];
        if (i < inputs.size()) {
            storage.assign(inputs[i].begin(), inputs[i].end());
        } else {
            storage.resize(count);
        }
        bindings[i] = storage;
    }
    computer.Run(kernel, bindings);
}

/**
 * @brief Snapshot borrowed sources and record all scalar results in one kernel.
 * @param computer Bound execution target.
 * @param options Per-kernel compilation policy.
 * @param inputs One or more equal-length double ranges valid through the call.
 * @param outputs Empty owned result vectors, one per output.
 * @param record Callback receiving input nodes and filling the requested result nodes.
 * @throws std::logic_error For invalid extents, graphs or result types.
 * @throws std::runtime_error For backend failures.
 */
void MapColumns(
    const Computer&                                                      computer,
    KernelOptions                                                        options,
    std::span<const std::span<const double>>                             inputs,
    std::span<std::vector<double>>                                       outputs,
    const std::function<void(std::span<const Value>, std::span<Value>)>& record) {
    /*
     * A single word buffer keeps the device binding count independent of
     * arity. Each lane snapshots all of its inputs before reusing the slots.
     */
    if (inputs.empty() || outputs.empty()) {
        throw std::invalid_argument("Map needs at least one input and one result");
    }
    const auto count  = inputs.front().size();
    const auto slots  = std::max(inputs.size(), outputs.size());
    const auto stride = std::max<std::size_t>(count, 1);
    if (stride > std::numeric_limits<std::uint32_t>::max() / 2 / slots) {
        throw std::length_error("Double Map exceeds 32-bit word indexing");
    }
    for (const auto input : inputs) {
        if (input.size() != count) {
            throw std::invalid_argument("Map array lengths must match");
        }
    }
    const auto size   = static_cast<std::uint32_t>(2 * stride * slots);
    const auto kernel = Kernel(
        [&] {
            const auto data = AtomicBuffer("columns", size);
            const auto lane = Tid();
            const auto at   = [&](std::size_t column) {
                return lane + UInt(static_cast<std::uint32_t>(column * stride));
            };
            std::vector<Value> values(inputs.size()), results(outputs.size());
            for (std::size_t i = 0; i < values.size(); ++i) {
                values[i] = LoadFloat64(data, at(i));
            }
            record(values, results);
            for (std::size_t i = 0; i < results.size(); ++i) {
                StoreFloat64(data, at(i), results[i]);
            }
        },
        options);

    /*
     * Keep raw payloads, including signaling NaNs, independent of the
     * host's byte order. No per-operation download or host arithmetic.
     */
    std::vector<std::uint32_t> storage(size);
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        for (std::size_t j = 0; j < count; ++j) {
            const auto bits     = std::bit_cast<std::uint64_t>(inputs[i][j]);
            const auto offset   = 2 * (i * stride + j);
            storage[offset]     = static_cast<std::uint32_t>(bits);
            storage[offset + 1] = static_cast<std::uint32_t>(bits >> 32);
        }
    }
    const std::array bindings{std::span<std::uint32_t>(storage)};
    computer.Run(kernel, Dispatch{static_cast<std::uint32_t>(count), {}, {}, {}, {}, bindings});
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        outputs[i].resize(count);
        for (std::size_t j = 0; j < count; ++j) {
            const auto offset = 2 * (i * stride + j);
            const auto bits   = (std::uint64_t{storage[offset + 1]} << 32) | storage[offset];
            outputs[i][j]     = std::bit_cast<double>(bits);
        }
    }
}

}  // namespace XOS::Parallix::Detail
