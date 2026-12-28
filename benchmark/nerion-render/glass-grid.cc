/**
 * @file glass-grid.cc
 * @brief Integrate the two sides of a rough dielectric into the forward lookup atlas.
 * @details Uses visible GGX slopes and bounded reflection sampling as in Eto and
 * Tokuyoshi (2023). The axes match the utility texture in Blender 5.1.2.
 * No renderer, scene graph, GPU or external lookup data is required.
 */

#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

/*
 * Sixteen 64-square planes span perceptual roughness. Each texel integrates
 * an 18-bit Hammersley sequence in ascending order, including its first point.
 */
constexpr unsigned kSide    = 64;
constexpr unsigned kLayers  = 16;
constexpr unsigned kBits    = 18;
constexpr unsigned kSamples = 1u << kBits;

/**
 * @brief Calculate the transmitted cosine at a microfacet, returning zero for TIR.
 * @param cosine View cosine at the facet.
 * @param inverse2 Squared incident to transmitted IOR ratio.
 * @return Nonnegative cosine on the other side of the boundary.
 */
float TransmittedCosine(float cosine, float inverse2) noexcept {
    return std::sqrt(std::max(0.f, 1.f - (1.f - cosine * cosine) * inverse2));
}

/**
 * @brief Evaluate the grazing basis for a unit interface.
 * @param cosine Absolute angle cosine clamped to the hemisphere.
 * @return Schlick's fifth-power term.
 */
float Grazing(float cosine) noexcept {
    const float x = 1.f - cosine;
    return x * x * x * x * x;
}

/**
 * @brief Sample visible GGX microfacets in the stretched view frame.
 * @param view X and Z components of the view in tangent space.
 * @param stretched Corresponding normalized view after stretching.
 * @param alpha Root mean square slope parameter.
 * @param z Cap height in the stretched frame.
 * @param circle Unit azimuth vector.
 * @return Absolute incident cosine and normal Z at the sampled microfacet.
 */
glm::vec2
SampleFacet(glm::vec2 view, glm::vec2 stretched, float alpha, float z, glm::vec2 circle) noexcept {
    /*
     * The view lies in the XZ plane. The other azimuth component enters
     * only through the length of the unstretched normal.
     */
    const auto      ring   = std::sqrt(std::max(0.f, 1.f - z * z)) * circle;
    const glm::vec2 slope  = alpha * (ring + glm::vec2{stretched.x, 0});
    const float     height = std::max(0.f, stretched.y + z);
    const float inv = 1.f / std::sqrt(std::max(1.e-30f, glm::dot(slope, slope) + height * height));
    return {std::clamp((view.x * slope.x + view.y * height) * inv, 0.f, 1.f), height * inv};
}

/**
 * @brief Compute Smith masking for an outgoing ray.
 * @param cosine Normal cosine after reflection or refraction.
 * @param variance Squared slope parameter.
 * @return Visible fraction, zero for rays below the relevant horizon.
 */
float Visibility(float cosine, float variance) noexcept {
    if (cosine <= 0.f) {
        return 0.f;
    }
    const float squared = cosine * cosine;
    return 2.f * cosine / (cosine + std::sqrt(squared + variance * (1.f - squared)));
}

/**
 * @brief Integrate one texel without sharing partial sums between workers.
 * @param cell Linear index in X, Y, roughness order.
 * @param circles Unit azimuths in radical-inverse order, borrowed during integration.
 * @return Inner Schlick scale, bias, inner transmission and outer transmission.
 */
