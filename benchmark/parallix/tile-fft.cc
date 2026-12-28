/**
 * @file tile-fft.cc
 * @brief Test complex FFTs with four distinct rows and a device-resident round trip.
 */

#include "tile-fft.h"
#include "comparison.h"

#include <parallix/core/nodes/tile-fft.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/task-graph.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

/**
 * @brief Record forward and inverse complex transform kernels.
 * @param names Optional set of operations exercised by name.
 * @return Forward and inverse kernels sharing the complex spectrum.
 * @throws std::logic_error For invalid recording operations or result arity.
 */
std::vector<Kernel> TileFftProbes(std::set<std::string_view>* names) {
    /*
     * Bind planes separately so the device can reuse both outputs of the
     * forward kernel as inputs to the inverse, without a host conversion.
     */
    std::vector<Kernel> programs;
    for (const bool inverse : {false, true}) {
        programs.push_back(Kernel([&] {
            const std::string_view name = inverse ? "tile_ifft" : "tile_fft";
            if (names) {
                names->insert(name);
            }
            const auto real   = TileLoad(Input(inverse ? "spectrumReal" : "signalReal"));
            const auto imag   = TileLoad(Input(inverse ? "spectrumImag" : "signalImag"));
            const auto result = Exercised::ApplyComponents(name, std::array{real, imag});
            if (result.size() != 2) {
                throw std::logic_error("Expected two complex FFT components");
            }
            TileStore(Buffer(inverse ? "outputReal" : "spectrumReal"), result[0]);
            TileStore(Buffer(inverse ? "outputImag" : "spectrumImag"), result[1]);
        }));
    }
    return programs;
}

/**
 * @brief Compare both directions and their composition with the Warp CPU fixture.
 * @param computer Selected adapter.
 * @throws std::runtime_error For a malformed fixture or numerical mismatch.
 */
void TestTileFft(const Computer& computer) {
    /*
     * Each row holds a complex input, forward transform, inverse transform
     * of the same input and inverse of the forward transform, in that order.
     */
    constexpr std::size_t                    kCount = 4 * kGroupSize;
    std::array<float, kCount>                real{}, imag{};
    std::array<std::array<float, 6>, kCount> expected{};
    std::ifstream                            data("benchmark/parallix/tile-fft-reference.txt");
    for (std::size_t i = 0; i < kCount; ++i) {
        data >> real[i] >> imag[i];
        for (auto& value : expected[i]) {
            data >> value;
        }
    }
    std::string trailing;
    if (!data || (data >> trailing)) {
        throw std::runtime_error("Invalid Warp FFT fixture");
    }

    /*
     * Chain the transforms in a single submission. Test the inverse alone
     * as well so paired sign or permutation errors cannot cancel.
     */
    const auto                               programs = TileFftProbes();
    const TaskGraph                          pair(programs);
    std::array<std::array<float, kCount>, 6> outputs{};
    computer.Run(pair, {real, imag, outputs[0], outputs[1], outputs[4], outputs[5]});
    computer.Run(programs[1], {real, imag, outputs[2], outputs[3]});

    /*
     * Compare all components to the independent Warp output. The separate
     * scaling check allows round-off relative to the exact mathematical identity.
     */
    constexpr std::array<std::string_view, 3> kNames{"tile_fft", "tile_ifft", "fft.roundtrip"};
    for (std::size_t i = 0; i < kCount; ++i) {
        for (std::size_t j = 0; j < outputs.size(); ++j) {
            const auto actual = outputs[j][i];
            const auto label  = kNames[j / 2];
            Observe(label, actual);
            if (!std::isfinite(actual) || std::bit_cast<std::uint32_t>(actual) !=
                                              std::bit_cast<std::uint32_t>(expected[i][j])) {
                throw std::runtime_error(
                    std::string(label) + " mismatch at sample " + std::to_string(i) + " field " +
                    std::to_string(j));
            }
        }
        if (std::abs(outputs[4][i] - real[i] * 64.0f) > 0x1p-14f ||
            std::abs(outputs[5][i] - imag[i] * 64.0f) > 0x1p-14f) {
            throw std::runtime_error(
                "Incorrect FFT round-trip scaling at sample " + std::to_string(i));
        }
    }
}

}  // namespace XOS::Parallix
