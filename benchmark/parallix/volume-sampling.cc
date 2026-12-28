/**
 * @file volume-sampling.cc
 * @brief Compare Warp trilinear samples and independent Tape input gradients.
 */

#include <parallix/parallix.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/volume.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/volume.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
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
 * @brief Record one scalar, vector or indexed sampler with its seeded reverse pass.
 * @param name Warp sampling operation under test.
 * @param width Number of scalar forward results per lane.
 * @param lanes Number of independent probes.
 * @return Program writing raw samples, position slopes and optional field derivatives.
 * @throws std::logic_error For invalid graphs or an unexpected result shape.
 */
Kernel SamplingKernel(std::string_view name, unsigned width, unsigned lanes) {
    return Kernel([&] {
        /*
         * The field is shared across lanes. Indexed probes scatter into a
         * separate zeroed gradient buffer with one word per voxel.
         */
        const auto     grid = Table("volume"), rows = Table("points");
        const bool     indexed = name.ends_with("_index");
        const unsigned stride  = width + 3 + indexed;
        const auto     output  = AtomicBuffer("output", lanes * stride);
        const auto     base    = Tid() * UInt(width + 5);
        const auto     read    = [&](unsigned index) {
            return AsFloat(ReadWord(rows, base + UInt(index)));
        };
        const Vector3      point{read(0), read(1), read(2)};
        const auto         mode = ReadWord(rows, base + UInt(3)), background = read(4);
        std::vector<Value> targets{point.x_, point.y_, point.z_}, forward, seeds;
        if (indexed) {
            targets.push_back(background);
            const auto data = Input("data"), slopes = AtomicBuffer("slopes", 512);
            forward = Warp::ApplyComponents(
                name,
                std::array{grid, point.x_, point.y_, point.z_, mode, data, background, slopes});
        } else {
            forward =
                Warp::ApplyComponents(name, std::array{grid, point.x_, point.y_, point.z_, mode});
        }
        if (forward.size() != width) {
            throw std::logic_error("Incorrect volume sampling result width");
        }
        for (unsigned i = 0; i < width; ++i) {
            seeds.push_back(read(5 + i));
        }
        const auto gradient = Gradients(Vec(forward), targets, Vec(seeds));
        unsigned   column   = 0;
        for (auto value : {std::span<const Value>(forward), std::span<const Value>(gradient)}) {
            for (auto item : value) {
                (void)AtomicExchange(output, Tid() * UInt(stride) + UInt(column++), AsUInt(item));
            }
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
            throw std::runtime_error("Truncated sampling data");
        }
    }
}

/**
 * @brief Reject replay of mutable tables and mismatched derivative storage.
 * @throws std::runtime_error If an unsafe recording or dispatch is accepted.
 */
void CheckGuards() {
    /*
     * Sampling writable volumes is valid in the forward pass. A reverse
     * traversal cannot reconstruct coefficients overwritten by other lanes.
     */
    bool rejected = false;
    try {
        (void)Kernel([] {
            const auto grid = AtomicBuffer("mutable_grid", 640);
            const auto x    = Constant(1.25f);
            (void)Grad(VolumeSampleF(grid, {x, x, x}, UInt(1)), x);
        });
    } catch (const std::logic_error& error) {
        rejected = std::string_view(error.what()) == "Volume gradients require a read-only table";
    }
    if (!rejected) {
        throw std::runtime_error("Unexpected mutable sampling replay");
    }

    /*
     * A forward read at the last voxel must never silently drop the
     * corresponding derivative. Validate before launching any work.
     */
    const auto                     kernel = SamplingKernel("volume_sample_index", 1, 1);
    std::array<float, 513>         data{};
    const std::array               views{View(data)};
    std::array<std::uint32_t, 5>   result{};
    std::array<std::uint32_t, 512> slopes{};
    const std::array outputs{std::span<std::uint32_t>(result), std::span<std::uint32_t>(slopes)};
    const std::array<std::span<const std::uint32_t>, 2> tables{};
    try {
        Validate(kernel, Dispatch{1, {}, {}, {}, tables, outputs, views});
    } catch (const std::invalid_argument& error) {
        if (std::string_view(error.what()) == "Derivative length mismatch: data") {
            return;
        }
        throw;
    }
    throw std::runtime_error("Accepted a truncated voxel gradient");
}

/**
 * @brief Compare complete forward and reverse buffers on every selected adapter.
 * @param path Fixture produced by the pinned Warp CPU implementation.
 * @param all Include every available general-purpose adapter.
 * @throws std::runtime_error For invalid fixtures, execution errors or mismatches.
 */
void Replay(const char* path, bool all) {
    CheckGuards();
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
     * Reuse channel zero for the scalar volume and channel one for the
     * external field. Vector sampling observes three independent channels.
     */
    std::ifstream input(path);
    unsigned      lanes{}, seed{};
    if (!(input >> lanes >> seed) ||
        !((lanes == 67 && seed == 237914051u) || (lanes == 4097 && seed == 3816832701u))) {
        throw std::runtime_error("Invalid sampling fixture");
    }
    std::array<Point3, 512> field{};
    std::array<float, 512>  density{}, data{};
    for (unsigned i = 0; i < field.size(); ++i) {
        std::array<std::uint32_t, 3> words{};
        ReadRow(input, words);
        field[i]   = std::bit_cast<Point3>(words);
        density[i] = field[i][0];
        data[i]    = field[i][1];
    }
    const Volume scalar({8, 8, 8}, density, -7.25f), vector({8, 8, 8}, field, {-1, 4, -7});
    for (auto suffix : {"", "_f", "_v", "_grad", "_grad_f", "_index", "_grad_index"}) {
        std::string name;
        unsigned    width{};
        if (!(input >> name >> width) || name != std::string("volume_sample") + suffix ||
            width != (name.find("grad") != std::string::npos ? 4u
                      : name.ends_with("_v")                 ? 3u
                                                             : 1u)) {
            throw std::runtime_error("Invalid sampling header");
        }
        const bool                 indexed = name.ends_with("_index");
        const unsigned             stride  = width + 3 + indexed;
        const unsigned             count   = lanes * stride;
        std::vector<std::uint32_t> rows(lanes * (width + 5)), expected(count + (indexed ? 512 : 0)),
            actual(expected.size());
        for (unsigned i = 0; i < lanes; ++i) {
            ReadRow(input, std::span(rows).subspan(i * (width + 5), width + 5));
            ReadRow(input, std::span(expected).subspan(i * stride, stride));
        }
        ReadRow(input, std::span(expected).subspan(count));
        const auto       kernel = SamplingKernel(name, width, lanes);
        const auto&      grid   = width == 3 ? vector : scalar;
        const std::array tables{grid.Words(), std::span<const std::uint32_t>(rows)};
        std::vector<std::span<std::uint32_t>> outputs{std::span(actual).first(count)};
        std::vector<View>                     views;
        if (indexed) {
            outputs.push_back(std::span(actual).subspan(count));
            views.emplace_back(data);
        }
        for (const auto& computer : targets) {
            const auto& device = computer.Target();
            std::transform(
                expected.begin(), expected.begin() + count, actual.begin(), [](auto word) {
                    return ~word;
                });
            std::fill(actual.begin() + count, actual.end(), 0);
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, outputs, views});
            for (std::size_t i = 0; i < actual.size(); ++i) {
                if (expected[i] != actual[i]) {
                    std::cerr << name << " " << Name(device.backend_) << " word " << i << " lane "
                              << i / stride << " column " << i % stride << " Warp 0x" << std::hex
                              << expected[i] << " actual 0x" << actual[i] << '\n';
                    throw std::runtime_error("Volume sampling comparison failed");
                }
            }
            std::cout << "PARALLIX_SAMPLING," << Name(device.backend_) << ',' << device.index_
                      << ',' << name << ',' << width << ',' << lanes << ',' << seed << ','
                      << actual.size() << ",0";
            if (lanes == 67) {
                for (auto word : actual) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (!(input >> std::ws).eof()) {
        throw std::runtime_error("Trailing sampling data");
    }
    std::cout << "Volume sampling checks passed\n";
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
            throw std::invalid_argument("Expected cpu|all and a volume sampling reference");
        }
        XOS::Parallix::Replay(argv[2], std::string_view(argv[1]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