glm::vec4 Integrate(unsigned cell, std::span<const glm::vec2> circles) noexcept {
    const float u         = float(cell % kSide) / (kSide - 1);
    const float v         = float(cell / kSide % kSide) / (kSide - 1);
    const float roughness = float(cell / (kSide * kSide)) / (kLayers - 1);
    const float alpha     = std::max(1.e-12f, roughness * roughness);
    const float a2        = alpha * alpha;

    /*
     * The inner grid is centered on the critical angle. This gives equal
     * resolution to the regions on either side of total internal reflection.
     */
    const float inner    = std::clamp(std::sqrt(u), 1.e-4f, 0.9999f);
    const float critical = std::sqrt(1.f - inner * inner);
    const float offset   = v * 2 - 1;
    const float mu =
        std::clamp(critical + offset * (offset < 0 ? critical : 1.f - critical), 1.e-4f, 0.9999f);
    const glm::vec2 view{std::sqrt(1.f - mu * mu), mu};
    const glm::vec2 stretch{alpha * view.x, mu};
    const float     length    = glm::length(stretch);
    const auto      stretched = stretch / length;

    /*
     * Only reflection benefits from excluding the invisible part of the
     * stretched cap. Correct its change in sampling density once per texel.
     */
    const float bound         = (1.f - a2) / (1.f + a2 * (1.f - view.x) / (1.f + view.x));
    const float normalization = (length + bound * mu) / (length + mu);

    /*
     * Above unit IOR the angle and interface parameters use separate axes.
     * The outer reflection basis is already stored in the first atlas tile.
     */
    const float     amplitude = std::clamp(u * u, 1.e-4f, 0.9999f);
    const float     inverse   = (1.f - amplitude) / (1.f + amplitude);
    const float     nv        = std::clamp(1.f - v * v, 1.e-4f, 0.9999f);
    const glm::vec2 outside{std::sqrt(1.f - nv * nv), nv};
    const auto      external = glm::normalize(glm::vec2{outside.x * alpha, nv});
    glm::vec4       sum{0};
    for (unsigned i = 0; i < kSamples; ++i) {
        const float t         = float(i) / kSamples;
        const auto  direction = circles[i];
        const auto  reflection =
            SampleFacet(view, stretched, alpha, t - (1 - t) * bound * stretched.y, direction);
        const float reflected = 2 * reflection.x * reflection.y - mu;
        const float weight    = normalization * Visibility(reflected, a2);
        const float edge      = Grazing(TransmittedCosine(reflection.x, 1 / (inner * inner)));
        sum.x += (1 - edge) * weight;
        sum.y += edge * weight;

        /*
         * Refraction samples the entire visible cap. Use the cosine on the
         * lower-index side in Schlick's expression in both directions.
         */
        const auto back = SampleFacet(view, stretched, alpha, t - (1 - t) * stretched.y, direction);
        const float exitCos = TransmittedCosine(back.x, 1 / (inner * inner));
        if (exitCos > 0.f) {
            const float transmitted = (mu - back.x * back.y) / inner + exitCos * back.y;
            sum.z += (1 - Grazing(exitCos)) * Visibility(transmitted, a2);
        }
        const auto front =
            SampleFacet(outside, external, alpha, t - (1 - t) * external.y, direction);
        const float entryCos    = TransmittedCosine(front.x, inverse * inverse);
        const float transmitted = (nv - front.x * front.y) * inverse + entryCos * front.y;
        sum.w += (1 - Grazing(front.x)) * Visibility(transmitted, a2);
    }
    return sum / float(kSamples);
}

/**
 * @brief Compute azimuths once and integrate independent rows in parallel.
 * @return Four little-endian half coefficients per word in texture order.
 * @throws std::runtime_error If an integral is nonfinite or out of range.
 */
std::vector<std::uint64_t> Generate() {
    std::vector<glm::vec2> circles(kSamples);
    for (unsigned i = 0; i < kSamples; ++i) {
        unsigned reversed = 0;
        for (unsigned bit = 0; bit < kBits; ++bit) {
            reversed = reversed * 2 + ((i >> bit) & 1u);
        }
        const float angle = float(reversed) * (2 * std::numbers::pi_v<float> / kSamples);
        circles[i]        = {std::cos(angle), std::sin(angle)};
    }

    /*
     * Each row has one writer. Join before validating and serializing the
     * results so the order is independent of the number of available cores.
     */
    std::vector<glm::vec4>    grid(kSide * kSide * kLayers);
    std::atomic_uint          next{};
    std::vector<std::jthread> workers;
    const auto                count = std::clamp(std::thread::hardware_concurrency(), 1u, 32u);
    for (unsigned worker = 0; worker < count; ++worker) {
        workers.emplace_back([&] {
            for (;;) {
                const unsigned first = next.fetch_add(kSide, std::memory_order_relaxed);
                if (first >= grid.size()) {
                    break;
                }
                for (unsigned x = first; x < first + kSide; ++x) {
                    grid[x] = Integrate(x, circles);
                }
            }
        });
    }
    workers.clear();
    std::vector<std::uint64_t> packed(grid.size());
    for (std::size_t i = 0; i < grid.size(); ++i) {
        for (int lane = 0; lane < 4; ++lane) {
            const float value = grid[i][lane];
            if (!(value >= 0 && value <= 1.001f)) {
                throw std::runtime_error("Invalid glass integral");
            }
            packed[i] |= std::uint64_t{glm::packHalf1x16(std::min(value, 1.f))} << (16 * lane);
        }
    }
    return packed;
}

}  // namespace

/**
 * @brief Export the integration grid as a C++ initializer.
 * @param argc Number of arguments including the executable.
 * @param argv Executable name and destination include file.
 * @return Zero on a complete export or one for an invalid invocation or write failure.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            throw std::invalid_argument("Expected an output file for the glass coefficients");
        }
        const auto    words = Generate();
        std::ofstream output;
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output.open(argv[1], std::ios::binary);
        output << "// Generated by benchmark/nerion-render/glass-grid.cc.\n"
               << std::hex << std::setfill('0');
        for (std::size_t i = 0; i < words.size(); ++i) {
            output << (i % 4 == 0 ? "    " : " ") << "0x" << std::setw(16) << words[i] << "ULL,";
            if (i % 4 == 3) {
                output << '\n';
            }
        }
        output.close();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
