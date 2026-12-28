/**
 * @file tile-view.cc
 * @brief Exercise shared tile aliasing, shape checks and compile-time callbacks.
 */

#include "tile-view.h"

#include "comparison.h"
#include <parallix/core/nodes/warp-tile.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Reject invalid layouts and mismatched typed arguments during recording.
 * @throws std::runtime_error For an accepted invalid expression.
 */
void CheckTileErrors() {
    /*
     * Each graph includes an unconditional output to avoid confusing a
     * missing side effect with the intended rejection.
     */
    const auto reject = [](const auto& test) {
        try {
            (void)Kernel([&] {
                const auto x = TileReshape(TileArange(), {8, 8});
                TileStore(Buffer("result"), x);
                test(x);
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid tile expression accepted");
    };
    reject([](Value) { (void)TileEmpty({0}); });
    reject([](Value) { (void)TileEmpty({8, 9}); });
    reject([](Value) { (void)TileEmpty({1, 1, 1, 1, 1, 1}); });
    reject([](Value t) { (void)TileReshape(t, {-1, -1}); });
    reject([](Value t) { (void)TileReshape(t, {5, -1}); });
    reject([](Value t) { (void)TileReshape(TileView(t, {0, 1}, {4, 3}), {12}); });
    reject([](Value t) { (void)TileView(t, {-1}); });
    reject([](Value t) { (void)TileView(t, {1, 7}, {1, 2}); });
    reject([](Value t) { (void)TileView(t, {0, 1}, {1, 3}, {1, -1}); });
    reject([](Value t) { (void)TileView(t, {0, 1}, {1, 2}, {0, 1}); });
    reject([](Value t) { (void)TileSqueeze(t, {-3}); });
    reject([](Value t) { (void)TileSqueeze(t, {0}); });
    reject([](Value t) { TileAssign(t, TileView(t, {0})); });
    reject([](Value t) { TileAssign(t, t, {1, 0}); });
    reject([](Value t) { TileAssign(t, TileAsType(t, TileType::U32)); });
    reject([](Value t) {
        (void)TileMap(t, TileView(t, {0}), [](Value a, Value b) { return a + b; });
    });
    reject([](Value t) { (void)TileReduce(t, 2, [](Value a, Value b) { return a + b; }); });
    reject([](Value t) { (void)TileReduce(t, [](Value, Value) { return UInt(0); }); });
    reject(
        [](Value t) { (void)Exercised::Apply("tile_map", std::array{Warp::Dimensions({1}), t}); });
    reject([](Value t) {
        (void)Exercised::Apply(
            "tile_reduce",
            std::array{Warp::Function([](Value a, Value b) { return a + b; }), t, Tid()});
    });
    reject([](Value t) { If(Tid() < UInt(1), [&] { TileAssign(t, t); }); });
    Value foreign{};
    (void)Kernel([&] {
        foreign = TileReshape(TileArange(), {8, 8});
        TileStore(Buffer("result"), foreign);
    });
    reject([&](Value t) { TileAssign(t, foreign); });
}

}  // namespace

/**
 * @brief Record shared views, casts, maps and both reduction forms.
 * @param names Optional inventory of exercised Warp names.
 * @return Kernels in fixture order followed by an overlap test.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> TileViewProbes(std::set<std::string_view>* names) {
    const auto apply = [&](std::string_view name, std::initializer_list<Value> args) {
        if (names) {
            names->insert(name);
        }
        return Exercised::Apply(name, args);
    };
    const auto assign = [&](std::initializer_list<Value> args) {
        if (names) {
            names->insert("tile_assign");
        }
        if (!Exercised::ApplyComponents("tile_assign", args).empty()) {
            throw std::logic_error("Unexpected tile assignment result");
        }
    };
    const auto          dims = [](const TileShape& values) { return Warp::Dimensions(values); };
    std::vector<Kernel> graphs;

    /*
     * Both a rectangular update and an offset copy must be observable
     * through the four-dimensional parent and each derived alias.
     */
    graphs.push_back(Kernel([&] {
        const auto x        = TileLoad(Input("source"));
        const auto original = apply("tile_reshape", {x, dims({8, -1})});
        const auto target   = apply("tile_empty", {dims({1, 8, 1, 8}), Warp::DType(TileType::F32)});
        const auto plane    = apply("tile_squeeze", {target, dims({0, -2})});
        assign({plane, original});
        const auto window = apply("tile_view", {plane, dims({1, 2}), dims({5, 3})});
        const auto affine = Warp::Function([](Value v) { return 2.f * v - 3.f; });
        assign({window, apply("tile_map", {affine, window})});
        const auto first = apply("tile_view", {original, dims({0, 1}), dims({1, 6})});
        assign({plane, first, dims({7, 2})});
        TileStore(Buffer("parent"), apply("tile_reshape", {target, dims({64})}));
        TileStore(Buffer("row"), apply("tile_view", {plane, dims({7})}));
        const auto column = TileView(plane, {1, 4}, {3, 1}, {2, 1});
        TileStore(Buffer("column"), apply("tile_squeeze", {column}));
        const auto reversed = TileView(plane, {7, 7}, {8, 8}, {-1, -1});
        TileStore(Buffer("reverse"), apply("tile_view", {reversed, dims({0})}));
    }));

    /*
     * Convert nonnegative fractional values, then reduce actual u32
     * shared elements before converting the short result back to f32.
     */
    graphs.push_back(Kernel([&] {
        const auto x        = TileLoad(Input("source"));
        const auto abs      = Warp::Function([](Value v) { return Abs(v); });
        const auto add      = Warp::Function([](Value a, Value b) { return a + b; });
        const auto positive = apply("tile_map", {abs, x});
        TileStore(Buffer("map"), apply("tile_map", {add, positive, x}));
        const auto plane    = apply("tile_reshape", {positive, dims({8, 8})});
        const auto integer  = apply("tile_astype", {plane, Warp::DType(TileType::U32)});
        const auto restored = apply("tile_astype", {integer, Warp::DType(TileType::F32)});
        TileStore(Buffer("cast"), apply("tile_reshape", {restored, dims({-1})}));
        const auto sums = apply("tile_reduce", {add, integer, UInt(0)});
        TileStore(Buffer("sums"), apply("tile_astype", {sums, Warp::DType(TileType::F32)}));
    }));

    /*
     * The non-power-of-two window contains no zero. A reduction that
     * accidentally includes a padded lane will fail the minimum check.
     */
    graphs.push_back(Kernel([&] {
        const auto matrix  = TileReshape(TileLoad(Input("source")), {8, 8});
        const auto part    = TileView(matrix, {1, 2}, {5, 3});
        const auto add     = Warp::Function([](Value a, Value b) { return a + b; });
        const auto maximum = Warp::Function([](Value a, Value b) { return Max(a, b); });
        const auto minimum = Warp::Function([](Value a, Value b) { return Min(a, b); });
        TileStore(Buffer("row"), apply("tile_reduce", {add, part, UInt(1)}));
        TileStore(Buffer("column"), apply("tile_reduce", {maximum, part, UInt(0)}));
        const auto positive = TileMap(part, [](Value v) { return Abs(v); });
        TileStore(Buffer("minimum"), apply("tile_reduce", {minimum, positive}));
        TileStore(Buffer("total"), apply("tile_reduce", {add, part}));
    }));

    /*
     * A reversed write overlaps both ends of its source. The destination
     * must see the old values even when a source lane also writes.
     */
    graphs.push_back(Kernel([] {
        const auto x       = TileReshape(TileLoad(Input("source")), {64});
        const auto reverse = TileView(x, {55}, {47}, {-1});
        TileAssign(x, reverse, {4});
        TileStore(Buffer("snapshot"), x);
    }));
    /*
     * Feed strided handles to the arithmetic operators directly. All
     * logical values here are positive, so padding would change argmin.
     */
    graphs.push_back(Kernel([] {
        const auto matrix   = TileReshape(TileLoad(Input("source")), {8, 8});
        const auto part     = TileView(matrix, {1, 2}, {5, 3});
        const auto positive = TileMap(part, [](Value x) { return Abs(x) + 1.0f; });
        TileStore(Buffer("minIndex"), Float(TileArgMin(positive)));
        TileStore(Buffer("maxIndex"), Float(TileArgMax(positive)));
        TileStore(Buffer("norm"), TileDot(positive, positive));
        TileStore(Buffer("scaled"), TileAxpy(Constant(2), part, positive));
        TileStore(Buffer("diagonal"), TileDiagAdd(matrix, TileView(matrix, {2})));
    }));
    return graphs;
}

/**
 * @brief Compare view writes and reductions with Warp CPU and snapshot semantics.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestTileView(const Computer& computer) {
    CheckTileErrors();

    /*
     * Eleven Warp outputs and a host-built overlap oracle cover three
     * independent workgroups. Sentinel lanes must remain unmodified.
     */
    using Column = std::array<float, 3 * kGroupSize>;
    std::array<Column, 18> reference{};
    std::ifstream          input("benchmark/parallix/tile-view-reference.txt");
    for (std::size_t i = 0; i < 12; ++i) {
        for (auto& value : reference[i]) {
            if (!(input >> value)) {
                throw std::runtime_error("Truncated tile view reference");
            }
        }
    }
    std::string extra;
    if (input >> extra) {
        throw std::runtime_error("Excess tile view reference data");
    }
    for (unsigned i = 0; i < reference[0].size(); ++i) {
        const auto lane   = i % kGroupSize;
        const auto source = lane >= 4 && lane < 51 ? i - lane + 55 - (lane - 4) : i;
        reference[12][i]  = reference.front()[source];
        reference[17][i]  = reference.front()[i] +
                            (lane % 9 == 0 ? reference.front()[i - lane + 16 + lane / 8] : 0.0f);
    }
    for (unsigned base = 0; base < reference[0].size(); base += kGroupSize) {
        std::array<float, 15> window{};
        float                 norm = 0;
        std::fill_n(reference[16].begin() + base, kGroupSize, -999.0f);
        for (unsigned j = 0; j < window.size(); ++j) {
            const auto x = reference[0][base + 10 + 8 * (j / 3) + j % 3];
            window[j]    = std::abs(x) + 1;
            norm += window[j] * window[j];
            reference[16][base + j] = window[j] + 2 * x;
        }
        const auto lo = std::min_element(window.begin(), window.end()) - window.begin();
        const auto hi = std::max_element(window.begin(), window.end()) - window.begin();
        std::fill_n(reference[13].begin() + base, kGroupSize, float(lo));
        std::fill_n(reference[14].begin() + base, kGroupSize, float(hi));
        std::fill_n(reference[15].begin() + base, kGroupSize, norm);
    }

    /*
     * Validate complete output arrays including untouched tails.
     */
    std::size_t field = 1;
    for (const auto& graph : TileViewProbes()) {
        std::vector<Column>           outputs(graph.Buffers().size() - 1);
        std::vector<std::span<float>> buffers{reference.front()};
        for (auto& output : outputs) {
            output.fill(-999);
            buffers.emplace_back(output);
        }
        computer.Run(graph, Dispatch{3 * kGroupSize, buffers});
        for (const auto& output : outputs) {
            for (unsigned i = 0; i < output.size(); ++i) {
                Observe("tile.view", output[i]);
                if (output[i] != reference.at(field)[i]) {
                    throw std::runtime_error(
                        "Tile view mismatch in field " + std::to_string(field) + " lane " +
                        std::to_string(i) + " got " + std::to_string(output[i]) + " expected " +
                        std::to_string(reference.at(field)[i]));
                }
            }
            ++field;
        }
    }
    if (field != reference.size()) {
        throw std::runtime_error("Unconsumed tile view reference data");
    }
}

}  // namespace XOS::Parallix
