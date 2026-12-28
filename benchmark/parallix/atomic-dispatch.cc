/**
 * @file atomic-dispatch.cc
 * @brief Verify generic and private atomic programs against direct Warp overloads.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/ir/kernel.h>
#include <parallix/core/nodes/fabric.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/integer.h>

#include <algorithm>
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
 * @brief Distinct addresses for all lanes, with non-monotone Fabric buckets and holes.
 */
constexpr unsigned kLanes = 37;

/**
 * @brief The same physical ranges as the Warp CPU Fabric fixture, in logical order.
 */
constexpr std::array<FabricBucket, 7> kBuckets{
    {{87, 1}, {4, 3}, {15, 0}, {74, 10}, {42, 4}, {12, 18}, {109, 1}}
};

/**
 * @brief Generic rank-one indices followed by the twelve private array registrations.
 */
constexpr std::array
    kOrdinals{8u, 20u, 32u, 44u, 48u, 49u, 50u, 51u, 52u, 53u, 54u, 55u, 56u, 57u, 58u, 59u};

/**
 * @brief Registered storage families ordered by groups of twelve.
 */
constexpr std::array kFamilies{
    "array",
    "indexedarray",
    "fabricarray",
    "indexedfabricarray",
    "fixedarray"};

/**
 * @brief Integer trace followed by one differential test per supported reduction.
 */
constexpr std::array kTests{"words", "atomic_add", "atomic_sub", "atomic_min", "atomic_max"};

/**
 * @brief Index representations in Warp registration order.
 */
constexpr std::array kTypes{
    IntegerType::I16,
    IntegerType::I32,
    IntegerType::I64,
    IntegerType::I8,
    IntegerType::U16,
    IntegerType::U32,
    IntegerType::U64,
    IntegerType::U8};

/**
 * @brief Explicit integer operations in the order of each pair of trace columns.
 */
constexpr std::array kOps{
    AtomicOp::ADD,
    AtomicOp::SUB,
    AtomicOp::MIN,
    AtomicOp::MAX,
    AtomicOp::AND,
    AtomicOp::OR,
    AtomicOp::XOR,
    AtomicOp::EXCHANGE,
    AtomicOp::CAS};

/**
 * @brief Form the same typed tuple that Warp used, including negative indices.
 * @param ordinal Registration in the Warp atomic family.
 * @param rank Number of logical axes.
 * @return A single signed index for shared storage or the full private tuple.
 * @throws std::logic_error If recording fails.
 */
std::vector<Value> MakeCoordinates(unsigned ordinal, unsigned rank) {
    /*
     * A shared view maps the lane directly. Private first axes have length three.
     */
    const auto t = Tid();
    if (ordinal < 48) {
        return {Integer(IntegerType::I32, t)};
    }

    /*
     * Odd lanes wrap signed coordinates from the end. Extend the sign into the
     * high word only for signed 64-bit indices. Each further axis uses one bit.
     */
    const auto         type        = ordinal < 56 ? kTypes[ordinal - 48] : IntegerType::I32;
    const bool         signedIndex = type == IntegerType::I8 || type == IntegerType::I16 ||
                                     type == IntegerType::I32 || type == IntegerType::I64;
    const auto         i = t % UInt(3), even = (t & UInt(1)) < UInt(1);
    const auto         low = signedIndex ? Select(even, i, i - UInt(3)) : i;
    std::vector<Value> coords;
    if (type == IntegerType::I64 || type == IntegerType::U64) {
        const auto high = signedIndex ? Select(even, UInt(0), UInt(UINT32_MAX)) : UInt(0);
        coords.push_back(Integer(type, low, high));
    } else {
        coords.push_back(Integer(type, low));
    }
    for (unsigned axis = 1; axis < rank; ++axis) {
        coords.push_back(Integer(type, (t >> UInt(axis - 1)) & UInt(1)));
    }
    return coords;
}

/**
 * @brief Execute the ordered integer trace or one floating update with two seed paths.
 * @param ordinal Warp registration selecting storage and coordinate representation.
 * @param rank Logical rank of the destination.
 * @param test Zero for the nine-operation trace, one through four for reductions.
 * @return Kernel with one lane per independent destination.
 * @throws std::logic_error For invalid bindings, indices or gradients.
 */
