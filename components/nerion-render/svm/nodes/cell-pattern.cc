/**
 * @file cell-pattern.cc
 * @brief Evaluate cellular textures with deterministic site ordering and fractal layering.
 */

#include "cell-pattern.h"
#include "inputs.h"
#include "lattice.h"
#include "noise.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Metric used to order nearby cells, independent of the selected feature.
 */
enum class Metric {
    /**
     * @brief Straight-line distance.
     */
    EUCLIDEAN,
    /**
     * @brief Sum of absolute displacements.
     */
    MANHATTAN,
    /**
     * @brief Maximum displacement along a single axis.
     */
    CHEBYSHEV,
    /**
     * @brief Power norm with a user-defined exponent.
     */
    MINKOWSKI
};

/**
 * @brief Map integer grid indices to reproducible positive displacements.
 * @tparam N Active spatial dimensions, from two through four.
 * @param index Unsigned cell words stored modulo two to the power of 32.
 * @return Independent PCG samples with unused components set to zero.
 */
template <int N>
glm::vec4 Permute(glm::uvec4 index) noexcept {
    /*
     * Apply two triangular updates separated by an arithmetic shift. Unsigned
     * multiplication has defined wrapping even on negative grid coordinates.
     */
    constexpr unsigned   kFactor = 1664525;
    constexpr std::array kLeft{1, 2, 0, 1};
    constexpr std::array kRight{3, 0, 1, 2};
    index = index * kFactor + 1013904223u;
    for (int round = 0; round < 2; ++round) {
        if (round) {
            for (int j = 0; j < N; ++j) {
                index[j] ^= std::uint32_t(std::bit_cast<std::int32_t>(index[j]) >> 16);
            }
        }
        for (int j = 0; j < N; ++j) {
            if constexpr (N == 2) {
                index[j] += index[1 - j] * kFactor;
            } else if constexpr (N == 3) {
                index[j] += index[(j + 1) % 3] * index[(j + 2) % 3];
            } else {
                index[j] += index[kLeft[j]] * index[kRight[j]];
            }
        }
    }

    /*
     * Remove the sign bit before converting at binary32 precision.
     */
    glm::vec4 result{};
    for (int j = 0; j < N; ++j) {
        result[j] = float(index[j] & 0x7fffffffu) * 0x1p-31f;
    }
    return result;
}

/**
 * @brief Enumerate a Cartesian neighborhood with the first axis changing fastest.
 * @tparam N Active axis count.
 * @tparam Radius Number of cells on either side of the containing cell.
 * @return Immutable table of relative cell positions in tie-breaking order.
 */
template <int N, int Radius>
constexpr auto Offsets() noexcept {
    /*
     * The soft minimum uses two rings. All other searches need one.
     */
    constexpr int kWidth = 2 * Radius + 1;
    constexpr int kCount = [] {
        int count = 1;
        for (int j = 0; j < N; ++j) {
            count *= kWidth;
        }
        return count;
    }();
    std::array<glm::ivec4, kCount> offsets{};
    for (int i = 0; i < kCount; ++i) {
        int code = i;
        for (int axis = 0; axis < N; ++axis) {
            offsets[i][axis] = code % kWidth - Radius;
            code /= kWidth;
        }
    }
    return offsets;
}

/**
 * @brief Cached positions and seeds for one cell on the current baking worker.
 * @tparam N Active coordinate dimensions.
 * @tparam Radius Radius of the search in whole cells.
 */
template <int N, int Radius>
class Neighborhood final {
public:

    /**
     * @brief Relative integer coordinates in a stable enumeration order.
     */
    static constexpr auto offsets_ = Offsets<N, Radius>();

