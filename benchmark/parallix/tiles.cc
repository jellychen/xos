/**
 * @file tiles.cc
 * @brief Check a distributed f32 register in each of 64 cooperating lanes.
 */

#include "tiles.h"

#include "comparison.h"
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/tile.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Record the actual by-name calls to avoid a second list of claimed operations.
 * @param names Optional destination for exercised names.
 * @return Graphs with at most seven data arrays including the inputs.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> TileProbes(std::set<std::string_view>* names) {
    const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
        if (names) {
            names->insert(name);
        }
        return Exercised::Apply(name, args);
    };
    const auto apply = [&](std::string_view name, std::initializer_list<Value> args) {
        if (names) {
            names->insert(name);
        }
        return Exercised::ApplyComponents(name, args);
    };
    const auto store = [&](std::string_view name, Value value) {
        if (!apply("tile_store", {Buffer(name), value}).empty()) {
            throw std::logic_error("Unexpected tile store result");
        }
    };
    std::vector<Kernel> probes;
    const auto          add = [&](auto body) {
        probes.push_back(Kernel([&] {
            const auto input = Input("x");
            const auto other = Input("y");
            const auto a     = call("tile_load", {input});
            body(input, a, other);
        }));
    };
    add([&](Value, Value a, Value) {
        store("inclusive", call("tile_scan_inclusive", {a}));
        store("exclusive", call("tile_scan_exclusive", {a}));
        store("minimum", call("tile_scan_min_inclusive", {a}));
        store("maximum", call("tile_scan_max_inclusive", {a}));
    });
    add([&](Value, Value a, Value) {
        store("sum", call("tile_broadcast", {call("tile_sum", {a})}));
        store("min", call("tile_min", {a}));
        store("max", call("tile_max", {a}));
    });
    add([&](Value, Value a, Value) {
        store("min-index", Float(call("tile_argmin", {a})));
        store("max-index", Float(call("tile_argmax", {a})));
    });
    add([&](Value input, Value a, Value other) {
        const auto b = call("tile", {other[Tid()]});
        store("dot", call("tile_dot", {a, b}));
        store("axpy", call("untile", {call("tile_axpy", {Constant(2), a, b})}));
        const auto reverse = call("tile_load_indexed", {input, Tid() ^ UInt(kGroupSize - 1)});
        const auto extract = call("tile_extract", {a, UInt(kGroupSize - 1) - TileLane()});
        store("reverse", Select(TileLane() < UInt(32), extract, reverse));
        store("peer", call("tile_from_thread", {a, UInt(17)}));
    });
    add([&](Value, Value, Value) {
        store("range", call("tile_arange", {}));
        store("full", call("tile_full", {Constant(-3.5f)}));
        store("ones", call("tile_ones", {}));
        store("zeros", call("tile_zeros", {}));
    });
    add([&](Value, Value a, Value other) {
        const auto pair = apply("tile_sort", {a, call("tile_load", {other})});
        store("keys", pair.at(0));
        store("values", pair.at(1));
    });
    add([&](Value, Value a, Value other) {
        const auto b = call("tile_load", {other});
        store("transpose", call("tile_transpose", {a}));
        store("product", call("tile_matmul", {a, b}));
        store("diagonal", call("tile_diag_add", {a, b}));
    });
    return probes;
}

/**
 * @brief Keep mutable locals and predicates live across multiple workgroup barriers.
 * @return Four independently observable results per lane.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel TileEdges() {
    return Kernel([] {
        const auto input  = Input("x");
        const auto raw    = Input("payload");
        const auto a      = TileLoad(input);
        const auto local  = Local(a);
        const auto even   = (TileLane() & UInt(1)) < UInt(1);
        const auto prefix = TileScanInclusive(a);
        If(even, [&] { local.Set(local.Get() + prefix); });
        const auto chosen  = TileBroadcast(a);
        const auto extreme = TileArgMax(a);
        const auto peer    = TileExtract(TileLoad(raw), UInt(63) - TileLane());
        TileStore(Buffer("state"), Select(even, local.Get(), chosen));
        TileStore(Buffer("tie"), Float(extreme));
        TileStore(Buffer("payload-reversed"), peer);
        TileStore(Buffer("invalid"), TileExtract(a, UInt(64)));
    });
}

/**
 * @brief Record a reduction with atomic and scalar side effects at the tail.
 * @return One graph shared between aligned and partially occupied launches.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel TileTail() {
    return Kernel([] {
        const auto x     = TileLoad(Input("data"));
        const auto count = AtomicBuffer("participants", 1);
        (void)AtomicAdd(count, UInt(0), UInt(1));
        const auto acc = Local(Constant(0));
        ForRange(UInt(2), [&](Value) { acc.Set(acc.Get() + x); });
        const auto sum = TileReduce(acc.Get(), [](Value a, Value b) { return a + b; });
        TileStore(Buffer("sum"), sum);
        TileStore(Buffer("prefix"), TileScanExclusive(x));
    });
}

namespace {
/**
 * @brief Reuse one kernel across full blocks, partial blocks and reversed views.
 * @param computer Initialized adapter with a persistent program cache.
 * @throws std::runtime_error For incorrect padding, atomic effects or writes.
 */