Kernel BuildProgram(unsigned ordinal, unsigned rank, unsigned test) {
    return Kernel([=] {
        /*
         * Bind the source table first, followed by optional buckets and indirection.
         * The primal and cotangent views share the mapping and own distinct data.
         */
        const bool local = ordinal >= 48, fabric = ordinal == 32 || ordinal == 44;
        const auto type   = test ? ScalarType::F32 : ScalarType::U32;
        const auto src    = Table("src");
        const auto layout = fabric ? std::optional{Table("layout")} : std::nullopt;
        const auto order =
            ordinal == 20 || ordinal == 44 ? std::optional{Table("order")} : std::nullopt;
        const auto view = [&](std::string_view name) {
            if (local) {
                ArrayShape shape(rank, 2);
                shape[0] = 3;
                return Zeros(shape, type);
            }
            if (fabric) {
                const auto array = FabricArray(AtomicBuffer(name, 3 * kLanes), *layout, type);
                return order ? IndexedFabricArray(array, *order) : array;
            }
            const auto data = AtomicBuffer(name, kLanes, type);
            return order ? IndexedAtomic(data, *order) : data;
        };

        /*
         * Compute an independent row-major offset for private initialization.
         */
        const auto dest   = view("dest");
        const auto coords = MakeCoordinates(ordinal, rank);
        const auto t      = Tid();
        auto       flat   = t % UInt(3);
        for (unsigned axis = 1; axis < rank; ++axis) {
            flat = flat * UInt(2) + ((t >> UInt(axis - 1)) & UInt(1));
        }
        if (!test) {
            /*
             * Initialize by flat address independently of the typed coordinate.
             * Even lanes match the preceding exchange. Odd lanes miss by one bit.
             */
            const auto read = [&](unsigned col) { return ReadWord(src, t * UInt(10) + UInt(col)); };
            const auto init = read(0) ^ UInt(ordinal);
            if (local) {
                dest.Store(flat, init);
            } else {
                (void)AtomicUpdate(AtomicOp::EXCHANGE, dest, coords, init);
            }
            const auto cells  = local ? 3u << (rank - 1) : 0u;
            const auto stride = 18 + cells;
            const auto trace  = AtomicBuffer("trace", stride * kLanes);
            const auto write  = [&](unsigned col, Value value) {
                (void)AtomicExchange(trace, t * UInt(stride) + UInt(col), value);
            };
            for (unsigned s = 0; s < kOps.size(); ++s) {
                const auto match = kOps[s] == AtomicOp::CAS ? std::optional{read(8) ^ (t & UInt(1))}
                                                            : std::nullopt;
                const auto old   = AtomicUpdate(kOps[s], dest, coords, read(s + 1), match);
                write(2 * s, old);
                write(2 * s + 1, AtomicLoad(dest, coords));
            }
            for (unsigned p = 0; p < cells; ++p) {
                write(18 + p, dest[UInt(p)]);
            }
            return;
        }

        /*
         * All destinations are disjoint. Each lane owns its completed reduction
         * and can evaluate the reverse rule before returning to the host.
         */
        const auto x = AsFloat(ReadWord(src, t)), value = x * 2.0f;
        if (local) {
            dest.Store(flat, AsFloat(ReadWord(src, t + UInt(kLanes))));
        }
        const auto op       = kOps[test - 1];
        const auto old      = AtomicUpdate(op, dest, coords, value);
        const auto seed     = local ? AsFloat(ReadWord(src, t + UInt(2 * kLanes)))
                                    : AtomicLoad(view("weights"), coords);
        const auto isolated = Grad(value, x, AtomicGrad(op, dest, coords, value, seed));
        const auto mixed    = isolated + Grad(x * static_cast<float>(ordinal + 1), x, seed);
        const auto trace    = AtomicBuffer("trace", (local ? 5u : 4u) * kLanes);
        const auto write    = [&](unsigned block, Value v) {
            (void)AtomicExchange(trace, UInt(block * kLanes) + t, AsUInt(v));
        };
        write(0, old);
        if (local) {
            write(1, AtomicLoad(dest, coords));
        }
        const unsigned offset = local ? 2 : 1;
        write(offset, seed);
        write(offset + 1, isolated);
        write(offset + 2, mixed);
    });
}

/**
 * @brief Check private extent guards, propagation through aliases and unsupported cases.
 * @param devices Active computers, with CPU first.
 * @throws std::runtime_error For invalid calls that recorded or unexpected gradients.
 */
