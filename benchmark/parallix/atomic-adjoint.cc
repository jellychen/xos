/**
 * @file atomic-adjoint.cc
 * @brief Validate ordered device reductions and contribution gradients against Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/task-graph.h>

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Each fixture has a partial workgroup with sixteen uncontended addresses.
 */
constexpr unsigned kLanes = 37, kUnique = 16;

/**
 * @brief Direct array labels in reference order, followed by higher ranks.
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
 * @brief Rank-one coordinate types, followed by signed i32 tuples.
 */
constexpr std::array kIndices{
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
 * @brief Four completed reductions in Warp fixture order.
 */
constexpr std::array kOps{AtomicOp::ADD, AtomicOp::SUB, AtomicOp::MIN, AtomicOp::MAX};

/**
 * @brief Issue one task per phase with the same named atomic binding.
 * @param type Integer representation of the tuple.
 * @param rank Logical rank of the direct array.
 * @param op Atomic reduction.
 * @param reverse Use the final destination and the independently seeded operand.
 * @return Forward or backward kernel for the same dispatch domain.
 * @throws std::logic_error For a rejected graph or derivative.
 */
Kernel Stage(IntegerType type, unsigned rank, AtomicOp op, bool reverse) {
    return Kernel([=] {
        /*
         * The first dimension is large enough to retain untouched slots
         * beside three-way collisions. All remaining dimensions have size two.
         */
        ArrayShape shape(rank, 2);
        shape[0]                  = kLanes;
        const auto         target = AtomicBuffer("dest", shape, ScalarType::F32);
        const auto         output = AtomicBuffer(reverse ? "gradient" : "old", kLanes);
        const auto         table  = Table("inputs");
        const auto         base   = Tid() * UInt(rank + 2);
        std::vector<Value> coords;
        for (unsigned axis = 0; axis < rank; ++axis) {
            const auto lo = ReadWord(table, base + UInt(axis));
            if (type == IntegerType::I64) {
                const auto hi = Select(UInt(0x7fffffffu) < lo, UInt(UINT32_MAX), UInt(0));
                coords.push_back(Integer(type, lo, hi));
            } else {
                coords.push_back(Integer(type, lo));
            }
        }

        /*
         * Compose a real local expression into the reverse sweep. No
         * thread can use the intermediate value returned by its own update
         * to infer whether it won after the other lanes have finished.
         */
        const auto x     = AsFloat(ReadWord(table, base + UInt(rank)));
        const auto value = x * 2.0f;
        if (reverse) {
            const auto seed   = AsFloat(ReadWord(table, base + UInt(rank + 1)));
            const auto weight = AtomicGrad(op, target, coords, value, seed);
            (void)AtomicExchange(output, Tid(), AsUInt(Grad(value, x, weight)));
        } else {
            const auto before = AtomicUpdate(op, target, coords, value);
            (void)AtomicExchange(output, Tid(), AsUInt(before));
        }
    });
}

/**
 * @brief Verify out-of-bounds updates contribute nothing and invalid array kinds fail early.
 * @param computer Selected execution device.
 * @throws std::runtime_error For an accepted invalid graph or nonzero missing-slot gradient.
 */
void CheckBounds(const Computer& computer) {
    const auto                                    kernel = Kernel([] {
        const auto target = AtomicBuffer("dest", {2, 2}, ScalarType::F32);
        const auto result = AtomicBuffer("gradient", 4);
        const auto bad    = std::array{UInt(0), UInt(2)};
        const auto x      = Constant(1);
        for (unsigned i = 0; i < kOps.size(); ++i) {
            const auto slope = AtomicGrad(kOps[i], target, bad, x, x);
            (void)AtomicExchange(result, UInt(i), AsUInt(slope));
        }
        const auto reject = [&](auto invalid) {
            try {
                (void)invalid();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Accepted an invalid atomic derivative");
        };
        reject([&] { return AtomicGrad(AtomicOp::ADD, target, UInt(0), x, x); });
        reject([&] { return AtomicGrad(AtomicOp::MAX, target, bad, UInt(0), x); });
        reject([&] { return AtomicGrad(AtomicOp::SUB, target, bad, x, UInt(0)); });
        reject([&] { return AtomicGrad(AtomicOp::CAS, target, bad, x, x); });
        reject([&] { return AtomicGrad(AtomicOp::MIN, result, UInt(1), x, x); });
        reject([&] {
            return AtomicGrad(AtomicOp::ADD, target, {UInt(0), Integer(IntegerType::I8, 0)}, x, x);
        });
    });
    std::array<std::uint32_t, 4>                  dest{}, result{1, 1, 1, 1};
    const std::array<std::span<std::uint32_t>, 2> buffers{dest, result};
    computer.Run(kernel, Dispatch{1, {}, {}, {}, {}, buffers});
    if (dest != std::array<std::uint32_t, 4>{} || result != dest) {
        throw std::runtime_error("Invalid atomic gradient address");
    }
}

/**
 * @brief Run the same typed two-stage graph for every reference row.
 * @param computer Selected execution device.
 * @param path Trusted Warp reference, or a malformed copy for negative testing.
 * @throws std::runtime_error For a graph error, malformed fixture or any unequal word.
 */
void Verify(const Computer& computer, const char* path) {
    CheckBounds(computer);
    std::ifstream input(path);
    const auto&   device = computer.Target();
    for (unsigned group = 0; group < kLabels.size(); ++group) {
        const unsigned rank = group < 8 ? 1 : group - 6;
        const unsigned size = kLanes << (rank - 1);
        for (unsigned i = 0; i < kOps.size(); ++i) {
            /*
             * Poison both result arrays and check the entire physical
             * destination, including holes and untouched trailing rows.
             */
            std::vector<std::uint32_t> table((rank + 2) * kLanes), dest(size),
                old(kLanes, UINT32_MAX), gradient(kLanes, UINT32_MAX),
                expected(kUnique + size + kLanes);
            for (auto* block : {&table, &dest, &expected}) {
                for (auto& word : *block) {
                    std::uint64_t value = 0;
                    if (!(input >> value) || value > UINT32_MAX) {
                        throw std::runtime_error("Invalid atomic gradient reference");
                    }
                    word = static_cast<std::uint32_t>(value);
                }
            }

            /*
             * The paired kernels share device storage through the named
             * destination. Only the final verification reads it back.
             */
            const TaskGraph graph{
                Stage(kIndices[group], rank, kOps[i], false),
                Stage(kIndices[group], rank, kOps[i], true)};
            const std::array tables{std::span<const std::uint32_t>(table)};
            const std::array buffers{std::span(dest), std::span(old), std::span(gradient)};
            computer.Run(graph, Dispatch{kLanes, {}, {}, {}, tables, buffers});

            /*
             * Old words are ordered only for unique destinations. Every
             * lane, including every tied winner, contributes a derivative.
             */
            std::vector<std::uint32_t> actual(old.begin(), old.begin() + kUnique);
            actual.insert(actual.end(), dest.begin(), dest.end());
            actual.insert(actual.end(), gradient.begin(), gradient.end());
            for (std::size_t j = 0; j < actual.size(); ++j) {
                if (actual[j] != expected[j]) {
                    std::cerr << "Atomic gradient " << kLabels[group] << " op " << i << " word "
                              << j << " expected 0x" << std::hex << expected[j] << " observed 0x"
                              << actual[j] << std::dec << '\n';
                    throw std::runtime_error("Atomic gradient mismatch");
                }
            }
            std::cout << "PARALLIX_ATOMIC_ADJOINT," << Name(device.backend_) << ',' << device.index_
                      << ',' << kLabels[group] << ',' << i;
            for (auto word : actual) {
                std::cout << ',' << word;
            }
            std::cout << '\n';
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing atomic gradient data");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Require the CPU comparison before replaying any other general adapter.
 * @param argc Program name and optional mode and reference path.
 * @param argv Borrowed arguments for the duration of the run.
 * @return Zero for complete agreement or one for an error.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 3 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and an optional reference file");
        }
        const auto path = argc > 2 ? argv[2] : "benchmark/parallix/atomic-adjoint-reference.txt";
        Verify(Computer(Backend::CPU), path);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    Verify(Computer(device), path);
                }
            }
        }
        std::cout << "Atomic adjoint checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
