/**
 * @file tile-adjoint.cc
 * @brief Replay typed Warp CPU tiled launches and seeded reverse sweeps.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/tile-write.h>
#include <parallix/core/nodes/warp-tile.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief The first forty-four programs include three independent input adjoints.
 */
constexpr std::array kPrograms{
    "copy",
    "sum",
    "dot",
    "broadcast",
    "axpy",
    "square",
    "mul",
    "triple",
    "transpose",
    "product",
    "accumulate",
    "compose",
    "eight",
    "dynamic",
    "shared_add",
    "shared_sub",
    "shared_mul",
    "post_mul",
    "pre_mul",
    "shared_div",
    "post_div",
    "pre_div",
    "shared_neg",
    "transfer",
    "extract2",
    "extract3",
    "extract4",
    "reshape",
    "assign",
    "overlap",
    "axis",
    "columns",
    "astype",
    "indexed",
    "indexed_load",
    "indexed_store",
    "scatter_add1",
    "scatter_add2",
    "scatter_add3",
    "scatter_add4",
    "scatter_masked1",
    "scatter_masked2",
    "scatter_masked3",
    "scatter_masked4",
    "scan",
    "exclusive",
    "scan_min",
    "scan_max",
    "minimum",
    "maximum",
    "argmin",
    "argmax",
    "sort",
    "diagonal",
    "range",
    "ones",
    "zeros",
    "full",
    "ones_tuple",
    "zeros_tuple",
    "full_tuple",
    "bits_and",
    "bits_or",
    "bits_xor",
    "empty_int",
    "thread_tuple",
    "thread_int"};

/**
 * @brief Construct rank-specific dynamic coordinates for masked and additive writes.
 * @param name Scatter case encoding rank and update mode.
 * @param x Initial tile elements.
 * @param y Contributions, one per lane.
 * @return Updated tile after all active writers.
 * @throws std::logic_error For an invalid recording or shape.
 */
Value ScatterProgram(std::string_view name, Value x, Value y) {
    const auto         group = Tid() / UInt(64), lane = TileLane();
    const bool         add     = name.starts_with("scatter_add");
    const auto         k       = (lane * UInt(5) + UInt(3) + group) % UInt(add ? 37 : 64);
    const auto         enabled = UInt(0) < (((lane + group) % UInt(3)) ^ UInt(1));
    const auto         rank    = name.back() - '0';
    const auto         shape   = rank == 1   ? TileShape{64}
                                 : rank == 2 ? TileShape{8, 8}
                                 : rank == 3 ? TileShape{4, 4, 4}
                                             : TileShape{2, 4, 4, 2};
    std::vector<Value> args{TileReshape(x, shape)};
    unsigned           stride = 64;
    for (int dimension : shape) {
        stride /= dimension;
        args.push_back(k / UInt(stride) % UInt(dimension));
    }
    args.push_back(y);
    args.push_back(enabled);
    return Warp::Apply(add ? "tile_scatter_add" : "tile_scatter_masked", args);
}

/**
 * @brief Preserve repeated arguments through the eight-input named adapter.
 * @param values Borrowed scalar registers in Warp argument order.
 * @return Sum of four products.
 */
Value Pairs(std::span<const Value> values) {
    return values[0] * values[1] + values[2] * values[3] + values[4] * values[5] +
           values[6] * values[7];
}

/**
 * @brief Build the expression associated with one differentiable Warp program.
 * @param name Program identifier from the pinned sequence.
 * @param x First input register.
 * @param y Second input register.
 * @param z Third input register.
 * @return One scalar register per lane.
 * @throws std::logic_error For an unsupported program or an invalid expression.
 */