void CheckPrivate(std::span<const Computer> devices) {
    /*
     * Record guard failures before the valid stores to test recovery in one kernel.
     */
    const auto kernel = Kernel([] {
        /*
         * The two-element alias starts one word into a zeroed four-word parent.
         * A separate uninitialized parent must keep its distinct replay contract.
         */
        const auto raw = Empty({4}), zeros = Zeros({4});
        const auto view = Array(zeros, {2}, ScalarType::F32, UInt(1));
        const auto x = Constant(0), seed = Constant(2), i = UInt(0);
        const auto reject = [&](auto invalid) {
            try {
                (void)invalid();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Accepted an invalid private derivative");
        };
        reject([&] { return AtomicGrad(AtomicOp::MIN, raw, i, x, seed); });
        reject([&] {
            return AtomicGrad(AtomicOp::MAX, Array(raw, {2}, ScalarType::F32), i, x, seed);
        });
        reject([&] { return AtomicGrad(AtomicOp::ADD, view, {i, i}, x, seed); });
        reject([&] { return AtomicGrad(AtomicOp::ADD, view, x, x, seed); });
        reject([&] { return AtomicGrad(AtomicOp::ADD, view, i, x, i); });
        reject([&] { return AtomicGrad(AtomicOp::CAS, view, i, x, seed); });
        reject([&] { return AtomicGrad(AtomicOp::SUB, Zeros({2}, ScalarType::U32), i, i, i); });

        /*
         * Only the replay initializer may influence a private extremum.
         * Indices outside the alias must remain invalid even within the parent.
         */
        view.Store(i, Constant(4));
        const auto       out = AtomicBuffer("out", 6);
        const std::array slopes{
            AtomicGrad(AtomicOp::MAX, view, i, x, seed),
            AtomicGrad(AtomicOp::MIN, view, i, Constant(4), seed),
            AtomicGrad(AtomicOp::ADD, raw, i, x, seed),
            AtomicGrad(AtomicOp::SUB, view, Integer(IntegerType::I32, -1), x, seed),
            AtomicGrad(AtomicOp::MAX, view, UInt(2), x, seed),
            AtomicGrad(AtomicOp::ADD, view, Integer(IntegerType::I64, i, UInt(1)), x, seed)};
        for (unsigned k = 0; k < slopes.size(); ++k) {
            (void)AtomicExchange(out, UInt(k), AsUInt(slopes[k]));
        }
    });

    /*
     * Expected f32 derivatives are +2, +0, +2, -2 and two rejected coordinates.
     * Poison each output before every launch to detect a skipped write.
     */
    constexpr std::array kExpected{0x40000000u, 0u, 0x40000000u, 0xc0000000u, 0u, 0u};
    for (const auto& computer : devices) {
        std::vector<std::uint32_t> out(kExpected.size(), UINT32_MAX);
        const std::array           buffers{std::span(out)};
        computer.Run(kernel, Dispatch{1, {}, {}, {}, {}, buffers});
        if (!std::equal(out.begin(), out.end(), kExpected.begin())) {
            throw std::runtime_error("Private atomic replay guard failed");
        }
    }
}

/**
 * @brief Read a checked number of unsigned raw words from one fixture.
 * @param input Stream positioned at the next block.
 * @param count Word count, possibly zero.
 * @return Words in fixture order.
 * @throws std::runtime_error For malformed words or premature end of input.
 */
std::vector<std::uint32_t> ReadBlock(std::istream& input, unsigned count) {
    /*
     * Read into a wider temporary so overflows cannot be truncated to a valid word.
     */
    std::vector<std::uint32_t> words(count);
    for (auto& word : words) {
        std::uint64_t value = 0;
        if (!(input >> value) || value > UINT32_MAX) {
            throw std::runtime_error("Invalid atomic dispatch word");
        }
        word = static_cast<std::uint32_t>(value);
    }
    return words;
}

/**
 * @brief Replay the 74 programs against the exact Warp CPU storage and derivatives.
 * @param path Flat raw-word fixture with one seed.
 * @param devices Active computers, with CPU first.
 * @throws std::runtime_error For malformed data or any mismatching bit.
 */
void Replay(const char* path, std::span<const Computer> devices) {
    /*
     * Use the same permutation and segmented storage as the Warp CPU programs.
     */
    std::ifstream              input(path);
    const auto                 layout = PackFabric(kBuckets, 3 * kLanes);
    std::vector<std::uint32_t> order(kLanes);
    for (unsigned i = 0; i < kLanes; ++i) {
        order[i] = (i * 17 + 9) % kLanes;
    }

    /*
     * All programs share a seed. Private cells are included in the lane trace,
     * while external slots cover the full physical allocation, including holes.
     */
    std::optional<std::uint32_t> seed;
    for (const auto ordinal : kOrdinals) {
        const bool local = ordinal >= 48, fabric = ordinal == 32 || ordinal == 44;
        const auto slots  = local ? 0u : fabric ? 3 * kLanes : kLanes;
        const auto rank   = ordinal > 56 ? ordinal - 55 : 1;
        const auto cells  = local ? 3u << (rank - 1) : 0u;
        const auto family = std::string(kFamilies[ordinal / 12]) + "." + std::to_string(ordinal);
        for (unsigned test = 0; test < (local || ordinal == 8 ? 5u : 3u); ++test) {
            /*
             * Enforce the order and exact dimensions before creating device bindings.
             */
            const auto    label = family + "." + kTests[test];
            std::string   name;
            std::uint64_t run = 0;
            if (!(input >> name >> run) || name != label || run > UINT32_MAX ||
                (seed && *seed != run)) {
                throw std::runtime_error("Invalid atomic dispatch header");
            }
            seed                 = static_cast<std::uint32_t>(run);
            const auto src       = ReadBlock(input, kLanes * (test ? (local ? 3 : 1) : 10));
            const auto initial   = ReadBlock(input, slots);
            const auto weights   = ReadBlock(input, test ? slots : 0);
            const auto traceSize = kLanes * (test ? (local ? 5u : 4u) : (18 + cells));
            const auto expected  = ReadBlock(input, traceSize + slots);
            const auto kernel    = BuildProgram(ordinal, rank, test);
            std::vector<std::span<const std::uint32_t>> tables{src};
            if (fabric) {
                tables.emplace_back(layout);
            }
            if (ordinal == 20 || ordinal == 44) {
                tables.emplace_back(order);
            }
            for (const auto& computer : devices) {
                /*
                 * Place the physical storage after old values and before seeds.
                 * Poison every other output with the complement of the oracle.
                 */
                const auto                 split = test ? kLanes : traceSize;
                auto                       dest = initial, seeds = weights;
                std::vector<std::uint32_t> actual(traceSize);
                for (unsigned i = 0; i < traceSize; ++i) {
                    actual[i] = ~expected[i < split ? i : i + slots];
                }
                std::vector<std::span<std::uint32_t>> buffers;
                if (!local) {
                    buffers.emplace_back(dest);
                    if (test) {
                        buffers.emplace_back(seeds);
                    }
                }
                buffers.emplace_back(actual);
                computer.Run(kernel, Dispatch{kLanes, {}, {}, {}, tables, buffers});
                actual.insert(actual.begin() + split, dest.begin(), dest.end());
                const auto& device = computer.Target();
                if (actual != expected || seeds != weights) {
                    const auto mismatch =
                        std::mismatch(actual.begin(), actual.end(), expected.begin());
                    std::cerr << "Atomic dispatch mismatch " << Name(device.backend_) << ' '
                              << label << " at " << mismatch.first - actual.begin() << '\n';
                    throw std::runtime_error("Atomic dispatch comparison failed");
                }
                std::cout << "PARALLIX_ATOMIC_DISPATCH," << Name(device.backend_) << ','
                          << device.index_ << ',' << label << ',' << *seed;
                for (auto word : actual) {
                    std::cout << ',' << word;
                }
                std::cout << '\n';
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing atomic dispatch data");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Verify atomic traces on CPU first and optionally every general adapter.
 * @param argc Argument count including the program.
 * @param argv Optional mode followed by zero or more fixture paths.
 * @return Zero on success, or one on any failure.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        /*
         * Use CPU alone unless all configured general-purpose adapters were requested.
         */
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (mode != "cpu" && mode != "all") {
            throw std::invalid_argument("Expected cpu or all followed by optional fixture paths");
        }

        /*
         * Build each computer once. Logs always start with the interpreter.
         */
        std::vector<Computer> computers;
        computers.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    computers.emplace_back(device);
                }
            }
        }
        CheckPrivate(computers);
        if (argc <= 2) {
            Replay("benchmark/parallix/atomic-dispatch-reference.txt", computers);
        }
        for (int i = 2; i < argc; ++i) {
            Replay(argv[i], computers);
        }
        std::cout << "Atomic dispatch checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
