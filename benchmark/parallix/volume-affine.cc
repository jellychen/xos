/**
 * @file volume-affine.cc
 * @brief Compare Warp volume transforms and independent Tape input gradients.
 */

#include <parallix/parallix.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/volume.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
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
 * @brief Use the public named path for all four affine maps and both precisions.
 * @param name Registered Warp operation name.
 * @param wide Use binary64 for all coordinates, seeds, outputs and derivatives.
 * @param lanes Number of independent probes.
 * @return Kernel writing six scalar results per lane, with low words first.
 * @throws std::logic_error For an unsupported graph or incorrect shape.
 */
Kernel TransformKernel(std::string_view name, bool wide, unsigned lanes) {
    return Kernel([&] {
        const auto     grid   = Table("volume");
        const auto     inputs = Table("points");
        const unsigned width  = wide ? 12 : 6;
        const auto     output = AtomicBuffer("output", lanes * width);
        const auto     base   = Tid() * UInt(width);
        const auto     read   = [&](unsigned i) {
            const auto at = base + UInt(wide ? i * 2 : i);
            const auto lo = ReadWord(inputs, at);
            return wide ? AsFloat64(lo, ReadWord(inputs, at + UInt(1))) : AsFloat(lo);
        };
        const std::array point{read(0), read(1), read(2)};
        const auto       seed = Vec({read(3), read(4), read(5)});
        const auto       forward =
            Warp::ApplyComponents(name, std::array{grid, point[0], point[1], point[2]});
        const auto gradient = Gradients(Vec(forward), point, seed);
        unsigned   column   = 0;
        for (const auto* group : {&forward, &gradient}) {
            for (auto value : *group) {
                if (wide) {
                    for (auto word : Bits64(value)) {
                        (void)AtomicExchange(output, base + UInt(column++), word);
                    }
                } else {
                    (void)AtomicExchange(output, base + UInt(column++), AsUInt(value));
                }
            }
        }
        if (column != width) {
            throw std::logic_error("Incorrect volume affine result width");
        }
    });
}

/**
 * @brief Compare every word before accepting a program or printing its completion.
 * @param path Reference rows generated on Warp CPU.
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

    /*
     * This non-symmetric map and its inverse have exactly representable
     * coefficients in both formats. The eight probes share the same grid.
     */
    const std::array<Point3, 3> matrix{
        {{0, -2, 0}, {1, 0, 0}, {0.5f, 0, 4}}
    };
    const std::array<float, 512> data{};
    const Volume                 grid({8, 8, 8}, data, -7.25f, matrix, {2, -1, 5});
    std::ifstream                input(path);
    unsigned                     count = 0;
    for (unsigned ordinal : {0u, 1u}) {
        for (auto suffix :
             {"index_to_world", "world_to_index", "index_to_world_dir", "world_to_index_dir"}) {
            std::string name;
            unsigned    selected{}, lanes{}, seed{};
            if (!(input >> name >> selected >> lanes >> seed) || selected != ordinal ||
                name != std::string("volume_") + suffix || (count && count != lanes) ||
                !((lanes == 67 && seed == 907347531u) || (lanes == 4097 && seed == 3169705629u))) {
                throw std::runtime_error("Invalid affine volume fixture");
            }
            count                            = lanes;
            const unsigned             width = ordinal ? 12 : 6;
            std::vector<std::uint32_t> points(lanes * width), expected(points.size()),
                actual(points.size());
            for (unsigned lane = 0; lane < lanes; ++lane) {
                for (auto* group : {&points, &expected}) {
                    for (auto& word : std::span(*group).subspan(lane * width, width)) {
                        if (!(input >> word)) {
                            throw std::runtime_error("Truncated affine volume data");
                        }
                    }
                }
            }
            const auto       kernel = TransformKernel(name, ordinal != 0, lanes);
            const std::array tables{grid.Words(), std::span<const std::uint32_t>(points)};
            const std::array buffers{std::span(actual)};
            for (const auto& computer : targets) {
                const auto& device = computer.Target();
                std::ranges::transform(expected, actual.begin(), [](auto word) { return ~word; });
                computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers, {}});
                for (std::size_t i = 0; i < actual.size(); ++i) {
                    if (expected[i] != actual[i]) {
                        std::cerr << name << " " << ordinal << " " << Name(device.backend_)
                                  << " lane " << i / width << " column " << i % width << " Warp 0x"
                                  << std::hex << expected[i] << " actual 0x" << actual[i] << '\n';
                        throw std::runtime_error("Volume affine comparison failed");
                    }
                }
                std::cout << "PARALLIX_AFFINE," << Name(device.backend_) << ',' << device.index_
                          << ',' << name << ',' << ordinal << ',' << lanes << ',' << seed << ','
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
        throw std::runtime_error("Trailing affine volume data");
    }
    std::cout << "Volume affine checks passed\n";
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
            throw std::invalid_argument("Expected cpu|all and a volume affine reference");
        }
        XOS::Parallix::Replay(argv[2], std::string_view(argv[1]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
