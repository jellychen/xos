/**
 * @file arrays.cc
 * @brief Exercise dynamic indexing, fixed-size private storage and typed aliases.
 */

#include "arrays.h"

#include "comparison.h"
#include <parallix/core/nodes/array.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/tile.h>
#include <parallix/core/nodes/warp-arguments.h>

#include <array>
#include <bit>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Detect invalid dimensions, ownership, types and captured runtime operands.
 * @throws std::runtime_error For an accepted invalid array expression.
 */
void CheckArrayErrors() {
    const auto reject = [](const auto& test) {
        try {
            (void)Kernel([&] {
                Buffer("visible").Store(Tid(), Constant(0));
                test();
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid array expression accepted");
    };

    /*
     * Reject malformed storage before any dispatch. A visible output
     * avoids counting the empty-kernel diagnostic as a rejection.
     */
    reject([] { (void)Empty({}); });
    reject([] { (void)Zeros({2, 0}); });
    reject([] { (void)Empty({1, 2, 3, 4, 5}); });
    reject([] { (void)Empty({INT32_MAX, INT32_MAX}); });
    reject([] { (void)Array(UInt(1234), {4}); });
    reject([] { (void)Array(Empty({2}), {3}); });
    reject([] { (void)Array(Empty({2}), {2}, ScalarType::F32, UInt(1)); });
    reject([] { (void)Empty({2})[Constant(1)]; });
    reject([] { (void)At(Empty({2, 2}), {UInt(0)}); });
    reject([] { (void)Extent(Empty({2, 2}), 2); });
    reject([] { Empty({2}).Store(UInt(0), UInt(1)); });
    reject([] { Array(Input("source"), {2}).Store(UInt(0), Constant(1)); });
    reject([] { (void)Cast(Tid() < UInt(1), ScalarType::F32); });
    reject([] { (void)Exercised::Apply("static", std::array{Tid()}); });
    reject(
        [] { (void)Exercised::Apply("empty", std::array{Tid(), Warp::DType(ScalarType::F32)}); });
    reject([] {
        Value escaped{};
        If(Tid() < UInt(1), [&] { escaped = Zeros({4}); });
        (void)escaped[UInt(0)];
    });
}

}  // namespace

/**
 * @brief Record private and external array accesses.
 * @param names Optional inventory of exercised Warp names.
 * @return One graph per array test.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> ArrayProbes(std::set<std::string_view>* names) {
    const auto apply = [&](std::string_view name, std::initializer_list<Value> args) {
        if (names) {
            names->insert(name);
        }
        return Exercised::Apply(name, args);
    };
    std::vector<Kernel> graphs;

    /*
     * Match array-reference.py. Store the first result before the alias
     * write, then reread the same element through its original shape.
     */
    graphs.push_back(Kernel([&] {
        const auto t = Tid(), x = Input("x")[t];
        const auto f32 = Warp::DType(ScalarType::F32), u32 = Warp::DType(ScalarType::U32);
        const auto a     = apply("empty", {Warp::Dimensions({2, 3}), f32});
        const auto width = UInt(3);
        ForRange(Size(a), [&](Value i) { SetAt(a, {i / width, i % width}, x + Float(i)); });
        const auto words = apply("array", {a, Warp::Dimensions({6}), f32});
        const auto slot  = (t * UInt(7) + UInt(2)) % UInt(6);
        const auto read  = [&] { return At(a, {slot / width, slot % width}); };
        Buffer("before").Store(t, read());
        const auto flipped = apply("cast", {words[slot], u32}) ^ UInt(0x80000000u);
        words.Store(slot, apply("cast", {flipped, f32}));
        Buffer("after").Store(t, read());
        Buffer("neighbor").Store(t, words[(slot + UInt(5)) % UInt(6)]);
        Buffer("length").Store(t, Float(apply("len", {a}) * UInt(10) + apply("len", {words})));

        /*
         * Each execution of Zeros must clear previous loop iterations.
         * A host scalar expression executes only during recording.
         */
        const auto total = Local(Constant(0));
        ForRange(UInt(1) + t % UInt(4), [&](Value j) {
            const auto b = apply("zeros", {UInt(4), u32});
            b.Store(j, t + j);
            total.Set(total.Get() + Float(b[(j + UInt(3)) % UInt(4)] + b[j]));
        });
        Buffer("loop").Store(t, total.Get());
        const auto size  = apply("static", {Warp::Expression([] { return 3u * 2u; })});
        const auto scale = apply("static", {Warp::Expression([] { return 0.5f * 3; })});
        const auto bits  = apply("cast", {x, u32});
        Buffer("static").Store(t, scale * apply("cast", {bits, f32}) + Float(size));
    }));

    /*
     * Interleave private arrays with shared workgroup phases. Each lane
     * uses a different slot, including the partially occupied last block.
     */
    graphs.push_back(Kernel([] {
        const auto t = Tid(), x = Input("x")[t], slot = t % UInt(5);
        const auto values = Zeros({1, 1, 1, 5});
        const auto labels = Empty({3}, ScalarType::U32);
        SetAt(values, {UInt(0), UInt(0), UInt(0), slot}, x);
        const auto tail = Array(labels, {2}, ScalarType::U32, UInt(1));
        const auto last = Array(tail, {1}, ScalarType::U32, UInt(1));
        last.Store(UInt(0), t + UInt(11));
        tail.Store(UInt(2), UInt(42));
        const auto reverse = TileExtract(x, UInt(63) - TileLane());
        const auto alias   = Array(values, {5}, ScalarType::U32);
        alias.Store(slot, alias[slot] ^ UInt(0x80000000u));
        const auto first = TileBroadcast(x);
        Buffer("value").Store(t, values[slot]);
        Buffer("label").Store(t, Float(labels[UInt(2)]));
        Buffer("peer").Store(t, reverse + first);
        Buffer("guard").Store(
            t, At(values, {UInt(0), UInt(0), UInt(1), UInt(0)}) + values[UInt(5)]);
    }));

    /*
     * Bounded device aliases can address an input suffix or write packed
     * words. Invalid offsets must never wrap into the first element.
     */
    graphs.push_back(Kernel([] {
        const auto t = Tid(), input = Input("x");
        const auto memory = AtomicBuffer("state", 133);
        const auto a      = Array(input, {1, 2}, ScalarType::F32, t);
        const auto view   = Array(memory, {1}, ScalarType::F32, t);
        const auto beyond = Array(memory, {2}, ScalarType::F32, UInt(UINT32_MAX));
        const auto nested = Array(beyond, {1}, ScalarType::F32, UInt(1));
        view.Store(UInt(0), a[UInt(0)] + Constant(2));
        beyond.Store(UInt(1), Constant(99));
        nested.Store(UInt(0), Constant(77));
        Buffer("stateValue").Store(t, view[UInt(0)]);
        Buffer("next").Store(t, At(a, {UInt(0), UInt(1)}));
        Buffer("bounds").Store(t, beyond[UInt(1)] + nested[UInt(0)] + a[UInt(2)]);
        Buffer("shape").Store(t, Float(Rank(a) * UInt(10) + Extent(a, 1)));
    }));
    return graphs;
}

/**
 * @brief Compare private arrays with Warp CPU and test lane isolation.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestArray(const Computer& computer) {
    CheckArrayErrors();

    /*
     * The first six columns come from Warp CPU. Derive the remaining
     * observations directly from the original 133 input samples.
     */
    using Column = std::array<float, 133>;
    std::array<Column, 15> reference{};
    std::ifstream          file("benchmark/parallix/array-reference.txt");
    for (unsigned i = 0; i < 7; ++i) {
        for (auto& value : reference[i]) {
            if (!(file >> value)) {
                throw std::runtime_error("Truncated array reference");
            }
        }
    }
    std::string excess;
    if (file >> excess) {
        throw std::runtime_error("Excess array reference values");
    }
    auto& x = reference[0];
    for (unsigned i = 0; i < x.size(); ++i) {
        const auto base  = i - i % 64;
        const auto peer  = base + 63 - i % 64;
        reference[7][i]  = -x[i];
        reference[8][i]  = float(i + 11);
        reference[9][i]  = (peer < x.size() ? x[peer] : 0) + x[base];
        reference[11][i] = x[i] + 2;
        reference[12][i] = i + 1 < x.size() ? x[i + 1] : 0;
        reference[14][i] = 22;
    }

    /*
     * Compare all emitted columns, including guarded zero reads and
     * the externally visible memory backing the atomic alias.
     */
    unsigned field = 1;
    for (const auto& graph : ArrayProbes()) {
        std::vector<Column>           outputs(graph.Buffers().size() - 1);
        std::vector<std::span<float>> bindings{x};
        for (auto& output : outputs) {
            output.fill(std::numeric_limits<float>::quiet_NaN());
            bindings.emplace_back(output);
        }
        std::array<std::uint32_t, 133>        state{};
        std::vector<std::span<std::uint32_t>> atomics;
        if (!graph.Atomics().empty()) {
            atomics.emplace_back(state);
        }
        computer.Run(graph, Dispatch{133, bindings, {}, {}, {}, atomics});
        for (const auto& output : outputs) {
            for (unsigned i = 0; i < output.size(); ++i) {
                Observe("fixed.array", output[i]);
                if (output[i] != reference.at(field)[i]) {
                    throw std::runtime_error(
                        "Array mismatch in field " + std::to_string(field) + " lane " +
                        std::to_string(i) + " got " + std::to_string(output[i]) + " expected " +
                        std::to_string(reference.at(field)[i]));
                }
                if (field == 11 && state[i] != std::bit_cast<std::uint32_t>(output[i])) {
                    throw std::runtime_error("Array backing storage mismatch");
                }
            }
            ++field;
        }
    }
    if (field != reference.size()) {
        throw std::runtime_error("Unconsumed array reference columns");
    }
}

}  // namespace XOS::Parallix