Value Expression(std::string_view name, Value x, Value y, Value z) {
    if (name == "copy") {
        return x;
    }
    if (name == "sum") {
        return TileBroadcast(TileSum(x));
    }
    if (name == "dot") {
        return TileBroadcast(TileDot(x, y));
    }
    if (name == "broadcast") {
        return TileBroadcast(x);
    }
    if (name == "axpy" || name == "dynamic") {
        const auto index =
            name == "axpy" ? UInt(0) : (Tid() / UInt(64) * UInt(17) + UInt(3)) % UInt(64);
        return TileAxpy(TileExtract(z, index), x, y);
    }
    if (name == "square") {
        return TileMap(x, [](Value a) { return a * a; });
    }
    if (name == "mul") {
        return TileMap(x, y, [](Value a, Value b) { return a * b; });
    }
    if (name == "triple") {
        return TileMap({x, y, z}, [](std::span<const Value> v) { return v[0] * v[1] + v[2]; });
    }
    if (name == "eight") {
        const auto op = Warp::TileFunction(Pairs);
        return Warp::Apply("tile_map", std::array{op, x, y, z, x, y, z, x, y});
    }
    if (name == "transpose") {
        return TileTranspose(x);
    }
    if (name == "product") {
        return TileMatMul(x, y);
    }
    if (name == "accumulate") {
        return Warp::Apply("tile_matmul", std::array{x, y, z});
    }
    if (name == "compose") {
        return TileMatMul(TileTranspose(x), TileMap(x, y, [](Value a, Value b) { return a * b; }));
    }
    if (name.starts_with("scatter_")) {
        return ScatterProgram(name, x, y);
    }
    if (name == "transfer") {
        return Untile(Tile(x) * 2.0);
    }
    if (name.starts_with("shared_")) {
        const auto a = TileReshape(x, {64});
        if (name == "shared_neg") {
            return TileRead(-a);
        }
        const auto b = TileReshape(y, {64});
        if (name == "shared_add") {
            return TileRead(a + b);
        }
        if (name == "shared_sub") {
            return TileRead(a - b);
        }
        return TileRead(name == "shared_mul" ? a * b : a / b);
    }
    if (name.starts_with("pre_") || name.starts_with("post_")) {
        const auto scale = TileExtract(y, UInt(0)), a = TileReshape(x, {64});
        const bool pre = name.starts_with("pre_");
        if (name.ends_with("mul")) {
            return TileRead(pre ? scale * a : a * scale);
        }
        return TileRead(pre ? scale / a : a / scale);
    }
    if (name.starts_with("extract")) {
        const auto         k     = (Tid() / UInt(64) * UInt(17) + UInt(13)) % UInt(64);
        const auto         shape = name == "extract2"   ? TileShape{8, 8}
                                   : name == "extract3" ? TileShape{4, 4, 4}
                                                        : TileShape{2, 4, 4, 2};
        std::vector<Value> args{TileReshape(x, shape)};
        unsigned           stride = 64;
        for (int extent : shape) {
            stride /= extent;
            args.push_back(k / UInt(stride) % UInt(extent));
        }
        return y * Warp::Apply("tile_extract", args);
    }
    if (name == "reshape") {
        const auto plane = TileSqueeze(TileReshape(x, {1, 8, 1, 8}), {0, -2});
        return TileRead(TileReshape(TileTranspose(plane), {64}));
    }
    if (name == "assign" || name == "overlap") {
        const auto dst = TileReshape(x, {64});
        if (name == "assign") {
            TileAssign(dst, TileView(y, {5}, {12}, {2}), {19});
        } else {
            TileAssign(dst, TileView(dst, {0}, {51}), {13});
        }
        return TileRead(dst);
    }
    if (name == "axis" || name == "columns") {
        return TileRead(
            Warp::Apply(
                "tile_sum", std::array{TileReshape(x, {8, 8}), UInt(name == "axis" ? 0 : 1)}));
    }
    if (name == "astype") {
        const auto half = TileAsType(TileReshape(x, {64}), TileType::F16);
        return TileRead(TileAsType(half, TileType::F32));
    }
    if (name == "indexed") {
        return TileSliceIndexed(x, ToUInt(y));
    }
    if (name == "indexed_load") {
        return TileLoadIndexed(TileReshape(x, {64}), ToUInt(y));
    }
    if (name == "indexed_store") {
        return TileStoreIndexed(ToUInt(y), x);
    }
    throw std::invalid_argument("Unknown differentiable tile program");
}

