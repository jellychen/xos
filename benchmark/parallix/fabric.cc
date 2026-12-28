/**
 * @file fabric.cc
 * @brief Compare physical writes and typed snapshots of device-resident Fabric arrays.
 */

#include "fabric.h"

#include "comparison.h"

#include <parallix/core/nodes/fabric.h>
#include <parallix/core/nodes/integer.h>

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief One complete prefix, gaps, an empty bucket, and a partial workgroup.
 */
constexpr unsigned kLanes = 37;

/**
 * @brief Include unaddressed words in every storage check.
 */
constexpr unsigned kCapacity = kLanes * 3;

/**
 * @brief Keep logical and physical order different.
 */
constexpr std::array<FabricBucket, 7> kBuckets{
    {{87, 1}, {4, 3}, {15, 0}, {74, 10}, {42, 4}, {12, 18}, {109, 1}}
};

/**
 * @brief Warp's eight concrete rank-one coordinate types in registration order.
 */
constexpr std::array kIndices{
    IntegerType::I16,
    IntegerType::I32,
    IntegerType::I64,
    IntegerType::I8,
    IntegerType::U16,
    IntegerType::U32,
    IntegerType::U64,
    IntegerType::U8};

/**
 * @brief Fixed evidence labels in reference order.
 */
constexpr std::array kLabels{
    "fabric.int16",
    "fabric.int32",
    "fabric.int64",
    "fabric.int8",
    "fabric.uint16",
    "fabric.uint32",
    "fabric.uint64",
    "fabric.uint8",
    "fabric.rows",
    "fabric.float"};

/**
 * @brief Apply nine updates to each disjoint pair of direct and permuted cells.
 * @param group Coordinate specialization or the ragged row test.
 * @return Program retaining every return value and subsequent read.
 * @throws std::logic_error For a failed expansion.
 */
Kernel Probe(unsigned group) {
    constexpr std::array kNames{
        "atomic_add",
        "atomic_sub",
        "atomic_min",
        "atomic_max",
        "atomic_and",
        "atomic_or",
        "atomic_xor",
        "atomic_exch",
        "atomic_cas"};
    const bool rows  = group == kIndices.size();
    const auto index = rows ? IntegerType::I32 : kIndices[group];
    const auto type  = rows ? ScalarType::I32 : ScalarType::U32;
    return Kernel([=] {
        const auto layout = Table("layout"), order = Table("order");
        const auto view = [&](std::string_view name) {
            const auto data = AtomicBuffer(name, kCapacity);
            return rows ? FabricRows(data, layout, type) : FabricArray(data, layout, type);
        };
        const auto direct   = view("direct");
        const auto indirect = IndexedFabricArray(view("indirect"), order);
        const auto output   = AtomicBuffer("output", kLanes * 36);
        const auto lane     = Tid();
        const auto i        = index == IntegerType::I64 || index == IntegerType::U64
                                  ? Integer(index, lane, UInt(0))
                                  : Integer(index, lane);
        const auto expected = Cast((lane + UInt(11)) * UInt(0u - 10u) + (lane & UInt(1)), type);
        for (unsigned side = 0; side < 2; ++side) {
            const auto target = side ? indirect : direct;
            const auto row    = side ? (lane * UInt(17) + UInt(9)) % UInt(kLanes) : lane;
            const auto j      = Integer(IntegerType::I32, row % UInt(3));
            for (unsigned op = 0; op < kNames.size(); ++op) {
                const auto         factor = op % 2 ? 0u - (op + 3) : op + 3;
                const auto         value  = Cast((lane + UInt(11)) * UInt(factor), type);
                std::vector<Value> args{target, i};
                if (rows) {
                    args.push_back(j);
                }
                if (op == 8) {
                    args.push_back(expected);
                }
                args.push_back(value);
                const auto before = Exercised::Apply(kNames[op], args);
                const auto after  = rows ? (side ? target[i][j] : At(target, {i, j})) : target[i];
                const auto offset = lane * UInt(36) + UInt(op * 4 + side * 2);
                (void)AtomicExchange(output, offset, LowWord(before));
                (void)AtomicExchange(output, offset + UInt(1), LowWord(after));
            }
        }
    });
}

