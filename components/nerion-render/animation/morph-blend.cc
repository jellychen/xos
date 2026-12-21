/**
 * @file morph-blend.cc
 * @brief Resolve sparse and full animation layers without editing unrelated Morph controls.
 */

#include "morph-blend.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Bind each targeted influence, saving original values only on first use.
 * @param weights Raw application controls in geometry order.
 * @param indices Mapped indices already verified against the destination width.
 */
void MorphBlend::Claim(std::span<const float> weights, std::span<const std::size_t> indices) {
    slots_.resize(weights.size());
    for (std::size_t i = 0; i < (indices.empty() ? weights.size() : indices.size()); ++i) {
        const auto index = indices.empty() ? i : indices[i];
        auto&      slot  = slots_[index];
        if (!slot.original_) {
            slot.original_ = weights[index];
        }
        ++slot.users_;
    }
}

/**
 * @brief Mark a track's slots for restoration when their last action stops.
 * @param indices Exact indices registered for the stopping track.
 */
void MorphBlend::Release(std::span<const std::size_t> indices) noexcept {
    for (std::size_t i = 0; i < (indices.empty() ? slots_.size() : indices.size()); ++i) {
        --slots_[indices.empty() ? i : indices[i]].users_;
    }
}

/**
 * @brief Blend scalar values using the total weight of each independently keyed control.
 * @param sample Values in track component order.
 * @param indices Optional destination mapping for a sparse track.
 * @param weight Positive contribution of the sampled action.
 * @param additive True to blend the sample as an offset over the absolute influence.
 */
void MorphBlend::Add(
    std::span<const float>       sample,
    std::span<const std::size_t> indices,
    double                       weight,
    bool                         additive) {
    for (std::size_t i = 0; i < sample.size(); ++i) {
        auto& slot = slots_[indices.empty() ? i : indices[i]];
        if (additive) {
            // A delta can be negative and does not consume the absolute blend's rest weight.
            slot.additive_ += double(sample[i]) * weight;
            continue;
        }
        const auto combined = slot.weight_ + weight;
        slot.value_         = slot.weight_ == 0
                                  ? sample[i]
                                  : std::lerp(slot.value_, sample[i], float(weight / combined));
        slot.weight_        = combined;
    }
}

/**
 * @brief Commit one set of raw controls so progressive channels resolve against the whole mix.
 * @param weights Morph state that may also hold application-controlled unkeyed weights.
 * @return Whether a playing action still owns any controls.
 */
bool MorphBlend::Commit(MorphWeights& weights) {
    const auto                                 current = weights.Values();
    std::array<float, MorphWeights::capacity_> result;
    std::ranges::copy(current, result.begin());
    bool bound = false;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        auto& slot = slots_[i];
        if (!slot.original_) {
            // A sparse animation must leave application-controlled channels alone.
            continue;
        }
        result[i] = slot.weight_ == 0 ? *slot.original_
                    : slot.weight_ < 1
                        ? std::lerp(slot.value_, *slot.original_, float(1 - slot.weight_))
                        : slot.value_;
        if (slot.additive_ != 0) {
            result[i] = static_cast<float>(double(result[i]) + slot.additive_);
        }
        if (slot.users_ == 0) {
            slot.original_.reset();
        } else {
            bound = true;
        }
    }
    const auto influences = std::span{result}.first(current.size());
    if (!std::ranges::equal(current, influences)) {
        weights.Set(influences);
    }
    return bound;
}

}  // namespace XOS::Nerion::Detail