/**
 * @brief Evaluate a non-differentiable distributed operation.
 * @param name Program identifier, excluding the two-result sort.
 * @param x First input tile.
 * @param y Diagonal input when used.
 * @return One tile element for the current lane.
 * @throws std::logic_error For an unsupported operation or recording.
 */
Value Forward(std::string_view name, Value x, Value y) {
    if (name.starts_with("bits_")) {
        const auto a    = TileAsType(TileReshape(x, {64}), TileType::U32);
        const auto b    = TileAsType(TileReshape(y, {64}), TileType::U32);
        const auto bits = name == "bits_and" ? a & b : name == "bits_or" ? a | b : a ^ b;
        return TileRead(TileAsType(bits, TileType::F32));
    }
    if (name == "empty_int") {
        const auto dst = Warp::Apply("tile_empty", std::array{UInt(64)});
        TileAssign(dst, x);
        return TileRead(dst);
    }
    if (name == "thread_tuple" || name == "thread_int") {
        const auto shape = name == "thread_tuple" ? Warp::Dimensions({8, 8}) : UInt(64);
        return TileRead(Warp::Apply("tile_from_thread", std::array{shape, x, UInt(0)}));
    }
    if (name == "scan") {
        return TileScanInclusive(x);
    }
    if (name == "exclusive") {
        return TileScanExclusive(x);
    }
    if (name == "scan_min") {
        return TileScanMinInclusive(x);
    }
    if (name == "scan_max") {
        return TileScanMaxInclusive(x);
    }
    if (name == "minimum") {
        return TileMin(x);
    }
    if (name == "maximum") {
        return TileMax(x);
    }
    if (name == "argmin") {
        return Float(TileArgMin(x));
    }
    if (name == "argmax") {
        return Float(TileArgMax(x));
    }
    if (name == "diagonal") {
        return TileDiagAdd(x, y);
    }
    if (name == "range") {
        return TileArange();
    }
    if (name == "ones" || name == "ones_tuple") {
        return TileOnes();
    }
    if (name == "zeros" || name == "zeros_tuple") {
        return TileZeros();
    }
    if (name == "full" || name == "full_tuple") {
        return TileFull(Constant(-3.5f));
    }
    throw std::invalid_argument("Unknown forward tile program");
}

/**
 * @brief Build one kernel containing all forward and reverse work for the case.
 * @param name Name of the Warp CPU program.
 * @param width One primal, a sorted pair, or one primal and three gradients.
 * @return Immutable kernel reusable across devices.
 * @throws std::logic_error For a bad tile or unsupported derivative.
 */
Kernel Program(std::string_view name, unsigned width) {
    return Kernel([=] {
        const auto x    = TileLoad(Input("x"));
        const auto y    = TileLoad(Input("y"));
        const auto z    = TileLoad(Input("z"));
        const auto seed = TileLoad(Input("seed"));
        const auto out  = Buffer("out");
        if (width == 4) {
            const auto result = Expression(name, x, y, z);
            const auto grads  = Gradients(result, std::array{x, y, z}, seed);
            TileStore(out, result);
            TileStore(Buffer("dx"), grads[0]);
            TileStore(Buffer("dy"), grads[1]);
            TileStore(Buffer("dz"), grads[2]);
        } else if (width == 2) {
            const auto pair = TileSort(x, y);
            TileStore(out, pair[0]);
            TileStore(Buffer("payload"), pair[1]);
        } else {
            TileStore(out, Forward(name, x, y));
        }
    });
}

/**
 * @brief Validate implicit seeds and nonuniform gathers through padded intermediate lanes.
 * @param computer Selected execution path.
 * @throws std::runtime_error On any incorrect tail, replication or accumulation.
 */