    /**
     * @brief Reuse a neighborhood across adjacent texels without keeping graph owners alive.
     * @param origin Integer location in active floating-point coordinates.
     * @param octave Frequency band of the current fractal sample.
     * @return Per-thread storage valid until the next lookup using the same slot.
     */
    static const Neighborhood& At(glm::vec4 origin, unsigned octave) noexcept {
        /*
         * Adjacent texels revisit the same bands in sequence. A single
         * slot would overwrite every lower frequency before its next use.
         * Keep storage bounded even for a four-dimensional two-ring search.
         */
        thread_local std::array<Neighborhood, 4> bands;
        auto&                                    cache = bands[octave % bands.size()];
        if (!cache.ready_ || cache.origin_ != origin) {
            cache.origin_ = origin;
            cache.ready_  = true;
            for (int axis = 0; axis < N; ++axis) {
                cache.base_[axis] = std::uint32_t(std::int64_t(std::fmod(origin[axis], 0x1p32f)));
            }
            for (std::size_t i = 0; i < offsets_.size(); ++i) {
                if constexpr (N == 1) {
                    const float w   = origin.x + offsets_[i].x;
                    cache.seeds_[i] = {float(Lattice<1>({Bits(w)})) * 0x1p-32f, 0, 0, 0};
                } else {
                    cache.seeds_[i] = Permute<N>(cache.base_ + glm::uvec4{offsets_[i]});
                }
            }
        }
        return cache;
    }

    /**
     * @brief Locate a site relative to the origin cell.
     * @param i Neighbor index.
     * @param randomness Displacement fraction, from zero through one.
     * @return Local site coordinates.
     */
    [[nodiscard]] glm::vec4 Site(std::size_t i, float randomness) const noexcept {
        return glm::vec4{offsets_[i]} + randomness * seeds_[i];
    }

    /**
     * @brief Obtain a site's RGB seed independently of its displacement strength.
     * @param i Neighbor index.
     * @return Three decorrelated channels, extending a short coordinate key when needed.
     */
    [[nodiscard]] glm::vec3 ColorAt(std::size_t i) const noexcept {
        if constexpr (N == 1) {
            return glm::vec3{WhitePattern({0, 0, 0, origin_.x + offsets_[i].x}, 1, true)};
        } else if constexpr (N == 2) {
            return glm::vec3{Permute<3>(base_ + glm::uvec4{offsets_[i]})};
        } else {
            return glm::vec3{seeds_[i]};
        }
    }

private:

    /**
     * @brief Cell index and its modular integer representation, initially invalid.
     */
    glm::vec4  origin_{};
    glm::uvec4 base_{};
    bool       ready_{};

    /**
     * @brief Unscaled random displacement for each relative cell.
     */
    std::array<glm::vec4, offsets_.size()> seeds_{};
};

/**
 * @brief Local controls shared by all octaves of a single sample.
 */
struct Search {
    /**
     * @brief Distance ordering and exponent for the Minkowski power sum.
     */
    Metric metric_{};
    float  exponent_{};
    /**
     * @brief Displacement magnitude and smoothing radius in cell units.
     */
    float randomness_{}, smoothing_{};
    /**
     * @brief Select the second nearest site and evaluate optional colors when connected.
     */
    bool second_{}, color_{};
};

/**
 * @brief Rank a displacement without taking an unnecessary root.
 * @tparam N Active axis count.
 * @param delta Difference between the sample point and one site.
 * @param search Distance settings.
 * @return A monotone distance measure for positive exponents.
 */
template <int N>
float Rank(glm::vec4 delta, const Search& search) noexcept {
    const auto v = glm::abs(delta);
    switch (search.metric_) {
    case Metric::EUCLIDEAN: return glm::dot(v, v);
    case Metric::MANHATTAN: return v.x + v.y + v.z + v.w;
    case Metric::CHEBYSHEV: return std::max(std::max(v.x, v.y), std::max(v.z, v.w));
    case Metric::MINKOWSKI: {
        float sum = 0;
        for (int i = 0; i < N; ++i) {
            sum += std::pow(v[i], search.exponent_);
        }
        return sum;
    }
    }
    return 0;
}

/**
 * @brief Recover the metric distance once the winning site is known.
 * @param rank Monotone distance returned by Rank.
 * @param search Selected metric and exponent.
 * @return Actual distance in cell units.
 */