void CheckTail(const Computer& computer) {
    const auto kernel = TileTail();
    for (const auto n : {0u, 1u, 63u, 64u, 65u, 127u, 128u, 129u, 1025u}) {
        std::vector<float> x(n), sum(n + 2, -1), prefix(n + 2, -1);
        for (std::uint32_t i = 0; i < n; ++i) {
            x[i] = float(i % 7 + 1);
        }
        std::array<std::uint32_t, 1> participants{};
        const auto                   a    = std::span(sum).subspan(1, n);
        const auto                   b    = std::span(prefix).subspan(1, n);
        const bool                   flip = n == 127;
        if (flip) {
            computer.Run(
                kernel, {View(x).Flip(0), View(a), View(b).Flip(0)}, {}, {}, {participants});
        } else {
            computer.Run(kernel, {std::span(x), a, b}, {}, {}, {participants});
        }
        ObserveWord("tile.count", participants[0]);
        if (participants[0] != n || sum.front() != -1 || sum.back() != -1 || prefix.front() != -1 ||
            prefix.back() != -1) {
            throw std::runtime_error("Padded lanes produced a side effect");
        }
        const auto value = [&](std::size_t i) { return x[flip ? n - 1 - i : i]; };
        for (std::uint32_t base = 0; base < n; base += kGroupSize) {
            const auto end   = std::min(n, base + kGroupSize);
            float      total = 0;
            for (auto i = base; i < end; ++i) {
                total += value(i);
            }
            float prior = 0;
            for (auto i = base; i < end; ++i) {
                const auto p = b[flip ? n - 1 - i : i];
                Observe("tile.total", a[i]);
                Observe("tile.prefix", p);
                if (a[i] != 2 * total || p != prior) {
                    throw std::runtime_error("Tile tail mismatch at size " + std::to_string(n));
                }
                prior += value(i);
            }
        }
    }
}
}

/**
 * @brief Check every lane and payload bit on the selected adapter.
 * @param computer Initialized device.
 * @throws std::runtime_error For missing fixtures or numerical differences.
 */
void TestTiles(const Computer& computer) {
    CheckTail(computer);
    constexpr std::size_t kGroups  = 3;
    constexpr std::size_t kInputs  = 2;
    constexpr std::size_t kColumns = 22;
    using Column                   = std::array<float, kGroups * kGroupSize>;
    std::array<Column, kInputs + kColumns> fixture{};
    std::ifstream                          stream("benchmark/parallix/tile-reference.txt");
    for (std::size_t group = 0; group < kGroups; ++group) {
        for (auto& column : fixture) {
            for (auto& value : std::span(column).subspan(group * kGroupSize, kGroupSize)) {
                if (!(stream >> value)) {
                    throw std::runtime_error("Incomplete Warp tile reference");
                }
            }
        }
    }
    std::string excess;
    if (stream >> excess) {
        throw std::runtime_error("Unexpected Warp tile reference column");
    }
    std::size_t column = kInputs;
    for (const auto& probe : TileProbes()) {
        std::vector<Column>           outputs(probe.Buffers().size() - kInputs);
        std::vector<std::span<float>> bindings{fixture[0], fixture[1]};
        for (auto& out : outputs) {
            out.fill(std::numeric_limits<float>::quiet_NaN());
            bindings.emplace_back(out);
        }
        computer.Run(probe, Dispatch{kGroups * kGroupSize, bindings});
        for (const auto& out : outputs) {
            for (std::size_t i = 0; i < out.size(); ++i) {
                Observe("tile", out[i]);
                if (out[i] != fixture.at(column)[i]) {
                    throw std::runtime_error(
                        "Tile column " + std::to_string(column - kInputs) + " lane " +
                        std::to_string(i) + " got " + std::to_string(out[i]) + " expected " +
                        std::to_string(fixture[column][i]));
                }
            }
            ++column;
        }
    }
    if (column != fixture.size()) {
        throw std::runtime_error("Unconsumed tile reference columns");
    }

    /*
     * The second block reads only five valid inputs. The output determines
     * the padded launch size. Payload words include both zeros and quiet NaNs.
     */
    std::array<float, 69>  x{};
    std::array<float, 128> raw{}, state{}, tie{}, reversed{}, invalid{};
    for (std::size_t i = 0; i < x.size(); ++i) {
        x[i] = float(i % 5 + 1);
    }
    for (std::uint32_t i = 0; i < raw.size(); ++i) {
        raw[i] = std::bit_cast<float>(i % 3 ? 0x7fc00000u + i : (i & 1u) << 31);
    }
    computer.Run(
        TileEdges(),
        {View(x).Flip(0), View(raw), View(state), View(tie), View(reversed), View(invalid)});
    for (std::size_t base = 0; base < raw.size(); base += kGroupSize) {
        float      prefix = 0;
        const auto index  = base ? 0.0f : 4.0f;
        for (std::size_t lane = 0; lane < kGroupSize; ++lane) {
            const auto i     = base + lane;
            const auto value = i < x.size() ? x[x.size() - i - 1] : 0.0f;
            prefix += value;
            const auto expected = lane % 2 ? x[x.size() - 1 - base] : value + prefix;
            for (auto actual : {state[i], tie[i], reversed[i], invalid[i]}) {
                Observe("tile.edges", actual);
            }
            if (state[i] != expected || tie[i] != index || invalid[i] != 0 ||
                std::bit_cast<std::uint32_t>(reversed[i]) !=
                    std::bit_cast<std::uint32_t>(raw[base + 63 - lane])) {
                throw std::runtime_error("Tile phase mismatch at " + std::to_string(i));
            }
        }
    }
}

}  // namespace XOS::Parallix