void CheckTail(const Computer& computer) {
    const auto kernel = Kernel([] {
        const auto x      = TileLoad(Input("x"));
        const auto owner  = (TileLane() * UInt(7)) % UInt(13);
        const auto maybe  = Select(TileLane() < UInt(50), owner, UInt(64));
        const auto chosen = TileTranspose(TileExtract(x, maybe));
        TileStore(Buffer("gather"), Grad(chosen, x));
        TileStore(Buffer("sum"), Grad(TileSum(x), x));
        TileStore(Buffer("identity"), Grad(TileTranspose(TileTranspose(x)), x));
    });
    for (unsigned size : {1u, 7u, 17u, 63u, 64u, 65u, 131u}) {
        std::vector<float> x(size, 1), gather(size, -1), sum(size, -1), identity(size, -1);
        const std::array   buffers{
            std::span(x), std::span(gather), std::span(sum), std::span(identity)};
        computer.Run(kernel, Dispatch{size, buffers});

        /*
         * Compute the transposed lane addresses independently on the host.
         * Some valid outputs use a padded lane between the two exchanges.
         */
        for (unsigned start = 0; start < size; start += 64) {
            const auto               count = std::min(size - start, 64u);
            std::array<unsigned, 64> totals{};
            for (unsigned i = 0; i < count; ++i) {
                const auto peer = (i % 8) * 8 + i / 8;
                if (peer < 50) {
                    ++totals[(peer * 7) % 13];
                }
            }
            for (unsigned i = 0; i < count; ++i) {
                if (gather[start + i] != totals[i] || sum[start + i] != count ||
                    identity[start + i] != 1) {
                    throw std::runtime_error(
                        "Tile tail adjoint mismatch at size " + std::to_string(size));
                }
            }
        }
    }
}

/**
 * @brief Ensure a final precision conversion does not reintroduce padding contributions.
 * @param computer Selected device.
 * @throws std::runtime_error For a derivative that counts padding as live output.
 */
void CheckMixedTail(const Computer& computer) {
    const auto kernel = Kernel([] {
        const auto x     = TileLoad(Input("x"));
        const auto total = TileSum(x);
        TileStore(Buffer("half"), Grad(Float16(total), x, Float16(2)));
        TileStore(Buffer("brain"), Grad(BFloat16(total), x, BFloat16(3)));
        TileStore(Buffer("wide"), Grad(Float64(total), x, Float64(4)));
    });

    /*
     * One full workgroup and one partial workgroup share a single dispatch.
     * All values and expected derivatives are exact in all four precisions.
     */
    constexpr unsigned kCount = 71;
    std::vector<float> x(kCount, 1), half(kCount), brain(kCount), wide(kCount);
    const std::array   buffers{std::span(x), std::span(half), std::span(brain), std::span(wide)};
    computer.Run(kernel, Dispatch{kCount, buffers});
    for (unsigned lane = 0; lane < kCount; ++lane) {
        const auto count = lane < 64 ? 64.0f : 7.0f;
        if (half[lane] != 2 * count || brain[lane] != 3 * count || wide[lane] != 4 * count) {
            std::cerr << "Mixed tile gradient lane " << lane << " got " << half[lane] << ' '
                      << brain[lane] << ' ' << wide[lane] << '\n';
            throw std::runtime_error("Mixed tile adjoint mismatch");
        }
    }
}

/**
 * @brief Verify alias snapshots before and after a reversed overlapping assignment.
 * @param computer Device executing both the primal and the independent adjoint checks.
 * @throws std::runtime_error For lost aliases, padding errors or invalid coordinates.
 */