float Finish(float rank, const Search& search) noexcept {
    if (search.metric_ == Metric::EUCLIDEAN) {
        return std::sqrt(rank);
    }
    return search.metric_ == Metric::MINKOWSKI ? std::pow(rank, 1.f / search.exponent_) : rank;
}

/**
 * @brief Find the nearest or next nearest site, preserving ties in lattice order.
 * @tparam N Active axis count.
 * @param cells Local jitter sources.
 * @param local Point relative to the origin cell.
 * @param search Distance and selection settings.
 * @return Index of the selected site.
 */
template <int N>
std::size_t
Nearest(const Neighborhood<N, 1>& cells, glm::vec4 local, const Search& search) noexcept {
    /*
     * Promote the previous winner to runner-up on every strict improvement.
     */
    float       best = std::numeric_limits<float>::infinity(), next = best;
    std::size_t first = 0, second = 0;
    for (std::size_t i = 0; i < cells.offsets_.size(); ++i) {
        const auto rank = Rank<N>(cells.Site(i, search.randomness_) - local, search);
        if (rank < best) {
            next   = best;
            second = first;
            best   = rank;
            first  = i;
        } else if (search.second_ && rank < next) {
            next   = rank;
            second = i;
        }
    }
    return search.second_ ? second : first;
}

/**
 * @brief Blend site attributes with the same smooth minimum as the distance.
 * @tparam N Active axis count.
 * @param origin Integer origin of this neighborhood.
 * @param local Coordinates inside the origin cell.
 * @param search Metric and kernel controls.
 * @param octave Frequency band used to cache neighbor seeds.
 * @return Smooth distance, color and position in octave space.
 */
template <int N>
VoronoiSample
Smooth(glm::vec4 origin, glm::vec4 local, const Search& search, unsigned octave) noexcept {
    /*
     * A soft minimum also receives contributions from the second ring.
     * Initialize from the first sample so there is no artificial zero site.
     */
    const auto&   cells  = Neighborhood<N, 2>::At(origin, octave);
    const float   radius = search.smoothing_;
    VoronoiSample result;
    for (std::size_t i = 0; i < cells.offsets_.size(); ++i) {
        const auto site = cells.Site(i, search.randomness_);
        const auto rank = Rank<N>(site - local, search);
        /*
         * Farther sites have zero weight. Compare squared distances before
         * evaluating the square root or the polynomial blend.
         */
        const float extent = result.distance_ + radius;
        if (i != 0 && search.metric_ == Metric::EUCLIDEAN && rank > extent * extent) {
            continue;
        }
        const auto distance = Finish(rank, search);
        const auto weight =
            i == 0
                ? 1.f
                : glm::smoothstep(0.f, 1.f, 0.5f + 0.5f * (result.distance_ - distance) / radius);
        if (weight == 0) {
            continue;
        }

        /*
         * The polynomial correction on position and pigment is damped
         * relative to the correction on the scalar distance field.
         */
        const float correction = radius * weight * (1 - weight);
        const float bias       = correction / (1 + 3 * radius);
        result.distance_       = glm::mix(result.distance_, distance, weight) - correction;
        result.position_       = glm::mix(result.position_, site, weight) - bias;
        if (search.color_) {
            result.color_ = glm::mix(result.color_, cells.ColorAt(i), weight) - bias;
        }
    }
    result.position_ += origin;
    return result;
}

/**
 * @brief Compute edge distance or half the spacing between neighboring sites.
 * @tparam N Active axis count.
 * @param origin Integer coordinate of the sample's cell.
 * @param local Position relative to that cell.
 * @param search Euclidean search settings.
 * @param radius Center a second search on the winning site for an inscribed sphere.
 * @param octave Frequency band used to cache neighbor seeds.
 * @return Distance in cell units.
 */
