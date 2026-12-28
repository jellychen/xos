/**
 * @file texture-adjoint.cc
 * @brief Compare Warp multichannel texture samples and independent Tape input gradients.
 */

#include <parallix/parallix.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/texture.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Evaluate one packed UV or UVW texture call with an independent channel seed.
 * @param rank Two or three normalized coordinates.
 * @param channels Two or four FP32 components.
 * @param lanes Independent input rows.
 * @return Frozen program with one output buffer for values and derivatives.
 * @throws std::logic_error For invalid texture or derivative operands.
 */
Kernel TextureKernel(unsigned rank, unsigned channels, unsigned lanes) {
    return Kernel([&] {
        /*
         * Pixel words are packed in increasing mip order. Each probe
         * supplies four coordinates including LOD, then one seed per channel.
         */
        using enum TextureAddress;
        using enum TextureFilter;
        const TextureLayout plane{
            {   8,      4},
            channels, 0, TextureFormat::F32, LINEAR, LINEAR, {WRAP, MIRROR}
        };
        const TextureLayout volume{
            {   8,      4,      2},
            channels, 0, TextureFormat::F32, LINEAR, LINEAR, {WRAP, MIRROR, BORDER}
        };
        const auto       image  = Texture(Table("image"), rank == 2 ? plane : volume);
        const auto       rows   = Table("points");
        const auto       output = AtomicBuffer("output", lanes * (channels + 4));
        const auto       base   = Tid() * UInt(channels + 4);
        const auto       read = [&](unsigned i) { return AsFloat(ReadWord(rows, base + UInt(i))); };
        const std::array points{read(0), read(1), read(2), read(3)};
        const auto       position = Vec(std::span(points).first(rank));
        const auto values = Warp::Apply("texture_sample", std::array{image, position, points[3]});
        std::vector<Value> seeds;
        for (unsigned i = 0; i < channels; ++i) {
            seeds.push_back(read(i + 4));
        }
        const auto slopes = Gradients(values, points, Vec(seeds));
        for (unsigned i = 0; i < channels; ++i) {
            (void)AtomicExchange(output, base + UInt(i), AsUInt(values[i]));
        }
        for (unsigned i = 0; i < 4; ++i) {
            (void)AtomicExchange(output, base + UInt(channels + i), AsUInt(slopes[i]));
        }
    });
}

/**
 * @brief Read a complete row of words while rejecting malformed fixtures.
 * @param input Stream positioned at the first word.
 * @param data Destination slice for this row.
 * @throws std::runtime_error For truncated or invalid data.
 */
void ReadRow(std::istream& input, std::span<std::uint32_t> data) {
    for (auto& word : data) {
        if (!(input >> word)) {
            throw std::runtime_error("Truncated texture data");
        }
    }
}

/**
 * @brief Compare complete forward and reverse buffers on every selected adapter.
 * @param path Fixture produced by the pinned Warp CPU implementation.
 * @param all Include every available general-purpose adapter.
 * @throws std::runtime_error For invalid fixtures, execution errors or mismatches.
 */
void Replay(const char* path, bool all) {
    std::vector<Computer> targets;
    targets.emplace_back(Backend::CPU);
    if (all) {
        for (const auto& device : Devices()) {
            if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                targets.emplace_back(device);
            }
        }
    }

    std::ifstream input(path);
    unsigned      lanes{}, seed{};
    if (!(input >> lanes >> seed) ||
        !((lanes == 67 && seed == 1125876953u) || (lanes == 4097 && seed == 2246176555u))) {
        throw std::runtime_error("Invalid texture fixture");
    }
    for (unsigned rank : {2u, 3u}) {
        for (unsigned channels : {2u, 4u}) {
            unsigned dimension{}, width{}, words{};
            if (!(input >> dimension >> width >> words) || dimension != rank || width != channels ||
                words != (rank == 2 ? 43 : 75) * channels) {
                throw std::runtime_error("Invalid texture adjoint header");
            }
            const unsigned             stride = channels + 4;
            std::vector<std::uint32_t> pixels(words), rows(lanes * stride), expected(rows.size()),
                actual(rows.size());
            ReadRow(input, pixels);
            for (unsigned lane = 0; lane < lanes; ++lane) {
                ReadRow(input, std::span(rows).subspan(lane * stride, stride));
                ReadRow(input, std::span(expected).subspan(lane * stride, stride));
            }
            const auto       kernel = TextureKernel(rank, channels, lanes);
            const std::array tables{
                std::span<const std::uint32_t>(pixels), std::span<const std::uint32_t>(rows)};
            const std::array outputs{std::span(actual)};
            for (const auto& computer : targets) {
                const auto& device = computer.Target();
                std::ranges::transform(expected, actual.begin(), [](auto word) { return ~word; });
                computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, outputs, {}});
                for (std::size_t i = 0; i < actual.size(); ++i) {
                    if (expected[i] != actual[i]) {
                        std::cerr << rank << "D " << channels << " channels "
                                  << Name(device.backend_) << " lane " << i / stride << " column "
                                  << i % stride << " Warp 0x" << std::hex << expected[i]
                                  << " actual 0x" << actual[i] << '\n';
                        throw std::runtime_error("Texture adjoint comparison failed");
                    }
                }
                std::cout << "PARALLIX_TEXTURE," << Name(device.backend_) << ',' << device.index_
                          << ',' << rank << ',' << channels << ',' << lanes << ',' << seed << ','
                          << actual.size() << ",0";
                if (lanes == 67) {
                    for (auto word : actual) {
                        std::cout << ',' << word;
                    }
                }
                std::cout << std::endl;
            }
        }
    }
    if (!(input >> std::ws).eof()) {
        throw std::runtime_error("Trailing texture data");
    }
    std::cout << "Texture adjoint checks passed\n";
}
}
}  // namespace XOS::Parallix

/**
 * @brief Select a device set and a pinned reference file.
 * @param argc Program name and two arguments.
 * @param argv Target mode followed by the reference file.
 * @return Zero only after all words match.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[1]) != "cpu" && std::string_view(argv[1]) != "all")) {
            throw std::invalid_argument("Expected cpu|all and a texture adjoint reference");
        }
        XOS::Parallix::Replay(argv[2], std::string_view(argv[1]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
