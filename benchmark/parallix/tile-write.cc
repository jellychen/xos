/**
 * @file tile-write.cc
 * @brief Exercise workgroup transfers, partial groups and contended float additions.
 */

#include "tile-write.h"
#include "comparison.h"

#include <parallix/core/nodes/tile-write.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

/**
 * @brief Record indexed group transfers and global atomics.
 * @param names Optional inventory of exercised Warp names.
 * @return Scatter, disjoint writes and contended writes.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> TileWriteProbes(std::set<std::string_view>* names) {
    const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
        if (names) {
            names->insert(name);
        }
        return Exercised::Apply(name, args);
    };
    std::vector<Kernel> programs;
    programs.push_back(Kernel([&] {
        const auto a       = TileLoad(Input("data"));
        const auto lane    = TileLane();
        const auto reverse = call("tile_slice_indexed", {a, UInt(UINT32_MAX) - lane});
        const auto mask    = UInt(0) < ((lane % UInt(3)) ^ UInt(1));
        const auto add     = UInt(0) < ((lane % UInt(7)) ^ UInt(3));
        const auto replace =
            call("tile_scatter_masked", {a, (lane * UInt(5) + UInt(3)) % UInt(64), -a, mask});
        const auto sum = call("tile_scatter_add", {replace, lane % UInt(4), a, add});
        TileStore(Buffer("reverse"), reverse);
        TileStore(Buffer("replace"), replace);
        TileStore(Buffer("sum"), sum);
    }));
    programs.push_back(Kernel([&] {
        const auto direct    = AtomicBuffer("direct", 128);
        const auto scattered = AtomicBuffer("scattered", 128);
        const auto assigned  = AtomicBuffer("assigned", 128);
        const auto a         = (Float(Tid()) + 1.0f) * 0.25f;
        const auto lane      = TileLane();
        const auto base      = Tid() - lane;
        const auto index     = (lane * UInt(7) + UInt(5)) % UInt(64);
        const auto old       = call("tile_atomic_add", {direct, a, base});
        const auto prior     = call("tile_atomic_add_indexed", {scattered, index, a, base});
        constexpr std::string_view kStore = "tile_store_indexed";
        if (names) {
            names->insert(kStore);
        }
        if (!Exercised::ApplyComponents(kStore, std::array{assigned, index, a, base}).empty()) {
            throw std::logic_error("Indexed store returned a value");
        }
        TileStore(Buffer("old"), old);
        TileStore(Buffer("prior"), prior);
    }));
    programs.push_back(Kernel([] {
        /*
         * Include two invalid offsets whose bitwise sum would wrap to zero.
         * Only the active lanes may request a ticket or increment the counter.
         */
        const auto words = AtomicBuffer("words", 3);
        const auto bad   = UInt(0x80000000u);
        TileStoreIndexed(words, bad, UInt(42), bad);
        const auto skipped = TileAtomicAddIndexed(words, UInt(UINT32_MAX), Constant(1));
        const auto ticket  = TileAtomicAddIndexed(words, UInt(0), Constant(1));
        (void)TileAtomicAddIndexed(words, UInt(1), UInt(1));
        TileStore(Buffer("tickets"), ticket + skipped);
    }));
    return programs;
}

/**
 * @brief Compare distributed transfers and all old values with references.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestTileWrite(const Computer& computer) {
    const auto    programs = TileWriteProbes();
    std::ifstream input("benchmark/parallix/tile-write-reference.txt");
    const auto    check = [&](float actual, bool active = true) {
        float expected = 0;
        if (!(input >> expected)) {
            throw std::runtime_error("Truncated tile write reference");
        }
        if (active) {
            Observe("tile.write", actual);
            if (actual != expected) {
                throw std::runtime_error(
                    "Tile transfer got " + std::to_string(actual) + " expected " +
                    std::to_string(expected));
            }
        }
    };
    std::array<float, 133> data{}, reverse{}, replace{}, sum{};
    for (unsigned i = 0; i < data.size(); ++i) {
        data[i] = float(i + 1) * 0.25f;
    }
    computer.Run(programs[0], {data, reverse, replace, sum});
    for (unsigned base = 0; base < data.size(); base += kGroupSize) {
        for (const auto* values : {&reverse, &replace, &sum}) {
            for (unsigned i = base; i < base + kGroupSize; ++i) {
                check(i < data.size() ? (*values)[i] : 0.0f, i < data.size());
            }
        }
    }

    /*
     * The first three fixture rows are mutated destinations. The next
     * two contain the old values returned by the independent additions.
     */
    std::array<std::array<std::uint32_t, 128>, 3> arrays{};
    for (unsigned j = 0; j < arrays.size(); ++j) {
        for (unsigned i = 0; i < 128; ++i) {
            const auto offset = (i / 64 * 5 + j) * 64 + i % 64;
            arrays[j][i]      = std::bit_cast<std::uint32_t>(float(offset) - 123.0f);
        }
    }
    std::array<float, 128> old{}, prior{};
    computer.Run(programs[1], {old, prior}, {}, {}, {arrays[0], arrays[1], arrays[2]});
    for (unsigned base : {0u, 64u}) {
        for (const auto& words : arrays) {
            for (unsigned i = base; i < base + 64; ++i) {
                check(std::bit_cast<float>(words[i]));
            }
        }
        for (const auto* values : {&old, &prior}) {
            for (unsigned i = base; i < base + 64; ++i) {
                check((*values)[i]);
            }
        }
    }
    std::string trailing;
    if (input >> trailing) {
        throw std::runtime_error("Unexpected extra tile write results");
    }

    /*
     * Contending writers have no fixed scheduling order. Compare all old
     * values as a multiset instead of associating them with thread IDs.
     */
    std::array<float, 133>       tickets{};
    std::array<std::uint32_t, 3> words{0, 0xfffffff0u, 0x7fc01234u};
    computer.Run(programs[2], {tickets}, {}, {}, {words});
    std::ranges::sort(tickets);
    for (unsigned i = 0; i < tickets.size(); ++i) {
        Observe("tile.ticket", tickets[i]);
        if (tickets[i] != float(i)) {
            throw std::runtime_error("Invalid contended f32 ticket");
        }
    }
    for (auto word : words) {
        ObserveWord("tile.counter", word);
    }
    if (std::bit_cast<float>(words[0]) != 133.0f || words[1] != 117u || words[2] != 0x7fc01234u) {
        throw std::runtime_error("Incorrect tile counter or invalid write");
    }
}

}  // namespace XOS::Parallix
