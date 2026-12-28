/**
 * @file atomic-views.cc
 * @brief Compare indexed and segmented atomic adjoints with native Warp CPU commands.
 */

#include <parallix/core/computer.h>
#include <parallix/core/nodes/fabric.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/task-graph.h>

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Sixteen disjoint writes followed by seven sets of three competing updates.
 */
constexpr unsigned kLanes = 37, kUnique = 16;

/**
 * @brief Physical allocation contains holes and an empty Fabric bucket.
 */
constexpr std::array<FabricBucket, 7> kBuckets{
    {{87, 1}, {4, 3}, {15, 0}, {74, 10}, {42, 4}, {12, 18}, {109, 1}}
};

/**
 * @brief Coordinate and registration names in the order emitted by the oracle.
 */
constexpr std::array kLabels{
    "int16",
    "int32",
    "int64",
    "int8",
    "uint16",
    "uint32",
    "uint64",
    "uint8",
    "rank2",
    "rank3",
    "rank4"};

/**
 * @brief Higher ranks use signed 32-bit coordinates on every axis.
 */
constexpr std::array kTypes{
    IntegerType::I16,
    IntegerType::I32,
    IntegerType::I64,
    IntegerType::I8,
    IntegerType::U16,
    IntegerType::U32,
    IntegerType::U64,
    IntegerType::U8,
    IntegerType::I32,
    IntegerType::I32,
    IntegerType::I32};

/**
 * @brief Record a single forward or reverse task for one view registration.
 * @param family Warp array class selecting indirection or segmented storage.
 * @param rank Logical rank, at most two for Fabric.
 * @param type Common coordinate representation.
 * @param op ADD or SUB.
 * @param reverse Read nonzero view seeds and differentiate both local expressions.
 * @return One task retaining its named bindings.
 * @throws std::logic_error For an invalid recording or unsupported derivative.
 */
Kernel Stage(std::string_view family, unsigned rank, IntegerType type, AtomicOp op, bool reverse) {
    return Kernel([=] {
        /*
         * Reuse the physical shape and order for the primal and seed views. The
         * data is device resident across the two launches.
         */
        const auto input = Table("inputs");
        const auto layout =
            family != "indexedarray" ? std::optional{Table("layout")} : std::nullopt;
        const auto order = family != "fabricarray" ? std::optional{Table("order")} : std::nullopt;
        const auto view  = [&](std::string_view name) {
            if (family == "indexedarray") {
                ArrayShape shape(rank, 2);
                shape[0]        = kLanes;
                const auto data = AtomicBuffer(name, shape, ScalarType::F32);
                return IndexedAtomic(data, *order);
            }
            const auto data  = AtomicBuffer(name, 3 * kLanes);
            const auto array = rank == 1 ? FabricArray(data, *layout, ScalarType::F32)
                                         : FabricRows(data, *layout, ScalarType::F32);
            return family == "fabricarray" ? array : IndexedFabricArray(array, *order);
        };
        const auto dest  = view("dest");
        const auto dense = AtomicBuffer("control", kLanes, ScalarType::F32);

        /*
         * The oracle uses nonnegative coordinates, including 64-bit indices
         * whose high word is always zero in these small arrays.
         */
        const auto         lane = Tid(), base = lane * UInt(rank + 1);
        std::vector<Value> coords;
        for (unsigned axis = 0; axis < rank; ++axis) {
            const auto lo = ReadWord(input, base + UInt(axis));
            coords.push_back(
                type == IntegerType::U64 || type == IntegerType::I64 ? Integer(type, lo, UInt(0))
                                                                     : Integer(type, lo));
        }
        const auto x     = AsFloat(ReadWord(input, base + UInt(rank)));
        const auto value = x * 2.0f, control = x * 3.0f;
        if (!reverse) {
            const auto old = AtomicUpdate(op, dest, coords, value);
            (void)AtomicAdd(dense, lane, control);
            (void)AtomicExchange(AtomicBuffer("old", kLanes), lane, AsUInt(old));
            return;
        }

        /*
         * Observe the selected weight separately. An empty view or an
         * unexecuted reverse task cannot pass the nonzero dense control.
         */
        const auto seed     = AtomicLoad(view("seeds"), coords);
        const auto weight   = AtomicGrad(op, dest, coords, value, seed);
        const auto direct   = AtomicGrad(AtomicOp::ADD, dense, lane, control, seed);
        const auto isolated = Grad(value, x, weight);
        const auto mixed    = isolated + Grad(control, x, direct);
        const auto result   = AtomicBuffer("gradients", kLanes * 3);
        (void)AtomicExchange(result, lane, AsUInt(seed));
        (void)AtomicExchange(result, UInt(kLanes) + lane, AsUInt(isolated));
        (void)AtomicExchange(result, UInt(2 * kLanes) + lane, AsUInt(mixed));
    });
}

