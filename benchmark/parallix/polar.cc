/**
 * @file polar.cc
 * @brief Compare signed polar stretches and derivatives to Warp CPU.
 */

#include <parallix/parallix.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/decompose.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>

#include <algorithm>
#include <array>
#include <bit>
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
 * @brief Number of deformation gradients per reusable launch.
 */
constexpr unsigned kBatch = 20000;

/**
 * @brief Two row-major three by three matrices per input or output record.
 */
constexpr unsigned kStride = 18;

/**
 * @brief Record one signed polar decomposition and the complete stretch pullback.
 * @return A kernel producing stretch and input gradient from two matrices per lane.
 * @throws std::logic_error For invalid graph bindings.
 */
Kernel Program() {
    return Kernel([] {
        const auto input = Table("input"), output = AtomicBuffer("output", kBatch * kStride);
        const auto base = Tid() * UInt(kStride);
        const auto load = [&](unsigned start) {
            std::array<Value, 9> values;
            for (unsigned i = 0; i < 9; ++i) {
                values[i] = AsFloat(ReadWord(input, base + UInt(start + i)));
            }
            return Mat(3, 3, values);
        };
        /*
         * The matrix participates in both the rotation and the final product.
         * A disconnected factor derivative would miss the first contribution.
         */
        const auto a = load(0), weights = load(9);
        const auto [u, sigma, v] = Svd3(a);
        const auto stretch       = Transpose(u * Transpose(v)) * a;
        const auto gradient      = Grad(stretch, a, weights);
        for (unsigned i = 0; i < kStride; ++i) {
            const auto matrix = i < 9 ? stretch : gradient;
            (void)AtomicExchange(output, base + UInt(i), AsUInt(matrix[(i % 9) / 3][i % 3]));
        }
    });
}

/**
 * @brief Read integer encodings with no floating point conversions.
 * @param file Binary stream positioned at a word boundary.
 * @param words Exact destination range.
 * @throws std::runtime_error For truncated records.
 */
void Read(std::ifstream& file, std::span<std::uint32_t> words) {
    if (!file.read(reinterpret_cast<char*>(words.data()), words.size_bytes())) {
        throw std::runtime_error("Truncated polar reference");
    }
}

/**
 * @brief Compare all batches to the independent Warp outputs for every selected device.
 * @param path Binary little-endian reference file.
 * @param all Include all general devices available at runtime.
 * @throws std::runtime_error For a malformed file, launch failure or different result.
 */
void Replay(const char* path, bool all) {
    std::ifstream                file(path, std::ios::binary);
    std::array<std::uint32_t, 2> header{};
    Read(file, header);
    if (std::endian::native != std::endian::little || header[0] != 1000000 ||
        header[1] != 3290129123u) {
        throw std::runtime_error("Wrong polar reference header");
    }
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
     * Reuse one graph and bounded staging buffers. Complementing every expected
     * word ensures a missing store fails even when the expected result is zero.
     */
    const auto                 kernel = Program();
    std::vector<std::uint32_t> input(kBatch * kStride), expected(input.size()),
        actual(input.size());
    const std::array tables{std::span<const std::uint32_t>(input)};
    const std::array buffers{std::span(actual)};
    unsigned         mismatches = 0;
    for (const auto& computer : targets) {
        file.seekg(sizeof(header));
        const auto& device   = computer.Target();
        unsigned    forwards = 0, gradients = 0;
        for (unsigned start = 0; start < header[0]; start += kBatch) {
            Read(file, input);
            Read(file, expected);
            std::ranges::transform(expected, actual.begin(), [](auto x) { return ~x; });
            computer.Run(kernel, Dispatch{kBatch, {}, {}, {}, tables, buffers, {}});
            for (std::size_t i = 0; i < actual.size(); ++i) {
                if (expected[i] != actual[i]) {
                    auto& errors = i % kStride < 9 ? forwards : gradients;
                    if (errors++ < 5) {
                        std::cerr << "Polar mismatch " << Name(device.backend_) << " lane "
                                  << start + i / kStride << " column " << i % kStride << " Warp 0x"
                                  << std::hex << expected[i] << " got 0x" << actual[i] << std::dec
                                  << '\n';
                    }
                }
            }
        }
        mismatches += forwards + gradients;
        std::cout << "PARALLIX_POLAR," << Name(device.backend_) << ',' << device.index_ << ','
                  << header[0] << ',' << header[1] << ',' << header[0] * kStride << ',' << forwards
                  << ',' << gradients << std::endl;
    }
    if (file.peek() != std::char_traits<char>::eof() || mismatches) {
        throw std::runtime_error("Polar comparison failed");
    }
    std::cout << "Polar checks passed\n";
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run a million signed polar cases on the selected device roster.
 * @param argc Executable and two arguments.
 * @param argv Device selection and reference path.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[1]) != "cpu" && std::string_view(argv[1]) != "all")) {
            throw std::invalid_argument("Expected cpu|all and a Warp polar reference");
        }
        XOS::Parallix::Replay(argv[2], std::string_view(argv[1]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