void CheckAliases(const Computer& computer) {
    const auto         kernel = Kernel([] {
        const auto x       = TileLoad(Input("x"));
        const auto shared  = TileReshape(x, {64});
        const auto before  = TileRead(shared);
        const auto reverse = TileView(shared, {63}, {64}, {-1});
        TileAssign(shared, reverse);
        const auto weights = Float(TileLane()) + 1.0f;
        const auto after   = TileRead(shared);
        TileStore(Buffer("after"), after);
        TileStore(Buffer("joint"), Grad(2.0f * before + after, x, weights));

        /*
         * Restrict the view to three reversed rows. The two-dimensional
         * reduction sees every second column, with no weights in padding.
         */
        const auto grid    = TileReshape(shared, {8, 8});
        const auto part    = TileView(grid, {6, 1}, {3, 4}, {-2, 2});
        const auto reduced = TileSum(part, 1);
        const auto seed    = TileView(weights, {0}, {3});
        TileStore(Buffer("axis"), Grad(reduced, x, seed));
        const auto invalid = TileExtract(grid, std::array{UInt(0), UInt(8)});
        TileStore(Buffer("invalid"), invalid);
        TileStore(Buffer("invalid_grad"), Grad(invalid, x));
        const auto shortTile =
            Warp::Apply("tile_from_thread", std::array{Warp::Dimensions({2, 3}), x, UInt(7)});
        TileStore(Buffer("short"), TileRead(shortTile));
        const auto row = TileLane() / UInt(3);
        const auto col = TileLane() % UInt(3);
        TileStore(Buffer("mixed"), TileExtract(shortTile, std::array{row, col}));
        TileStore(Buffer("overflow"), TileExtract(grid, std::array{UInt(0x20000000u), col}));
    });
    constexpr unsigned kLanes = 128;
    std::vector<float> x(kLanes), after(kLanes), joint(kLanes), axis(kLanes), invalid(kLanes, 1),
        slope(kLanes, 1), broadcast(kLanes, 1), mixed(kLanes, 1), overflow(kLanes, 1);
    for (unsigned i = 0; i < kLanes; ++i) {
        x[i] = static_cast<float>(i + 1);
    }
    const std::array bindings{
        std::span(x),
        std::span(after),
        std::span(joint),
        std::span(axis),
        std::span(invalid),
        std::span(slope),
        std::span(broadcast),
        std::span(mixed),
        std::span(overflow)};
    computer.Run(kernel, Dispatch{kLanes, bindings});
    for (unsigned i = 0; i < kLanes; ++i) {
        const auto lane = i % 64, reverse = 63 - lane;
        const auto row = reverse / 8, col = reverse % 8;
        const auto expected = col % 2 && row >= 2 && row % 2 == 0 ? 1 + (6 - row) / 2 : 0;
        if (after[i] != x[i - lane + reverse] || joint[i] != 2 * (lane + 1) + reverse + 1 ||
            axis[i] != expected || overflow[i] != 0 || mixed[i] != broadcast[i] ||
            invalid[i] != 0 || slope[i] != 0 || broadcast[i] != (lane < 6 ? x[i - lane + 7] : 0)) {
            throw std::runtime_error("Shared tile snapshot mismatch at " + std::to_string(i));
        }
    }
}

/**
 * @brief Reject malformed axes, nested tile operations and mismatched cotangent shapes.
 * @throws std::runtime_error When graph recording accepts an invalid request.
 */
