/**
 * @file particle.cc
 * @brief Compare eight contact steps and their fused reverse pass across launch boundaries.
 */

#include "particle.h"

#include <parallix/core/nodes/gradient.h>

#include <array>
#include <bit>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace XOS::Parallix {

namespace {
/**
 * @brief Integrate an independent damped particle and differentiate its final energy.
 * @param position Initial displacement.
 * @param velocity Initial speed.
 * @param drive Constant acceleration.
 * @return Final displacement, speed, energy and three input derivatives.
 * @throws std::logic_error For an invalid expression or recording context.
 */
std::array<Value, 6> Simulate(Value position, Value velocity, Value drive) {
    /*
     * Unroll the same eight updates as the reference. Both state variables
     * must use the same contact decision, including exact grazing impacts.
     */
    auto x = position, v = velocity;
    for (unsigned step = 0; step < 8; ++step) {
        const auto force = drive - x * 0.375f;
        const auto speed = v * 0.96875f + force * 0.125f;
        const auto trial = x + speed * 0.125f;
        const auto hit   = trial < 0.0f;
        x                = Select(hit, -trial, trial);
        v                = Select(hit, speed * -0.5f, speed);
    }
    const auto energy   = x * x * 0.375f + v * v;
    const auto gradient = Gradients(energy, std::array{position, velocity, drive});
    return {x, v, energy, gradient[0], gradient[1], gradient[2]};
}
}

/**
 * @brief Compare repeated multi-input maps with a Warp particle trajectory and its gradients.
 * @param computer Bound general-purpose device.
 * @param input Binary particle payload following the common stress header.
 * @param seed Original input seed for reproducible diagnostics.
 * @param lanes Total rows across all batches.
 * @param batches Number of launches, including empty domains.
 * @return Total number of raw result words that differ from Warp CPU.
 * @throws std::runtime_error For malformed fixtures or incorrect result extents.
 */
std::size_t TestParticleStress(
    const Computer& computer,
    std::istream&   input,
    std::uint32_t   seed,
    std::uint32_t   lanes,
    std::uint32_t   batches) {
    /*
     * Pin the launch schedule independently of the producer. A large
     * dispatch followed by a tiny one exposes stale extents and bindings.
     */
    constexpr std::array<std::uint32_t, 39> kLengths{
        0,    1,    2,    3,    7,    8,     9,     15,    16,  17,  31,  32,  33,
        63,   64,   65,   127,  128,  129,   255,   256,   257, 511, 512, 513, 1023,
        1024, 1025, 4095, 4096, 4097, 65535, 65536, 65537, 65,  64,  63,  1,   0};
    std::array<std::uint32_t, kLengths.size()> sizes{};
    if (batches != kLengths.size() || lanes != 215215 ||
        !input.read(reinterpret_cast<char*>(sizes.data()), sizeof(sizes)) || sizes != kLengths) {
        throw std::runtime_error("Unexpected particle launch schedule");
    }

    /*
     * Stream one batch at a time. All forward and gradient columns are
     * returned by a single Map call with no intermediate device readback.
     */
    const auto& device   = computer.Target();
    std::size_t failures = 0, samples = 0;
    for (unsigned batch = 0; batch < batches; ++batch) {
        const auto                 count = sizes[batch];
        std::vector<std::uint32_t> rows(count * 9);
        if (count &&
            !input.read(
                reinterpret_cast<char*>(rows.data()), rows.size() * sizeof(std::uint32_t))) {
            throw std::runtime_error("Truncated particle batch");
        }
        std::vector<float> x(count), v(count), a(count);
        for (unsigned i = 0; i < count; ++i) {
            x[i] = std::bit_cast<float>(rows[9 * i]);
            v[i] = std::bit_cast<float>(rows[9 * i + 1]);
            a[i] = std::bit_cast<float>(rows[9 * i + 2]);
        }
        const auto results = computer.MapHost(x, std::span{v}, a, Simulate);
        for (unsigned column = 0; column < results.size(); ++column) {
            if (results[column].size() != count) {
                throw std::runtime_error("Stale particle result length");
            }
            for (unsigned i = 0; i < count; ++i) {
                const auto expected = rows[9 * i + 3 + column];
                const auto actual   = std::bit_cast<std::uint32_t>(results[column][i]);
                if (actual != expected && ++failures <= 8) {
                    std::cerr << Name(device.backend_) << '[' << device.index_ << "] particle seed "
                              << seed << " batch " << batch << " lane " << i << " column " << column
                              << " Warp 0x" << std::hex << expected << " device 0x" << actual
                              << std::dec << '\n';
                }
            }
            samples += count;
        }
    }
    if (input.peek() != std::char_traits<char>::eof() || samples != 6 * lanes) {
        throw std::runtime_error("Unexpected particle payload length");
    }
    std::cout << "PARALLIX_WARP_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
              << seed << ',' << lanes << ',' << samples << ',' << failures << ",particles\n";
    return failures;
}

}  // namespace XOS::Parallix