/**
 * @brief Check typed stores, signed zero CAS, and repeated indexed adds with an exact sum.
 * @return Kernel exposing only deterministic observations.
 * @throws std::logic_error For a failed expansion.
 */
Kernel FloatingProbe() {
    return Kernel([] {
        const auto layout = Table("layout"), order = Table("order");
        const auto a       = FabricArray(AtomicBuffer("a", kCapacity), layout, ScalarType::F32);
        const auto b       = FabricArray(AtomicBuffer("b", kCapacity), layout, ScalarType::F32);
        const auto indexed = IndexedFabricArray(b, order);
        const auto output  = AtomicBuffer("output", kLanes * 8);
        const auto lane    = Tid();
        const auto x       = (Float(lane) - 19.0f) * 0.125f;
        const auto emit    = [&](unsigned column, Value value) {
            (void)AtomicExchange(output, lane * UInt(8) + UInt(column), AsUInt(value));
        };
        a.Store(lane, a[lane] + x);
        emit(0, a[lane]);
        emit(1, AtomicAdd(a, lane, Constant(0.25f)));
        emit(2, AtomicSub(a, lane, Constant(0.5f)));
        emit(3, AtomicMin(a, lane, -x));
        emit(4, AtomicMax(a, lane, x));
        emit(5, AtomicExchange(a, lane, -x));
        emit(6, AtomicCas(a, lane, -x, x));
        emit(7, a[lane]);
        (void)AtomicAdd(indexed, lane % UInt(5), Constant(0.125f));
    });
}

/**
 * @brief Access an invalid row, empty row, truncated metadata and overflowing coordinates.
 * @return Probe that also uses device bindings for both metadata and row indices.
 * @throws std::logic_error For a failed expansion.
 */
Kernel BoundsProbe() {
    return Kernel([] {
        const auto data   = AtomicBuffer("data", 5);
        const auto layout = AtomicBuffer("layout", 6);
        const auto order  = AtomicBuffer("order", 4);
        const auto output = AtomicBuffer("output", 16);
        const auto rows   = FabricRows(data, layout);
        const auto view   = IndexedFabricArray(rows, order);
        const auto whole  = FabricArray(data, layout);
        const auto empty  = FabricArray(data, Table("invalid"));
        const auto zero = UInt(0), one = UInt(1), two = UInt(2);
        const auto row  = view[zero];
        const auto emit = [&](unsigned column, Value value) {
            (void)AtomicExchange(output, UInt(column), value);
        };
        emit(0, Size(whole));
        emit(1, Extent(view, 0));
        emit(2, Rank(view));
        emit(3, Size(row));
        emit(4, Size(view[one]));
        emit(5, Size(view[two]));
        emit(6, whole[two]);
        emit(7, AtomicAdd(whole, Integer(IntegerType::U64, 1ull << 32), UInt(10)));
        emit(8, AtomicAdd(view, {one, zero}, UInt(10)));
        emit(9, AtomicAdd(view, {two, one}, UInt(10)));
        emit(10, AtomicAdd(view, {UInt(4), zero}, UInt(10)));
        emit(11, AtomicAdd(view, {zero, UInt(3)}, UInt(10)));
        emit(12, AtomicAdd(empty, zero, UInt(10)));
        emit(13, AtomicAdd(whole, Integer(IntegerType::I8, -1), UInt(10)));
        SetAt(view, {zero, one}, UInt(55));
        emit(14, row[one]);
        emit(15, AtomicExchange(row, two, UInt(88)));
    });
}

}  // namespace

/**
 * @brief Build all Fabric programs for device replay and offline validation.
 * @return One kernel per coordinate type plus row, float and bounds probes.
 * @throws std::logic_error For a failed expansion.
 */
