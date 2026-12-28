/**
 * @file random-extra.cc
 * @brief Check signed draws, tile generators, Poisson counts and procedural fields.
 */

#include "random-extra.h"
#include "comparison.h"

#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/noise.h>
#include <parallix/core/nodes/random.h>
#include <parallix/core/nodes/warp.h>

#include <array>
#include <bit>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Use two complete groups and three active lanes to check repeated seeds.
 */
constexpr unsigned kSamples = 131;

}

/**
 * @brief Record the programs used for both execution and shader validation.
 * @param names Optional inventory of all Warp names exercised by the probes.
 * @return Signed and tiled streams, event draws and two field programs.
 * @throws std::logic_error For invalid graph operations or component counts.
 */
std::vector<Kernel> RandomExtraProbes(std::set<std::string_view>* names) {
    const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
        if (names) {
            names->insert(name);
        }
        return Exercised::Apply(name, args);
    };

    /*
     * Keep all 32 signed bits. Floating outputs are reinterpreted as
     * words too, so the reference checks every mantissa bit.
     */
    std::vector<Kernel> programs;
    programs.push_back(Kernel([&] {
        const auto       stream = RandInit(UInt(997), Tid());
        const auto       group  = RandInit(UInt(42), Tid() / UInt(64));
        const auto       output = AtomicBuffer("words", kSamples * 7);
        const std::array words{
            call("randi", {stream}),
            call("randi", {stream, UInt(0u - 913u), UInt(307)}),
            call("tile_randi", {group}),
            call("tile_randi", {group, UInt(0u - 27u), UInt(6)}),
            AsUInt(call("tile_randf", {group.Get()})),
            AsUInt(call("tile_randf", {group, Constant(-2), Constant(6)})),
            RandU(stream)};
        for (unsigned j = 0; j < words.size(); ++j) {
            (void)AtomicExchange(output, Tid() * UInt(7) + UInt(j), words[j]);
        }
    }));

    /*
     * Check the word following every event sample to expose differences
     * in the number of rejection iterations, including the zero-rate case.
     */
    programs.push_back(Kernel([&] {
        const auto stream = RandInit(UInt(2026), Tid());
        const auto output = AtomicBuffer("events", kSamples * 2);
        const auto count  = call("poisson", {stream, Input("rates")[Tid()]});
        (void)AtomicExchange(output, Tid() * UInt(2), count);
        (void)AtomicExchange(output, Tid() * UInt(2) + UInt(1), RandU(stream));
    }));

    /*
     * Sample either side of zero, negative periodic cells, exact boundaries
     * and zero through three octaves. Use both public field entry points.
     */
    for (bool spatial : {false, true}) {
        programs.push_back(Kernel([&] {
            const auto         seed = RandInit(UInt(101), Tid());
            const auto         x    = (Float(Tid() % UInt(17)) - 8.0f) * 0.625f;
            const auto         y    = (Float(Tid() % UInt(9)) - 4.0f) * 0.875f;
            const auto         z    = (Float(Tid() % UInt(13)) - 6.0f) * 0.75f;
            const auto         n    = Tid() % UInt(4);
            std::vector<Value> values;
            if (!spatial) {
                values.push_back(Noise(seed, x));
                values.push_back(PNoise(seed, x, UInt(3)));
            }
            values.push_back(
                spatial ? call("noise", {seed, x, y, z}) : call("noise", {seed, x, y}));
            values.push_back(
                spatial ? call("pnoise", {seed, x, y, z, UInt(3), UInt(2), UInt(4)})
                        : call("pnoise", {seed, x, y, UInt(3), UInt(2)}));
            constexpr std::string_view kCurl = "curlnoise";
            if (names) {
                names->insert(kCurl);
            }
            const auto flow =
                spatial ? Exercised::ApplyComponents(
                              kCurl, std::array{seed, x, y, z, n, Constant(1.5f), Constant(0.25f)})
                        : Exercised::ApplyComponents(
                              kCurl, std::array{seed, x, y, n, Constant(2), Constant(0.5f)});
            if (flow.size() != (spatial ? 3u : 2u)) {
                throw std::logic_error("Unexpected curl dimension");
            }
            values.insert(values.end(), flow.begin(), flow.end());
            for (unsigned j = 0; j < values.size(); ++j) {
                Buffer("field" + std::to_string(j)).Store(Tid(), values[j]);
            }
        }));
    }
    return programs;
}

/**
 * @brief Compare sampled streams, event counts and lattice fields with Warp.
 * @param computer Selected adapter.
 * @throws std::runtime_error For invalid fixture data or an unexpected result.
 */
void TestRandomExtra(const Computer& computer) {
    /*
     * Pool the nine exact words and eleven floating observations per row.
     * The seventh word tests the scalar stream after both signed draws.
     */
    std::ifstream input("benchmark/parallix/random-extra-reference.txt");
    std::array<std::array<std::uint32_t, 9>, kSamples> words{};
    std::array<std::array<float, 11>, kSamples>        fields{};
    std::array<float, kSamples>                        rates{};
    for (unsigned i = 0; i < kSamples; ++i) {
        for (auto& word : words[i]) {
            input >> word;
        }
        input >> rates[i];
        for (auto& field : fields[i]) {
            input >> field;
        }
    }
    std::string trailing;
    if (!input || (input >> trailing)) {
        throw std::runtime_error("Invalid Warp random field reference");
    }

    const auto                              programs = RandomExtraProbes();
    std::array<std::uint32_t, kSamples * 7> streams{};
    std::array<std::uint32_t, kSamples * 2> events{};
    const std::array                        bindings{std::span<std::uint32_t>(streams)};
    computer.Run(programs[0], Dispatch{kSamples, {}, {}, {}, {}, bindings});
    computer.Run(programs[1], {rates}, {}, {}, {events});
    std::array<std::array<float, kSamples>, 11> result{};
    computer.Run(programs[2], {result[0], result[1], result[2], result[3], result[4], result[5]});
    computer.Run(programs[3], {result[6], result[7], result[8], result[9], result[10]});
    for (unsigned i = 0; i < kSamples; ++i) {
        for (unsigned j = 0; j < words[i].size(); ++j) {
            const auto actual = j < 7 ? streams[i * 7 + j] : events[i * 2 + j - 7];
            ObserveWord("random.stream", actual);
            if (actual != words[i][j]) {
                throw std::runtime_error(
                    "Random word mismatch at " + std::to_string(i) + "," + std::to_string(j));
            }
        }
        /*
         * Nine significant decimal digits round-trip through binary32.
         * Compare signed zeros and every last mantissa bit as well.
         */
        for (unsigned j = 0; j < fields[i].size(); ++j) {
            const auto actual = result[j][i];
            Observe("random.field", actual);
            if (std::bit_cast<std::uint32_t>(actual) !=
                std::bit_cast<std::uint32_t>(fields[i][j])) {
                throw std::runtime_error(
                    "Noise mismatch at " + std::to_string(i) + "," + std::to_string(j) + " got " +
                    std::to_string(actual) + " expected " + std::to_string(fields[i][j]));
            }
        }
    }
}

}  // namespace XOS::Parallix