/**
 * @brief Reject unsupported view derivatives even when the valid result is constant.
 * @throws std::runtime_error For accepted bad operands, unsupported extrema or read-only data.
 */
void CheckTypes() {
    (void)Kernel([] {
        const auto data = AtomicBuffer("raw", 4), table = Table("layout");
        const auto indexed = IndexedAtomic(AtomicBuffer("grid", {4, 2}, ScalarType::F32), table);
        const auto flat    = FabricArray(data, table, ScalarType::F32);
        const auto rows    = FabricRows(data, table, ScalarType::F32);
        const auto ind     = IndexedFabricArray(rows, table);
        const auto i = UInt(0), x = Constant(1);
        const auto reject = [&](auto invalid) {
            try {
                (void)invalid();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Accepted an invalid view derivative");
        };

        /*
         * Both the storage and index contracts must survive constant folding.
         */
        for (const auto view : {indexed, rows, ind}) {
            for (const auto op : {AtomicOp::MIN, AtomicOp::MAX, AtomicOp::EXCHANGE}) {
                reject([&] { return AtomicGrad(op, view, {i, i}, x, x); });
            }
            reject([&] { return AtomicGrad(AtomicOp::ADD, view, i, x, x); });
            reject([&] {
                return AtomicGrad(AtomicOp::ADD, view, {i, Integer(IntegerType::I8, 0)}, x, x);
            });
            reject([&] { return AtomicGrad(AtomicOp::SUB, view, {i, i}, i, x); });
            reject([&] { return AtomicGrad(AtomicOp::SUB, view, {i, i}, x, i); });
        }
        reject([&] { return AtomicGrad(AtomicOp::ADD, flat, x, x, x); });
        reject([&] { return AtomicGrad(AtomicOp::ADD, IndexedAtomic(data, table), i, x, x); });
        reject([&] { return AtomicGrad(AtomicOp::SUB, FabricArray(data, table), i, x, x); });
        reject([&] {
            return AtomicGrad(AtomicOp::ADD, FabricArray(table, table, ScalarType::F32), i, x, x);
        });
        Buffer("valid").Store(Tid(), AtomicGrad(AtomicOp::ADD, flat, i, x, x));
    });
}

/**
 * @brief Replay one complete ordered set of 58 Warp CPU kernels on the selected adapters.
 * @param path Fixture containing input words, physical arrays and expected result words.
 * @param devices Borrowed execution contexts reused for all cases.
 * @throws std::runtime_error For a malformed fixture, wrong adapter result or changed seed.
 */
void Replay(const char* path, std::span<const Computer> devices) {
    std::ifstream              input(path);
    std::vector<FabricBucket>  rows;
    std::vector<std::uint32_t> order(kLanes);
    std::uint32_t              seed = 0;
    for (unsigned i = 0; i < kLanes; ++i) {
        rows.push_back({3 * (kLanes - 1 - i), 1 + i % 3});
        order[i] = (i * 17 + 9) % kLanes;
    }
    for (std::string_view family : {"indexedarray", "fabricarray", "indexedfabricarray"}) {
        const bool indexed = family == "indexedarray";
        for (unsigned group = 0; group < (indexed ? 11u : 9u); ++group) {
            const auto rank = group < 8 ? 1u : group - 6;
            const auto size = indexed ? kLanes << (rank - 1) : 3 * kLanes;
            const auto layout =
                rank == 1 ? PackFabric(kBuckets, 3 * kLanes) : PackFabric(rows, 3 * kLanes);
            for (const auto op : {AtomicOp::ADD, AtomicOp::SUB}) {
                /*
                 * Only the uncontended old values have a fixed order. Compare
                 * every physical destination word including untouched holes.
                 */
                const auto    label = std::string(family) + "." + kLabels[group] +
                                      (op == AtomicOp::ADD ? ".atomic_add" : ".atomic_sub");
                std::string   name;
                std::uint64_t run = 0;
                if (!(input >> name >> run) || name != label || run > UINT32_MAX ||
                    (label != "indexedarray.int16.atomic_add" && seed != run)) {
                    throw std::runtime_error("Invalid atomic view header");
                }
                seed = static_cast<std::uint32_t>(run);
                std::vector<std::uint32_t> table(kLanes * (rank + 1)), initial(size), weights(size),
                    expected(kUnique + size + 4 * kLanes);
                for (auto* block : {&table, &initial, &weights, &expected}) {
                    for (auto& word : *block) {
                        std::uint64_t value = 0;
                        if (!(input >> value) || value > UINT32_MAX) {
                            throw std::runtime_error("Invalid atomic view fixture");
                        }
                        word = static_cast<std::uint32_t>(value);
                    }
                }

                /*
                 * Bind in order of first use across both tasks. Reinitialize
                 * every writable allocation before changing device.
                 */
                const TaskGraph graph{
                    Stage(family, rank, kTypes[group], op, false),
                    Stage(family, rank, kTypes[group], op, true)};
                std::vector<std::span<const std::uint32_t>> tables{table};
                if (!indexed) {
                    tables.emplace_back(layout);
                }
                if (family != "fabricarray") {
                    tables.emplace_back(order);
                }
                for (const auto& computer : devices) {
                    auto                       dest = initial, seeds = weights;
                    std::vector<std::uint32_t> dense(kLanes), old(kLanes, UINT32_MAX),
                        gradients(3 * kLanes, UINT32_MAX);
                    const std::array buffers{
                        std::span(dest),
                        std::span(dense),
                        std::span(old),
                        std::span(seeds),
                        std::span(gradients)};
                    computer.Run(graph, Dispatch{kLanes, {}, {}, {}, tables, buffers});
                    std::vector<std::uint32_t> actual(old.begin(), old.begin() + kUnique);
                    actual.insert(actual.end(), dest.begin(), dest.end());
                    actual.insert(actual.end(), dense.begin(), dense.end());
                    actual.insert(actual.end(), gradients.begin(), gradients.end());
                    const auto& device = computer.Target();
                    if (actual != expected || seeds != weights) {
                        std::cerr << "Atomic view mismatch " << Name(device.backend_) << ' '
                                  << label << '\n';
                        throw std::runtime_error("Atomic view comparison failed");
                    }
                    std::cout << "PARALLIX_ATOMIC_VIEW," << Name(device.backend_) << ','
                              << device.index_ << ',' << label << ',' << seed;
                    for (auto word : actual) {
                        std::cout << ',' << word;
                    }
                    std::cout << '\n';
                }
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing atomic view data");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run exact view VJPs on CPU first and optionally every general adapter.
 * @param argc Argument count including the program.
 * @param argv Optional mode followed by zero or more fixture paths.
 * @return Zero on success, or one on any failure.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (mode != "cpu" && mode != "all") {
            throw std::invalid_argument("Expected cpu or all followed by optional fixture paths");
        }
        CheckTypes();
        std::vector<Computer> computers;
        computers.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    computers.emplace_back(device);
                }
            }
        }
        if (argc <= 2) {
            Replay("benchmark/parallix/atomic-view-reference.txt", computers);
        }
        for (int i = 2; i < argc; ++i) {
            Replay(argv[i], computers);
        }
        std::cout << "Atomic view checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
