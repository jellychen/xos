/**
 * @file gabor.cc
 * @brief Evaluate two- and three-dimensional anisotropic Gabor noise.
 */

#include "gabor.h"
#include "lattice.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Radian half-turn, shared by angular jitter and the Gaussian envelope.
 */
constexpr float kPi = std::numbers::pi_v<float>;

/**
 * @brief One of eight independent contributions in a lattice cell.
 */
struct Impulse {
    /**
     * @brief Random center in cell space and a symmetric unit sign in W.
     */
    glm::vec4 center_;

    /**
     * @brief Unit wave direction, with zero Z in a planar field.
     */
    glm::vec3 axis_;
};

/**
 * @brief Obtain independent uniform coordinates from a spatial cell and stream index.
 * @tparam Volume True for a three-dimensional cell.
 * @param cell Integer-valued floating-point lattice coordinates.
 * @param stream Independent seed for direction, position or sign.
 * @param channel Coordinate component selected by a distinct permutation.
 * @return Stable uniform deviate in the closed unit interval.
 */
template <bool Volume>
float Random(glm::vec3 cell, float stream, int channel = 0) noexcept {
    /*
     * Permute the original floating-point words before hashing. Recasting
     * negative cell indices as integers would change every negative tile.
     */
    const auto x = Bits(cell.x), y = Bits(cell.y), z = Bits(cell.z), w = Bits(stream);
    if constexpr (Volume) {
        if (channel == 1) {
            return float(Lattice<4>({z, x, w, y})) * 0x1p-32f;
        }
        if (channel == 2) {
            return float(Lattice<4>({w, z, y, x})) * 0x1p-32f;
        }
        return float(Lattice<4>({x, y, z, w})) * 0x1p-32f;
    } else {
        return float(channel ? Lattice<3>({w, x, y}) : Lattice<3>({x, y, w})) * 0x1p-32f;
    }
}

/**
 * @brief Retain just the current stencil on each CPU worker.
 * @details This fixed-size cache has no scene ownership. A change to any direction
 * control or cell rebuilds all active impulses. Frequency affects only evaluation.
 */
class Stencil final {
public:

    /**
     * @brief Integrate all impulses whose compact support contains the sample.
     * @tparam Volume Whether the kernel has a third dimension.
     * @param point Sample in lattice space.
     * @param direction Unit preferred direction, or the planar angle in X.
     * @param spread Angular jitter scale from zero to one.
     * @param frequency Cycles per lattice unit.
     * @return Complex field with the real component first.
     */
    template <bool Volume>
    glm::vec2 Sample(glm::vec3 point, glm::vec3 direction, float spread, float frequency) noexcept {
        /*
         * Adjacent texels normally share the same 3 by 3 neighborhood. Cache
         * centers and directions, leaving only distance and phase per tap.
         */
        const auto cell = glm::floor(point);
        if (!ready_ || cell != cell_ || direction != direction_ || spread != spread_ ||
            Volume != volume_) {
            Rebuild<Volume>(cell, direction, spread);
        }
        const auto         local = point - cell;
        glm::vec2          sum{};
        constexpr unsigned kCells = Volume ? 27 : 9;
        for (unsigned i = 0; i < kCells; ++i) {
            /*
             * Accumulate each cell separately to preserve the reduction order.
             * A unit support radius bounds both the neighborhood and the window.
             */
            glm::vec2 partial{};
            for (const auto& wave : cells_[i]) {
                const auto  delta  = local - glm::vec3{wave.center_};
                const float radius = glm::dot(delta, delta);
                if (radius >= 1) {
                    continue;
                }
                const float d     = kPi * radius;
                const float gain  = wave.center_.w * 0.5f * (1.f + std::cos(d)) * std::exp(-d);
                const float phase = (2 * kPi) * glm::dot(delta, frequency * wave.axis_);
                partial += gain * glm::vec2{std::cos(phase), std::sin(phase)};
            }
            sum += partial;
        }
        return sum;
    }

private:

    /**
     * @brief Stratify eight signed waves in each neighboring cell.
     * @tparam Volume Whether to include adjacent Z planes.
     * @param cell Center cell index.
     * @param direction Unit spatial direction or planar angle in X.
     * @param spread Angular jitter scale from zero to one.
     */
    template <bool Volume>
    void Rebuild(glm::vec3 cell, glm::vec3 direction, float spread) noexcept {
        /*
         * A spatial pole has no preferred azimuth. Pick the positive X meridian
         * there so that a partially randomized axial direction stays finite.
         */
        const float     azimuth     = Volume ? std::atan2(direction.y, direction.x) : direction.x;
        const float     inclination = Volume ? std::acos(std::clamp(direction.z, -1.f, 1.f)) : 0.f;
        const glm::vec3 aligned =
            Volume ? direction : glm::vec3{std::cos(azimuth), std::sin(azimuth), 0};
        constexpr int kCells = Volume ? 27 : 9;
        for (int i = 0; i < kCells; ++i) {
            /*
             * The X index changes fastest. Each impulse owns three random
             * streams so its sign stays independent of position and angle.
             */
            const glm::vec3 offset{i % 3 - 1, i / 3 % 3 - 1, Volume ? i / 9 - 1 : 0};
            const auto      site = cell + offset;
            for (int j = 0; j < 8; ++j) {
                auto&           wave   = cells_[i][j];
                const float     stream = static_cast<float>(3 * j);
                const glm::vec3 position{
                    Random<Volume>(site, stream + 1),
                    Random<Volume>(site, stream + 1, 1),
                    Volume ? Random<true>(site, stream + 1, 2) : 0.f};
                wave.center_ = {
                    offset + position, Random<Volume>(site, stream + 2) < 0.5f ? -1.f : 1.f};
                if (spread == 0) {
                    wave.axis_ = aligned;
                } else if constexpr (Volume) {
                    const float theta = inclination + kPi * Random<true>(site, stream) * spread;
                    const float phi   = azimuth + kPi * Random<true>(site, stream, 1) * spread;
                    wave.axis_        = {
                        std::sin(theta) * std::cos(phi),
                        std::sin(theta) * std::sin(phi),
                        std::cos(theta)};
                } else {
                    const float phi = azimuth + (Random<false>(site, stream) - 0.5f) * kPi * spread;
                    wave.axis_      = {std::cos(phi), std::sin(phi), 0};
                }
            }
        }
        cell_      = cell;
        direction_ = direction;
        spread_    = spread;
        volume_    = Volume;
        ready_     = true;
    }

    /**
     * @brief Impulses for at most three adjacent planes. A planar sample uses nine cells.
     */
    std::array<std::array<Impulse, 8>, 27> cells_{};

    /**
     * @brief Reuse key consisting of center cell, angular controls and dimensionality.
     */
    glm::vec3 cell_{}, direction_{};
    float     spread_{};
    bool      volume_{}, ready_{};
};

}  // namespace

/**
 * @brief Evaluate the three correlated sockets from a single complex field.
 * @param inputs Gabor settings and linked direction controls.
 * @param point Position in lattice units.
 * @return Value, phase and magnitude normalized for the active dimension.
 * @throws std::domain_error For unresolved inputs or nonfinite coordinates.
 */
glm::vec3 GaborPattern(const Inputs& inputs, glm::vec3 point) {
    /*
     * A worker reuses only numeric samples. The cache never holds an authoring
     * graph, a mutable material or a reference into a frame.
     */
    thread_local Stencil stencil;
    const bool           volume    = inputs.Property<std::string>("dimensions", "2D") == "3D";
    const float          frequency = std::max(0.001f, inputs.Scalar("frequency", 2));
    const float          spread    = 1 - std::clamp(inputs.Scalar("anisotropy", 1), 0.f, 1.f);
    if (!std::isfinite(glm::dot(point, point))) {
        throw std::domain_error("Invalid Gabor coordinates");
    }

    /*
     * The three-dimensional Gaussian has a smaller second moment. Six
     * standard deviations span the nominal intensity range in both modes.
     */
    glm::vec2 sum{};
    float     norm = 6;
    if (volume) {
        auto        axis   = inputs.Vector("direction", {1, 1, 0});
        const float length = glm::length(axis);
        axis               = length > 0 ? axis / length : glm::vec3{0, 0, 1};
        sum                = stencil.Sample<true>(point, axis, spread, frequency);
        norm *= std::sqrt(1.f / std::numbers::sqrt2_v<float>);
    } else {
        point.z           = 0;
        const float angle = inputs.Scalar("angle", kPi / 4);
        sum               = stencil.Sample<false>(point, {angle, 0, 0}, spread, frequency);
    }
    return {
        0.5f + sum.y / (2 * norm),
        (std::atan2(sum.y, sum.x) + kPi) / (2 * kPi),
        glm::length(sum) / norm};
}

}  // namespace XOS::Nerion::Detail