template <int N>
float Boundary(
    glm::vec4     origin,
    glm::vec4     local,
    const Search& search,
    bool          radius,
    unsigned      octave) noexcept {
    const auto& cells = Neighborhood<N, 1>::At(origin, octave);
    if constexpr (N == 1) {
        if (!radius) {
            /*
             * In one dimension only the left and right midpoints bound
             * the interval associated with the origin cell.
             */
            const auto  site   = [&](int i) { return cells.Site(i, search.randomness_).x; };
            const float center = site(1);
            return std::min(
                std::abs((site(0) + center) * 0.5f - local.x),
                std::abs((site(2) + center) * 0.5f - local.x));
        }
    }

    /*
     * The radius query visits another neighborhood. Preserve the winning
     * position and offset by value before changing this worker's cache.
     */
    const auto winner  = Nearest(cells, local, search);
    const auto closest = cells.Site(winner, search.randomness_);
    float      best    = std::numeric_limits<float>::infinity();
    if (radius) {
        const auto  offset = glm::vec4{cells.offsets_[winner]};
        const auto& around = Neighborhood<N, 1>::At(origin + offset, octave + 1);
        for (std::size_t i = 0; i < around.offsets_.size(); ++i) {
            if (i == around.offsets_.size() / 2) {
                continue;
            }
            const auto separation = offset + around.Site(i, search.randomness_) - closest;
            best                  = std::min(best, glm::dot(separation, separation));
        }
        return 0.5f * std::sqrt(best);
    }

    /*
     * Project onto each bisecting plane. Ignore numerically coincident sites.
     */
    const auto nearest = closest - local;
    for (std::size_t i = 0; i < cells.offsets_.size(); ++i) {
        const auto  candidate = cells.Site(i, search.randomness_) - local;
        const auto  normal    = candidate - nearest;
        const float squared   = glm::dot(normal, normal);
        if (squared > 1.e-4f) {
            best =
                std::min(best, 0.5f * glm::dot(nearest + candidate, normal) / std::sqrt(squared));
        }
    }
    return best;
}

/**
 * @brief Combine cellular octaves and restore site coordinates to input space.
 * @tparam N Active dimension. In one dimension the internal X lane represents W.
 * @param inputs Texture controls and connected inputs.
 * @param point Unscaled coordinates with inactive lanes set to zero.
 * @return Selected feature and the optional color and position fields.
 * @throws std::domain_error For nonfinite coordinates, invalid exponents or unresolved inputs.
 */
