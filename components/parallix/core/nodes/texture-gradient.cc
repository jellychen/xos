/**
 * @file texture-gradient.cc
 * @brief Interpolate spatial differences and center mip residuals in Warp CPU order.
 */

#include "texture-gradient.h"

#include "index.h"
#include "linear.h"
#include "scalar.h"
#include "../ir/recording.h"

#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Parallix::Detail {

namespace {
/**
 * @brief Reduce a compacted footprint in x, y, z order.
 * @param values Working array of corner values, overwritten in place.
 * @param count Number of remaining values, a power of two.
 * @param cell Original filtering weights.
 * @param skip Axis already reduced by differencing, or the rank for a full blend.
 * @return Filtered difference or centered sample.
 * @throws std::logic_error For invalid operands.
 */
Value Interpolate(
    std::array<Value, 8>&   values,
    unsigned                count,
    const TextureFootprint& cell,
    unsigned                skip) {
    for (unsigned axis = 0; count > 1; ++axis) {
        if (axis == skip) {
            continue;
        }
        const auto f = cell.fractions_[axis];
        count /= 2;
        for (unsigned j = 0; j < count; ++j) {
            values[j] = values[2 * j] * (1.0f - f) + values[2 * j + 1] * f;
        }
    }
    return values[0];
}

/**
 * @brief Interpolate offsets relative to the first texel to retain small mip differences.
 * @param cell One channel at one sampled level.
 * @param rank Number of active texture axes.
 * @return Filtered residual without the common offset.
 * @throws std::logic_error For invalid operands.
 */
Value Residual(const TextureFootprint& cell, unsigned rank) {
    auto       offsets = cell.corners_;
    const auto count   = 1u << rank;
    for (unsigned i = 1; i < count; ++i) {
        offsets[i] = offsets[i] - cell.corners_[0];
    }
    offsets[0] = Constant(0);
    return Interpolate(offsets, count, cell, rank);
}

/**
 * @brief Suppress unselected channels before reducing a weighted difference.
 * @param seed One upstream channel weight.
 * @param difference Channel difference, possibly nonfinite.
 * @return Positive zero for either signed zero seed, otherwise the product.
 * @throws std::logic_error For invalid operands.
 */
Value Weighted(Value seed, Value difference) {
    return Select((AsUInt(seed) & UInt(0x7fffffff)) < UInt(1), Constant(0), seed * difference);
}

/**
 * @brief Contract channel seeds at each edge before spatial interpolation.
 * @param cells One footprint per channel at this mip level.
 * @param rank Number of texture axes.
 * @param axis Axis already reduced by differencing.
 * @param seed Upstream weights in channel order.
 * @param weight Relative contribution of this level.
 * @return Scaled coordinate derivative in original units.
 * @throws std::logic_error For invalid graph operands.
 */
Value CoordinateSlope(
    std::span<const TextureFootprint> cells,
    unsigned                          rank,
    unsigned                          axis,
    Value                             seed,
    Value                             weight) {
    /*
     * Channel reduction and interpolation do not commute in floating
     * point. Preserve the channel order even for sparse output seeds.
     */
    std::array<Value, 8> edges{};
    const auto           step  = 1u << axis;
    unsigned             count = 0;
    for (unsigned i = 0; i < (1u << rank); ++i) {
        if (!(i & step)) {
            for (std::size_t channel = 0; channel < cells.size(); ++channel) {
                const auto& v    = cells[channel].corners_;
                const auto  term = Weighted(seed[channel], v[i + step] - v[i]);
                edges[count]     = channel ? edges[count] + term : term;
            }
            ++count;
        }
    }
    const auto slope = Interpolate(edges, count, cells.front(), axis);
    const auto scale = weight * cells.front().scales_[axis];
    return Select(0.0f < scale, scale * slope, Constant(0));
}
}

/**
 * @brief Associate all channels of one sampler with a common pullback.
 * @param coordinates Spatial inputs in u, v, w order.
 * @param result Channels replaced by consecutive snapshots of their raw payloads.
 * @param linear True when spatial derivatives use adjacent texels.
 * @param lower Owned footprints from the base or lower mip.
 * @param upper Owned footprints from the adjacent level, empty for a single level.
 * @param fraction Clamped mip fraction, present only with upper footprints.
 * @throws std::logic_error For inconsistent footprints or invalid graph arguments.
 */
void AttachTextureGradient(
    std::span<const Value>          coordinates,
    std::span<Value>                result,
    bool                            linear,
    std::vector<TextureFootprint>&& lower,
    std::vector<TextureFootprint>&& upper,
    std::optional<Value>            fraction) {
    if (lower.size() != result.size() || upper.size() != (fraction ? result.size() : 0)) {
        throw std::logic_error("Incomplete texture mip derivative");
    }

    /*
     * The scalar formulas can finish far apart. Group the final bitcasts
     * so the reverse traversal collects all cotangents before interpolation.
     */
    if (result.size() > 1) {
        for (auto& channel : result) {
            channel = AsUInt(channel);
        }
        for (auto& channel : result) {
            channel = AsFloat(channel);
        }
    }
    const auto         rank = static_cast<unsigned>(coordinates.size());
    std::vector<Value> inputs(coordinates.begin(), coordinates.end());
    if (fraction) {
        inputs.push_back(*fraction);
    }
    const auto source = Vec(inputs);
    const auto output = Vec(result);
    (void)Recording::Current().WithPullback(
        source,
        output,
        [rank, linear, fraction, low = std::move(lower), high = std::move(upper)](Value seed) {
            const auto         zero   = Constant(0);
            const auto         weight = fraction ? 1.0f - *fraction : Constant(1);
            std::vector<Value> slopes(rank, zero);
            if (linear) {
                for (unsigned axis = 0; axis < rank; ++axis) {
                    auto slope = CoordinateSlope(low, rank, axis, seed, weight);
                    if (fraction) {
                        slope = slope + CoordinateSlope(high, rank, axis, seed, *fraction);
                    }
                    slopes[axis] = zero + slope;
                }
            }
            if (fraction) {
                /*
                 * Interpolate centered residuals for small inter-level differences.
                 * Recover independently when one channel overflows.
                 */
                Value total;
                for (std::size_t i = 0; i < low.size(); ++i) {
                    auto difference = high[i].sample_ - low[i].sample_;
                    if (linear) {
                        const auto centered = (high[i].corners_[0] - low[i].corners_[0]) +
                                              (Residual(high[i], rank) - Residual(low[i], rank));
                        difference          = Select(IsFinite(centered), centered, difference);
                    }
                    const auto term = Weighted(seed[i], difference);
                    total           = i ? total + term : term;
                }
                slopes.push_back(zero + total);
            }
            return Vec(slopes);
        });
}

}  // namespace XOS::Parallix::Detail