std::vector<Kernel> FabricProbes() {
    std::vector<Kernel> graphs;
    for (unsigned group = 0; group <= kIndices.size(); ++group) {
        graphs.push_back(Probe(group));
    }
    graphs.push_back(FloatingProbe());
    graphs.push_back(BoundsProbe());
    return graphs;
}

/**
 * @brief Compare direct and redirected updates including unused physical slots.
 * @param computer Selected execution device.
 * @throws std::runtime_error For invalid samples or incorrect words.
 */
void TestFabric(const Computer& computer) {
    std::ifstream input("benchmark/parallix/fabric-reference.txt");
    const auto    graphs = FabricProbes();
    for (unsigned group = 0; group < kLabels.size(); ++group) {
        const bool                 floating = group + 1 == kLabels.size();
        const unsigned             width    = floating ? 8 : 36;
        std::vector<std::uint32_t> a(kCapacity), b(kCapacity), order(kLanes),
            words(kLanes * width, UINT32_MAX);
        std::vector<FabricBucket> rows;
        for (unsigned i = 0; i < kLanes; ++i) {
            rows.push_back({3 * (kLanes - 1 - i), 1 + i % 3});
            order[i] = (i * 17 + 9) % kLanes;
        }
        if (floating) {
            order = {0, 36, 4, 4, 1};
        }
        for (unsigned i = 0; i < kCapacity; ++i) {
            a[i] = floating ? std::bit_cast<std::uint32_t>(i * 0.0625f) : 100 + i;
            b[i] = floating ? std::bit_cast<std::uint32_t>(-(i * 0.0625f)) : 200 + i;
        }
        const auto layout = group == kIndices.size() ? PackFabric(rows, kCapacity)
                                                     : PackFabric(kBuckets, kCapacity);
        std::vector<std::uint32_t> expected(kLanes * (width + 6));
        for (auto& word : expected) {
            if (!(input >> word)) {
                throw std::runtime_error("Invalid Fabric reference");
            }
        }
        const std::array<std::span<const std::uint32_t>, 2> tables{layout, order};
        const std::array<std::span<std::uint32_t>, 3>       outputs{a, b, words};
        computer.Run(graphs[group], Dispatch{kLanes, {}, {}, {}, tables, outputs, {}});
        for (unsigned column = 0; column < width + 6; ++column) {
            for (unsigned lane = 0; lane < kLanes; ++lane) {
                const auto actual = column < width       ? words[lane * width + column]
                                    : column < width + 3 ? a[lane * 3 + column - width]
                                                         : b[lane * 3 + column - width - 3];
                const auto target = expected[lane * (width + 6) + column];
                ObserveWord(kLabels[group], actual);
                if (actual != target) {
                    std::cerr << kLabels[group] << " column " << column << " lane " << lane
                              << " Warp 0x" << std::hex << target << " device 0x" << actual
                              << std::dec << '\n';
                    throw std::runtime_error("Fabric reference mismatch");
                }
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected data after Fabric samples");
    }

    /*
     * No invalid pointer is passed to Warp. Check the portable guard policy independently.
     */
    for (const auto& invalid : std::array<std::vector<std::uint32_t>, 4>{
             std::vector<std::uint32_t>{},
             {1},
             {3, UINT32_MAX},
             {6, 0}
    }) {
        std::array                    data{1u, 2u, 3u, 4u, 5u};
        std::array                    layout{2u, 3u, 2u, 5u, 5u, 0u};
        std::array                    order{2u, 1u, UINT32_MAX, 0u};
        std::array<std::uint32_t, 16> result{};
        result.fill(UINT32_MAX);
        const std::array tables{std::span<const std::uint32_t>(invalid)};
        const std::array<std::span<std::uint32_t>, 4> outputs{data, layout, order, result};
        computer.Run(graphs.back(), Dispatch{1, {}, {}, {}, tables, outputs, {}});
        if (data != std::array{1u, 55u, 88u, 4u, 5u} ||
            result != std::array{5u, 4u, 2u, 3u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 55u, 3u}) {
            throw std::runtime_error("Fabric range or alias validation failed");
        }
    }
}

}  // namespace XOS::Parallix