template <int N>
VoronoiSample EvaluateCells(const Inputs& inputs, glm::vec4 point) {
    /*
     * Only distance and pigment features use non-Euclidean norms. Edge and
     * inscribed radius use Euclidean geometry even after switching metrics.
     */
    const auto feature   = inputs.Property<std::string>("feature", "F1");
    const bool edge      = feature == "DISTANCE_TO_EDGE";
    const bool radius    = feature == "N_SPHERE_RADIUS";
    const bool normalize = !radius && inputs.Property("normalize", false);
    Search     search;
    search.second_     = feature == "F2";
    search.color_      = inputs.node_.needs_color_;
    search.randomness_ = std::clamp(inputs.Scalar("randomness", 1), 0.f, 1.f);
    if (feature == "SMOOTH_F1") {
        search.smoothing_ = std::clamp(inputs.Scalar("smoothness", 1) * 0.5f, 0.f, 0.5f);
    }
    if (N > 1 && !edge && !radius) {
        const auto metric = inputs.Property<std::string>("metric", "EUCLIDEAN");
        if (metric == "MANHATTAN") {
            search.metric_ = Metric::MANHATTAN;
        } else if (metric == "CHEBYCHEV") {
            search.metric_ = Metric::CHEBYSHEV;
        } else if (metric == "MINKOWSKI") {
            search.metric_   = Metric::MINKOWSKI;
            search.exponent_ = inputs.Scalar("exponent", 0.5f);
            if (!(search.exponent_ > 0)) {
                throw std::domain_error("Minkowski exponent must be positive");
            }
        }
    }

    /*
     * Normalization uses a diagonal of the jitter envelope. A second-nearest
     * feature spans twice this range. Edges use the one-axis bound.
     */
    const float extent = 0.5f * (1 + search.randomness_);
    float       limit  = extent;
    if (normalize && !edge) {
        glm::vec4 diagonal{};
        for (int j = 0; j < N; ++j) {
            diagonal[j] = extent;
        }
        limit = Finish(Rank<N>(diagonal, search), search) * (search.second_ ? 2.f : 1.f);
    }

    /*
     * Fractional detail contributes only part of the final octave. Positions
     * interpolate toward finer sites instead of accumulating like distances.
     */
    const float scale  = inputs.Scalar("scale", 5);
    const float detail = radius ? 0.f : std::clamp(inputs.Scalar("detail", 0), 0.f, 15.f);
    const float roughness =
        detail > 0 ? std::clamp(inputs.Scalar("roughness", 0.5f), 0.f, 1.f) : 0.f;
    const float   step  = detail > 0 ? inputs.Scalar("lacunarity", 2) : 1.f;
    const auto    base  = point * scale;
    float         total = 0, frequency = 1, amplitude = 1;
    VoronoiSample result;
    if (!std::isfinite(detail)) {
        throw std::domain_error("Nonfinite Voronoi detail");
    }
    for (int i = 0; i <= std::ceil(detail) && amplitude != 0.f && frequency != 0.f; ++i) {
        const auto p = base * frequency;
        for (int j = 0; j < N; ++j) {
            if (!std::isfinite(p[j])) {
                throw std::domain_error("Nonfinite Voronoi coordinate");
            }
        }
        const auto  origin = glm::floor(p);
        const auto  local  = p - origin;
        const float weight = amplitude * std::min(1.f, detail + 1.f - i);
        if (edge || radius) {
            const float distance = Boundary<N>(origin, local, search, radius, i) / frequency;
            result.distance_ =
                i == 0 ? distance
                       : glm::mix(result.distance_, std::min(result.distance_, distance), weight);
            total = glm::mix(total, limit / frequency, weight);
        } else {
            VoronoiSample sample;
            if (search.smoothing_ > 0) {
                sample = Smooth<N>(origin, local, search, i);
            } else {
                const auto& cells    = Neighborhood<N, 1>::At(origin, i);
                const auto  selected = Nearest(cells, local, search);
                const auto  site     = cells.Site(selected, search.randomness_);
                sample.position_     = site + origin;
                sample.distance_     = Finish(Rank<N>(site - local, search), search);
                if (search.color_) {
                    sample.color_ = cells.ColorAt(selected);
                }
            }
            total += weight;
            result.distance_ += sample.distance_ * weight;
            result.color_ += sample.color_ * weight;
            result.position_ = glm::mix(result.position_, sample.position_ / frequency, weight);
        }
        amplitude *= roughness;
        frequency *= step;
    }
    if (normalize && total > 0) {
        result.distance_ /= edge ? total : total * limit;
        result.color_ /= total;
    }

    /*
     * Inactive dimensions never expose smoothing corrections. Degenerate
     * scale has no inverse and maps the position to the origin.
     */
    for (int i = N; i < 4; ++i) {
        result.position_[i] = 0;
    }
    result.position_ = scale != 0 ? result.position_ / scale : glm::vec4{0};
    if constexpr (N == 1) {
        result.position_ = {0, 0, 0, result.position_.x};
    }
    return result;
}

}  // namespace

/**
 * @brief Route the W socket separately from the spatial coordinate input.
 * @param inputs Immutable node and its already evaluated operands.
 * @param point Spatial coordinates before frequency scaling.
 * @return All active fields from a single cellular search.
 * @throws std::domain_error For nonfinite coordinates or invalid texture controls.
 */
VoronoiSample CellPattern(const Inputs& inputs, glm::vec3 point) {
    switch (inputs.Dimensions()) {
    case 1:  return EvaluateCells<1>(inputs, {inputs.Scalar("w", 0), 0, 0, 0});
    case 2:  return EvaluateCells<2>(inputs, {point.x, point.y, 0, 0});
    case 3:  return EvaluateCells<3>(inputs, {point, 0});
    default: return EvaluateCells<4>(inputs, {point, inputs.Scalar("w", 0)});
    }
}

}  // namespace XOS::Nerion::Detail