void CheckInvalid() {
    (void)Kernel([] {
        const auto x      = TileLoad(Input("x"));
        const auto grid   = TileReshape(x, {8, 8});
        const auto reject = [](auto fn) {
            try {
                (void)fn();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Accepted invalid shared tile expression");
        };
        reject([&] { return TileFromThread({9, 8}, x, UInt(0)); });
        reject([&] { return TileSum(grid, 2); });
        reject([&] { return TileSum(grid, -1); });
        reject([&] { return TileExtract(grid, std::array{UInt(1), UInt(2), UInt(3)}); });
        reject([&] { return grid * TileReshape(x, {64}); });
        reject([&] { return Grad(grid, x, TileReshape(x, {64})); });
        reject([&] { return Warp::Apply("tile_sum", std::array{grid, TileLane()}); });
        TileStore(Buffer("out"), x);
    });
}

/**
 * @brief Validate every observed output against Warp and print the fixed raw words.
 * @param path Text file from the pinned Warp generator.
 * @param devices Reusable execution contexts with the portable CPU first.
 * @param selected Optional single case to reproduce without certifying the suite.
 * @throws std::runtime_error For malformed input, a dispatch failure or unequal words.
 */
void Replay(const char* path, std::span<const Computer> devices, std::string_view selected) {
    if (!selected.empty() && std::ranges::find(kPrograms, selected) == kPrograms.end()) {
        throw std::invalid_argument("Unknown tile program");
    }
    std::ifstream input(path);
    unsigned      groups = 0, seed = 0;
    bool          mismatch = false;
    for (unsigned i = 0; i < kPrograms.size(); ++i) {
        std::string   name;
        std::uint64_t blocks = 0, key = 0, width = 0;
        if (!(input >> name >> blocks >> key >> width) || name != kPrograms[i] || !blocks ||
            blocks > 4096 || key > UINT32_MAX || (i && (seed != key || blocks != groups)) ||
            width != (i < 44           ? 4u
                      : name == "sort" ? 2u
                                       : 1u)) {
            throw std::runtime_error("Invalid tile program header");
        }
        groups                                = static_cast<unsigned>(blocks);
        seed                                  = static_cast<unsigned>(key);
        const unsigned                  lanes = groups * 64;
        const bool                      raw   = groups == 5 && seed == 2915847923u;
        std::vector<std::vector<float>> data(4 + width, std::vector<float>(lanes));
        std::vector<std::span<float>>   bindings(data.begin(), data.end());
        std::vector<std::uint32_t>      expected(lanes * width);

        /*
         * Four independent input columns precede each lane's expected
         * outputs. Reuse the input storage while poisoning all outputs.
         */
        for (unsigned lane = 0; lane < lanes; ++lane) {
            for (unsigned column = 0; column < data.size(); ++column) {
                std::uint64_t word = 0;
                if (!(input >> word) || word > UINT32_MAX) {
                    throw std::runtime_error("Invalid tile adjoint reference");
                }
                const auto bits = static_cast<std::uint32_t>(word);
                if (column < 4) {
                    data[column][lane] = std::bit_cast<float>(bits);
                } else {
                    expected[lane * width + column - 4] = bits;
                }
            }
        }
        if (!selected.empty() && name != selected) {
            continue;
        }
        const auto kernel = Program(name, static_cast<unsigned>(width));
        for (const auto& computer : devices) {
            const auto& device = computer.Target();
            for (auto out : std::span(bindings).subspan(4)) {
                std::ranges::fill(out, std::numeric_limits<float>::quiet_NaN());
            }
            try {
                computer.Run(kernel, Dispatch{lanes, bindings});
            } catch (const std::exception& error) {
                throw std::runtime_error(
                    name + " " + std::string(Name(device.backend_)) + " " + error.what());
            }

            /*
             * Preserve raw signed zeros. Count forward and reverse differences
             * separately and print the first reproducing location on failure.
             */
            std::vector<std::uint32_t> actual(expected.size());
            unsigned                   forward = 0, gradient = 0;
            for (unsigned j = 0; j < expected.size(); ++j) {
                actual[j] = std::bit_cast<std::uint32_t>(data[4 + j % width][j / width]);
                if (actual[j] != expected[j]) {
                    if (!forward && !gradient) {
                        std::cerr << "Tile adjoint mismatch " << Name(device.backend_) << ' '
                                  << name << " lane " << j / width << " column " << j % width
                                  << " Warp 0x" << std::hex << expected[j] << " device 0x"
                                  << actual[j] << std::dec << '\n';
                    }
                    ++(width == 4 && j % width ? gradient : forward);
                }
            }
            std::cout << "PARALLIX_TILE_ADJOINT," << Name(device.backend_) << ',' << device.index_
                      << ',' << name << ',' << groups << ',' << seed << ',' << width << ','
                      << forward << ',' << gradient;
            if (raw) {
                for (const auto word : actual) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
            mismatch |= forward || gradient;
        }
    }
    if (mismatch) {
        throw std::runtime_error("Tile adjoint comparison failed");
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing tile program data");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Check partial groups and every ordered Warp program.
 * @param argc Command-line length.
 * @param argv Optional mode, fixture path and isolated case.
 * @return Zero only when all selected devices match exactly.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 4 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument(
                "Expected cpu or all followed by optional fixture path and case");
        }
        std::vector<Computer> computers;
        computers.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    computers.emplace_back(device);
                }
            }
        }
        if (argc == 4) {
            Replay(argv[2], computers, argv[3]);
            std::cout << "Isolated case passed " << argv[3] << std::endl;
            return 0;
        }
        CheckInvalid();
        for (const auto& computer : computers) {
            CheckAliases(computer);
            CheckTail(computer);
            CheckMixedTail(computer);
        }
        Replay(
            argc == 3 ? argv[2] : "benchmark/parallix/tile-adjoint-reference.txt", computers, {});
        std::cout << "Tile adjoint checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
