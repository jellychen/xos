/**
 * @file ir.cc
 * @brief Compare node recording and explicit graph construction on every available compute device.
 */

#include "atomic.h"

#include <parallix/parallix.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/query.h>
#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/math.h>

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Require malformed graphs to fail before device submission.
 * @param instructions Ordered operations including an invalid instruction.
 */
void Reject(std::initializer_list<IR::Instruction> instructions) {
    try {
        (void)IR::Compile(instructions);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Malformed IR accepted");
}

/**
 * @brief Build a prefix sum with per-element repetition using both control-flow frontends.
 * @param options Common optimizer policy.
 * @return Two equivalent executable programs.
 * @throws std::runtime_error When the frontends disagree.
 */
std::array<Kernel, 2> Flow(KernelOptions options) {
    const auto typed = Kernel(
        [] {
            const auto values = Input("values");
            const auto result = Buffer("result");
            const auto lane   = Tid();
            const auto total  = Local(Constant(0.f));
            ForEach([&](Value j) {
                If(j <= lane, [&] {
                    const auto k     = Local(UInt(0));
                    const auto count = j % UInt(4);
                    While(
                        [&] { return k.Get() < count; },
                        [&] {
                            const auto current = total.Get();
                            total.Set(current + values[j]);
                            const auto prior = k.Get();
                            k.Set(prior + UInt(1));
                        });
                });
            });
            result.Store(lane, total.Get());
        },
        options);
    IR::Builder graph;
    const auto  values   = graph.Add({Op::INPUT, {}, "values"});
    const auto  result   = graph.Add({Op::BUFFER, {}, "result"});
    const auto  lane     = graph.Add({Op::TID});
    const auto  total    = graph.Add({Op::LOCAL, {graph.Float(0)}});
    const auto  j        = graph.Add({Op::LOOP});
    const auto  included = graph.Add({
        Op::LE, {j, lane}
    });
    graph.Add({Op::IF, {included}});
    const auto k     = graph.Add({Op::LOCAL, {graph.Add({Op::UINT})}});
    const auto four  = graph.Add({Op::UINT, {}, {}, 4});
    const auto count = graph.Add({
        Op::REM, {j, four}
    });
    graph.Add({Op::WHILE});
    const auto next  = graph.Add({Op::GET, {k}});
    const auto enter = graph.Add({
        Op::LT, {next, count}
    });
    graph.Add({Op::TEST, {enter}});
    const auto current = graph.Add({Op::GET, {total}});
    const auto sample  = graph.Add({
        Op::LOAD, {values, j}
    });
    const auto sum     = graph.Add({
        Op::ADD, {current, sample}
    });
    graph.Add({
        Op::SET, {total, sum}
    });
    const auto prior     = graph.Add({Op::GET, {k}});
    const auto one       = graph.Add({Op::UINT, {}, {}, 1});
    const auto increment = graph.Add({
        Op::ADD, {prior, one}
    });
    graph.Add({
        Op::SET, {k, increment}
    });
    graph.Add({Op::END});
    graph.Add({Op::END});
    graph.Add({Op::END});
    const auto output = graph.Add({Op::GET, {total}});
    graph.Add({
        Op::STORE, {result, lane, output}
    });
    const auto direct = graph.Compile(options);
    if (!std::ranges::equal(typed.Nodes(), direct.Nodes()) ||
        !std::ranges::equal(typed.Buffers(), direct.Buffers())) {
        throw std::runtime_error("Different nested control flow");
    }
    return {typed, direct};
}

/**
 * @brief Exercise a guarded table lookup, an observed CAS and a contended update.
 * @param options Shared graph policy.
 * @return The same program from node and instruction-list frontends.
 * @throws std::runtime_error For different bindings or lowered instructions.
 */
std::array<Kernel, 2> Histogram(KernelOptions options) {
    const auto typed = Kernel(
        [] {
            const auto words = Table("words");
            const auto state = AtomicBuffer("state", 257);
            const auto bins  = AtomicBuffer("bins", 13);
            const auto lane  = Tid();
            If(lane < WordCount(words), [&] {
                const auto word     = ReadWord(words, lane);
                const auto previous = AtomicCas(state, lane, UInt(0), word);
                const auto changed  = AtomicLoad(state, lane) ^ previous;
                const auto bucket   = changed % UInt(13);
                (void)AtomicAdd(bins, bucket, word);
            });
        },
        options);
    IR::Builder graph;
    const auto  words = graph.Add({Op::TABLE, {}, "words"});
    const auto  state = graph.AtomicBuffer("state", 257);
    const auto  bins  = graph.AtomicBuffer("bins", 13);
    const auto  lane  = graph.Add({Op::TID});
    const auto  size  = graph.Add({Op::TABLE_SIZE, {words}});
    const auto  valid = graph.Add({
        Op::LT, {lane, size}
    });
    graph.Add({Op::IF, {valid}});
    const auto word     = graph.Add({
        Op::READ_WORD, {words, lane}
    });
    const auto previous = graph.Call("atomic_cas", {state, lane, graph.UInt(0), word});
    const auto current  = graph.Add({
        Op::ATOMIC_LOAD, {state, lane}
    });
    const auto changed  = graph.Add({
        Op::BIT_XOR, {current, previous}
    });
    const auto bucket   = graph.Add({
        Op::REM, {changed, graph.UInt(13)}
    });
    graph.Call("atomic_add", {bins, bucket, word});
    graph.Add({Op::END});
    const auto direct = graph.Compile(options);
    if (!std::ranges::equal(typed.Nodes(), direct.Nodes()) ||
        !std::ranges::equal(typed.Tables(), direct.Tables()) ||
        !std::ranges::equal(typed.Atomics(), direct.Atomics()) ||
        !std::ranges::equal(typed.AtomicLengths(), direct.AtomicLengths())) {
        throw std::runtime_error("Different atomic graph or storage layout");
    }
    return {typed, direct};
}

/**
 * @brief Verify every output word against the pinned Warp CPU fixture.
 * @param computer General-purpose adapter under test.
 * @param programs Node and instruction-list kernels with both optimizer policies.
 * @param histograms Guarded atomic programs under the same policies.
 */
void CheckFlow(
    const Computer&                             computer,
    const std::array<std::array<Kernel, 2>, 2>& programs,
    const std::array<std::array<Kernel, 2>, 2>& histograms) {
    std::ifstream                  source("benchmark/parallix/ir-flow-reference.txt");
    std::array<float, 257>         inputs{};
    std::array<std::uint32_t, 257> expected{}, words{}, states{};
    std::array<std::uint32_t, 13>  bins{};
    for (unsigned i = 0; i < inputs.size(); ++i) {
        if (!(source >> words[i] >> expected[i] >> states[i])) {
            throw std::runtime_error("Missing control-flow reference");
        }
        inputs[i] = std::bit_cast<float>(words[i]);
    }
    for (auto& bin : bins) {
        if (!(source >> bin)) {
            throw std::runtime_error("Missing histogram reference");
        }
    }
    if ((source >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Extra control-flow reference data");
    }
    const std::array tables{std::span<const std::uint32_t>(words)};
    for (const auto& pair : histograms) {
        for (const auto& kernel : pair) {
            std::array<std::uint32_t, 257> state{};
            std::array<std::uint32_t, 13>  totals{};
            for (unsigned i = 1; i < state.size(); i += 2) {
                state[i] = UINT32_MAX;
            }
            const std::array outputs{
                std::span<std::uint32_t>(state), std::span<std::uint32_t>(totals)};
            computer.Run(kernel, Dispatch{259, {}, {}, {}, tables, outputs});
            if (state != states || totals != bins) {
                throw std::runtime_error("Guarded atomic update differs from Warp");
            }
        }
    }
    const auto data = computer.Upload(inputs);
    for (const auto& pair : programs) {
        for (const auto& kernel : pair) {
            const auto result = computer.Upload(std::vector<float>(inputs.size(), -9999.f));
            computer.Run(kernel, {data, result});
            const auto actual = result.Get();
            for (unsigned i = 0; i < expected.size(); ++i) {
                if (std::bit_cast<std::uint32_t>(actual.at(i)) != expected[i]) {
                    throw std::runtime_error(
                        "Nested control flow differs from Warp at lane " + std::to_string(i));
                }
            }
        }
    }
}

/**
 * @brief Check invalid external indices and oversized offsets separately from Warp samples.
 * @param computer Execution adapter.
 */
void CheckBounds(const Computer& computer) {
    IR::Builder g;
    const auto  words  = g.AtomicBuffer("words", 6);
    const auto  matrix = g.Array(words, {2, 3}, ScalarType::U32);
    const auto  rows   = g.IndexedAtomic(matrix, g.Add({Op::TABLE, {}, "rows"}));
    const auto  mapped = g.IndexedAtomic(rows, g.Add({Op::TABLE, {}, "columns"}), 1);
    const auto  offset = g.Array(words, {2}, ScalarType::U32, g.UInt(UINT32_MAX));
    const auto  zero = g.UInt(0), one = g.UInt(1), two = g.UInt(2);
    auto        missed = g.Call("atomic_add", {matrix, zero, g.UInt(3), one});
    const auto  check  = [&](IR::Id prior) {
        missed = g.Add({
            Op::BIT_OR, {missed, prior}
        });
    };
    check(g.Call("atomic_add", {mapped, one, zero, one}));
    check(g.Add({
        Op::ATOMIC_LOAD, {mapped, zero, two}
    }));
    check(g.Call("atomic_add", {mapped, zero, two, one}));
    check(g.Call("atomic_add", {offset, one, one}));
    const auto high = g.FromWords(ScalarType::U64, one, one);
    check(g.Call("atomic_add", {words, high, one}));
    const auto negative = g.FromWords(ScalarType::I8, g.UInt(0xf9));
    check(g.Call("atomic_add", {words, negative, one}));
    /*
     * Narrow integers can be stored in private arrays even when an atomic
     * update of that width is unavailable. Check both cells for aliasing.
     */
    for (const auto type : {ScalarType::I8, ScalarType::U8, ScalarType::I16, ScalarType::U16}) {
        const auto cells = g.Zeros({2, 2}, type);
        const auto mask  = g.UInt(type == ScalarType::I8 || type == ScalarType::U8 ? 255u : 65535u);
        const auto input = g.FromWords(type, g.UInt(0x1234abcdu));
        g.Add({
            Op::STORE, {cells, one, zero, input}
        });
        const auto bits = g.Word(
            type,
            g.Add({
                Op::LOAD, {cells, one, zero}
        }));
        const auto changed = g.Add({
            Op::BIT_XOR, {bits, g.UInt(0xabcdu)}
        });
        check(g.Add({
            Op::BIT_AND, {changed, mask}
        }));
        check(g.Word(
            type,
            g.Add({
                Op::LOAD, {cells, zero, one}
        })));
    }
    const auto value = g.Add({
        Op::ADD, {missed, g.UInt(20)}
    });
    g.Call("atomic_add", {mapped, zero, one, value});
    const std::array rowMap{1u, UINT32_MAX}, columnMap{0u, 2u};
    const std::array tables{
        std::span<const std::uint32_t>(rowMap), std::span<const std::uint32_t>(columnMap)};
    for (const bool optimize : {true, false}) {
        std::array       data{1u, 2u, 3u, 4u, 5u, 6u};
        const std::array outputs{std::span<std::uint32_t>(data)};
        computer.Run(g.Compile({.optimize_ = optimize}), Dispatch{1, {}, {}, {}, tables, outputs});
        if (data != std::array{1u, 2u, 3u, 4u, 5u, 26u}) {
            throw std::runtime_error("Invalid explicit address aliased storage");
        }
    }
}

/**
 * @brief Compare both ray frontends after moving borrowed geometry through the ray.
 * @param computer Adapter executing the build and query in one batch.
 * @throws std::runtime_error For a missing rebuild or wrong closest-hit projection.
 */
void CheckDeviceRay(const Computer& computer) {
    /*
     * The plan borrows the triangle storage. Reuse both kernels across
     * depth changes and a miss without taking a host snapshot of the tree.
     */
    std::array<Triangle, 1> faces{
        Triangle{Point3{-1, -1, 2}, Point3{1, -1, 2}, Point3{0, 1, 2}}
    };
    const DeviceBvh tree{std::span<const Triangle>{faces}};
    const auto      record = [&] {
        const auto scene = tree.Bind(), out = Buffer("distance"), z = Constant(0);
        const auto hit = MeshQueryRay(scene, {z, z, z}, {z, z, Constant(1)}, Constant(10));
        out.Store(Tid(), Select(hit.hit_, hit.t_, Constant(-1)));
    };
    IR::Builder g;
    const auto  scene = tree.Bind(g), out = g.Add({Op::BUFFER, {}, "distance"});
    const auto  z   = g.Float(0);
    const auto  ray = g.Call("mesh_query_ray", {scene, z, z, z, z, z, g.Float(1), g.Float(10)}, 9);
    const auto  distance = g.Add({
        Op::SELECT, {g.Result(ray, 0), g.Result(ray, 3), g.Float(-1)}
    });
    g.Add({
        Op::STORE, {out, g.Add({Op::TID}), distance}
    });
    for (const bool optimize : {true, false}) {
        const KernelOptions options{.optimize_ = optimize};
        const std::array    kernels{Kernel(record, options), g.Compile(options)};
        for (float depth : {2.f, 7.f, -2.f}) {
            for (auto& vertex : faces.front()) {
                vertex[2] = depth;
            }
            for (const auto& kernel : kernels) {
                std::array output{-99.f};
                computer.Run(tree, kernel, output);
                if (output[0] != (depth < 0 ? -1.f : depth)) {
                    throw std::runtime_error("Wrong device-built mesh ray distance");
                }
            }
        }
    }
}

/**
 * @brief Exercise both frontends, optimization and device execution.
 */
void Verify() {
    /*
     * Force a visible store after selection. Invalid query families and
     * escaped cursors must fail even when the result would be dead.
     */
    for (unsigned test = 0; test < 4; ++test) {
        IR::Builder g;
        const auto  table = g.Add({Op::TABLE, {}, "tree"});
        const auto  out   = g.Add({Op::BUFFER, {}, "output"});
        const auto  lane = g.Add({Op::TID}), z = g.Float(0);
        const auto  condition = g.Add({
            Op::LT, {lane, g.UInt(1)}
        });
        const auto  box       = g.Call("bvh_query_aabb", {table, z, z, z, z, z, z});
        if (test == 1) {
            g.Add({Op::IF, {condition}});
        }
        const auto other =
            g.Call(test == 0 ? "mesh_query_sphere" : "bvh_query_sphere", {table, z, z, z, z});
        if (test == 1) {
            g.Add({Op::END});
        }
        g.Add({
            Op::SELECT, {test == 2 ? z : condition, box, test == 3 ? lane : other}
        });
        g.Add({
            Op::STORE, {out, lane, z}
        });
        try {
            (void)g.Compile();
        } catch (const std::invalid_argument&) {
            continue;
        }
        throw std::runtime_error("Invalid spatial cursor selection accepted");
    }

    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, ScalarType::U32, {2, 0}}
    });
    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, ScalarType::U32, {1, 1, 1, 1, 1}}
    });
    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, ScalarType::U64, {1}}
    });
    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 2, {}, ScalarType::U32, {2}}
    });
    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, ScalarType::U32, {65536, 65536}}
    });
    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, ScalarType::U32, {2, 3}},
        {Op::TID},
        {Op::ATOMIC_LOAD, {0, 1}}
    });
    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, ScalarType::U32, {2, 3}},
        {Op::TABLE, {}, "map"},
        {Op::CALL, {0, 1}, "indexed_atomic", 2}
    });
    Reject({
        {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, ScalarType::U32, {2, 3}},
        {Op::TABLE, {}, "map"},
        {Op::CALL, {0, 1}, "indexed_atomic"},
        {Op::CALL, {2, 1}, "indexed_atomic"}
    });
    Reject({
        {Op::UINT},
        {Op::CALL, {0}, "from_words", 0, {}, ScalarType::U64}
    });
    Reject({
        {Op::UINT},
        {Op::CALL, {0}, "word", 1, {}, ScalarType::U32}
    });
    Reject({
        {Op::UINT},
        {Op::CALL, {0}, "word", 0, {}, ScalarType::F32}
    });
    for (const auto type : {ScalarType::I8, ScalarType::U8, ScalarType::I16, ScalarType::U16}) {
        Reject({
            {Op::ATOMIC_BUFFER, {}, "bad", 0, {}, type, {1}},
            {Op::UINT},
            {Op::CALL, {1}, "from_words", 0, {}, type},
            {Op::CALL, {0, 1, 2}, "atomic_add"}
        });
    }

    Reject({
        {Op::ATOMIC_BUFFER, {}, "empty"}
    });
    Reject({
        {Op::TABLE, {}, "table", 1}
    });
    Reject({
        {Op::TABLE, {}, "table"},
        {Op::UINT},
        {Op::ATOMIC_LOAD, {0, 1}}
    });
    Reject({{Op::WHILE}});
    Reject({{Op::WHILE}, {Op::END}});
    Reject({
        {Op::TID},
        {Op::IF, {0}},
        {Op::END}
    });
    Reject({
        {Op::TID},
        {Op::WHILE},
        {Op::TEST, {0}},
        {Op::END}
    });
    Reject({
        {Op::TID},
        {Op::LT, {0, 0}},
        {Op::TEST, {1}}
    });
    Reject({
        {Op::TID},
        {Op::LT, {0, 0}},
        {Op::WHILE},
        {Op::TEST, {1}},
        {Op::TEST, {1}},
        {Op::END}
    });
    Reject({
        {Op::LOOP},
        {Op::END},
        {Op::CAST, {0}}
    });
    Reject({
        {Op::LOOP},
        {Op::INPUT, {}, "hidden"},
        {Op::END}
    });
    Reject({
        {Op::LOOP},
        {Op::CALL, {}, "tid", 0, 2},
        {Op::END},
        {Op::RESULT, {1}}
    });
    Reject({
        {Op::LITERAL},
        {Op::LOOP},
        {Op::CALL, {0}, "float32"},
        {Op::END},
        {Op::LOOP},
        {Op::NEG, {2}},
        {Op::END}
    });
    Reject({{Op::MUL}});
    Reject({
        {Op::NEG, {0}}
    });
    Reject({
        {Op::TID, {}, "unexpected"}
    });
    Reject({{Op::END}});
    Reject({
        {Op::TID},
        {Op::LOAD, {0, 0}}
    });
    Reject({
        {Op::BUFFER, {}, "out"},
        {Op::TID},
        {Op::LITERAL},
        {Op::STORE, {0, 1, 2}},
        {Op::NEG, {3}}
    });
    Reject({
        {Op::CALL, {}, "grad"}
    });

    Reject({
        {Op::TID, {}, {}, 0, 1}
    });
    Reject({
        {Op::TID},
        {Op::RESULT, {0}}
    });
    Reject({
        {Op::CALL, {}, "tid", 0, 2},
        {Op::RESULT, {0}, {}, 2}
    });
    Reject({
        {Op::CALL, {}, "tid", 0, 2},
        {Op::CAST, {0}}
    });
    Reject({
        {Op::CALL, {}, "vjp", 0, 1}
    });
    Reject({
        {Op::LITERAL},
        {Op::CALL, {0, 0}, "gradients", 0, 2}
    });
    Reject({
        {Op::CALL, {}, "bfloat16"}
    });
    Reject({
        {Op::CALL, {}, "tid", 0, 5}
    });

    /*
     * Projection order may differ from declaration order. Reusing a
     * projection must not expand the multidimensional index twice.
     */
    IR::Builder coordinates;
    const auto  axes   = coordinates.Call("tid", {}, 2);
    const auto  column = coordinates.Result(axes, 1);
    const auto  row    = coordinates.Result(axes, 0);
    const auto  sum    = coordinates.Add({
        Op::ADD, {row, column}
    });
    const auto  value  = coordinates.Add({Op::CAST, {sum}});
    const auto  target = coordinates.Add({Op::BUFFER, {}, "out"});
    const auto  lane   = coordinates.Add({Op::TID});
    coordinates.Add({
        Op::STORE, {target, lane, value}
    });
    const auto grid      = coordinates.Compile();
    const auto gridNodes = Kernel([] {
        const auto [i, j] = Tid<2>();
        const auto total  = Float(i + j);
        const auto output = Buffer("out");
        output.Store(Tid(), total);
    });
    if (!std::ranges::equal(grid.Nodes(), gridNodes.Nodes())) {
        throw std::runtime_error("Unexpected multi-result expansion");
    }

    const auto body = [] {
        const auto input = Input("x");
        const auto i     = Tid();
        const auto x     = input[i];
        const auto y     = x * x;
        const auto g     = Grad(y, x);
        Buffer("out").Store(i, g);
    };
    const auto          typed = Kernel(body);
    const KernelOptions debug{.optimize_ = false};
    const auto          raw = Kernel(body, debug);
    IR::Builder         b;
    const auto          input = b.Add({Op::INPUT, {}, "x"});
    const auto          i     = b.Add({Op::TID});
    const auto          x     = b.Add({
        Op::LOAD, {input, i}
    });
    const auto          y     = b.Add({
        Op::MUL, {x, x}
    });
    const auto          g     = b.Add({
        Op::CALL, {y, x},
         "grad"
    });
    const auto          out   = b.Add({Op::BUFFER, {}, "out"});
    b.Add({
        Op::STORE, {out, i, g}
    });
    const auto direct      = b.Compile();
    const auto unoptimized = b.Compile(debug);
    if (!std::ranges::equal(raw.Nodes(), unoptimized.Nodes())) {
        throw std::runtime_error("Different unoptimized graphs");
    }
    const auto replay = IR::Compile(b.Instructions());
    if (!std::ranges::equal(typed.Graph().Nodes(), direct.Graph().Nodes()) ||
        !std::ranges::equal(typed.Nodes(), replay.Nodes())) {
        throw std::runtime_error("Different optimized graphs");
    }

    /*
     * A repeated target must receive the full gradient twice. With
     * no seed, the grouped derivative must use the default unit seed.
     */
    IR::Builder grouped;
    const auto  source      = grouped.Add({Op::INPUT, {}, "x"});
    const auto  position    = grouped.Add({Op::TID});
    const auto  snapshot    = grouped.Add({
        Op::LOAD, {source, position}
    });
    const auto  number      = grouped.Call("float32", {snapshot});
    const auto  product     = grouped.Add({
        Op::MUL, {number, number}
    });
    const auto  pair        = grouped.Gradients(product, std::array{number, number});
    const auto  doubled     = grouped.Add({
        Op::ADD, {pair.at(0), pair.at(1)}
    });
    const auto  destination = grouped.Add({Op::BUFFER, {}, "out"});
    grouped.Add({
        Op::STORE, {destination, position, doubled}
    });
    const auto repeated = grouped.Compile();

    const auto index = Kernel([] {
        const auto lane  = Tid();
        const auto width = UInt(2) * UInt(4);
        Buffer("out").Store(
            lane,
            Float(
                (lane + UInt(0)) * UInt(1) / width + lane % UInt(8) + (UInt(UINT32_MAX) + UInt(1)) +
                UInt(1) / UInt(0)));
    });
    bool       shift = false, mask = false;
    for (const auto& node : index.Nodes()) {
        shift |= node.op_ == Op::SHR;
        mask |= node.op_ == Op::BIT_AND;
        if (node.op_ == Op::MUL || node.op_ == Op::DIV || node.op_ == Op::REM) {
            throw std::runtime_error("Missed constant operation");
        }
    }
    if (!shift || !mask) {
        throw std::runtime_error("Missing index reduction");
    }

    const auto arithmetic = [] {
        const auto i     = Tid();
        const auto exact = (Constant(2.f) + Constant(3.f)) * Constant(5.f) / Constant(2.f);
        Buffer("out").Store(i, exact);
    };
    const auto constants = Kernel(arithmetic);
    const auto baseline  = Kernel(arithmetic, debug);
    if (baseline.Nodes().size() <= constants.Nodes().size()) {
        throw std::runtime_error("Optimizer switch ignored");
    }
    for (const auto& node : constants.Nodes()) {
        if (node.op_ != Op::TID && node.op_ != Op::BUFFER && node.op_ != Op::STORE &&
            node.op_ != Op::LITERAL) {
            throw std::runtime_error("Constant arithmetic survived");
        }
    }
    const auto sensitive = Kernel([] {
        const auto i = Tid();
        Buffer("zero").Store(i, Constant(-0.f) * Constant(2.f));
        Buffer("round").Store(i, Constant(16777216.f) + Constant(1.f));
        Buffer("tiny").Store(i, Constant(std::numeric_limits<float>::min()) / Constant(2.f));
        Buffer("overflow").Store(i, Constant(std::numeric_limits<float>::max()) * Constant(2.f));
    });
    if (std::ranges::count(sensitive.Nodes(), Op::MUL, &Node::op_) != 2 ||
        std::ranges::count(sensitive.Nodes(), Op::ADD, &Node::op_) != 1 ||
        std::ranges::count(sensitive.Nodes(), Op::DIV, &Node::op_) != 1) {
        throw std::runtime_error("Unsafe floating point fold");
    }
    const auto       shared = Kernel([] {
        const auto lane  = Tid();
        const auto width = UInt(8);
        Buffer("out").Store(lane, Float(lane / width + width));
    });
    const std::array programs{Flow({}), Flow(debug)};
    const std::array histograms{Histogram({}), Histogram(debug)};
    for (const auto& device : Devices()) {
        if (IsTensorBackend(device.backend_)) {
            continue;
        }
        Computer computer(device);
        CheckFlow(computer, programs, histograms);
        CheckBounds(computer);
        CheckDeviceRay(computer);
        TestAtomicIR(computer);
        const auto data   = computer.Upload({-3.f, -0.5f, 1.f, 8.f});
        const auto result = computer.Zeros(4);
        for (const auto* kernel : {&typed, &direct, &replay, &raw, &unoptimized}) {
            computer.Run(*kernel, {data, result});
            if (result.Get() != std::vector<float>{-6, -1, 2, 16}) {
                throw std::runtime_error("Wrong gradient");
            }
        }
        computer.Run(repeated, {data, result});
        if (result.Get() != std::vector<float>{-12, -2, 4, 32}) {
            throw std::runtime_error("Grouped derivative lost a repeated target");
        }
        const auto lanes = computer.Zeros(67);
        computer.Run(index, lanes);
        const auto actual = lanes.Get();
        for (unsigned lane = 0; lane < 67; ++lane) {
            if (actual.at(lane) != float(lane / 8 + lane % 8)) {
                throw std::runtime_error("Wrong index after folding");
            }
        }
        computer.Run(shared, lanes);
        const auto offsets = lanes.Get();
        for (unsigned lane = 0; lane < 67; ++lane) {
            if (offsets.at(lane) != float(lane / 8 + 8)) {
                throw std::runtime_error("Shared divisor changed");
            }
        }
        computer.Run(constants, result);
        if (result.Get() != std::vector<float>(4, 12.5f)) {
            throw std::runtime_error("Wrong precomputed literal");
        }
        std::cout << "IR checks passed " << Name(device.backend_) << std::endl;
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the frontend consistency suite.
 * @return Zero on success.
 */
int main() {
    XOS::Parallix::Verify();
}
