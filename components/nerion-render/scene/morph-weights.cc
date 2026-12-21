/**
 * @file morph-weights.cc
 * @brief Validates and edits an instance's morph weights.
 */

#include "morph-weights.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Start with zero influence for each target.
 * @param count Number of entries the operation must handle.
 */
MorphWeights::MorphWeights(std::size_t count) {
    if (count > capacity_) {
        throw std::length_error("Morph target count exceeds the supported limit");
    }
    values_.resize(count);
}

/**
 * @brief Validate progressive controls and allocate their resolved coefficients once.
 * @param count Number of geometry targets.
 * @param channels Non-overlapping channels in target order.
 */
MorphWeights::MorphWeights(std::size_t count, std::vector<MorphChannel>&& channels)
    : MorphWeights(count) {
    // Validate the ranges and endpoints before any channel can index the weight buffers.
    std::size_t end = 0;
    for (const auto& channel : channels) {
        const auto& keys = channel.thresholds_;
        if (keys.empty() || channel.first_target_ < end || channel.first_target_ > count ||
            keys.size() > count - channel.first_target_ ||
            std::ranges::any_of(keys, [](float key) { return !std::isfinite(key) || key == 0; }) ||
            std::adjacent_find(keys.begin(), keys.end(), std::greater_equal<float>{}) !=
                keys.end()) {
            throw std::invalid_argument("Invalid progressive morph channel");
        }
        end = channel.first_target_ + keys.size();
    }
    channels_ = std::move(channels);
    if (!channels_.empty()) {
        resolved_.resize(count);
    }
}

/**
 * @brief Set a single finite relative influence. Negative weights extrapolate.
 * @param index Zero-based index of the entry to update.
 * @param value Finite relative influence to set for the selected target.
 */
void MorphWeights::Set(std::size_t index, float value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("Morph weight must be finite");
    }
    auto& previous = values_.at(index);
    // Named model edits may encounter the same control in several material primitives.
    if (previous == value) {
        return;
    }
    previous = value;
    if (!channels_.empty()) {
        Resolve();
    }
}

/**
 * @brief Replace all weights atomically after validating the span.
 * @param values Replacement morph influences in target-index order.
 */
void MorphWeights::Set(std::span<const float> values) {
    if (values.size() != values_.size() ||
        std::ranges::any_of(values, [](float value) { return !std::isfinite(value); })) {
        throw std::invalid_argument("Expected one finite weight per morph target");
    }
    if (values.data() != values_.data()) {
        std::ranges::copy(values, values_.begin());
    }
    if (!channels_.empty()) {
        Resolve();
    }
}

/**
 * @brief Blend from the base mesh through the key shapes on the same side of zero.
 */
void MorphWeights::Resolve() noexcept {
    std::ranges::copy(values_, resolved_.begin());
    for (const auto& channel : channels_) {
        const auto   first   = channel.first_target_;
        const auto   keys    = std::span{channel.thresholds_};
        const auto   control = first + keys.size() - 1;
        const double value   = values_[control];
        resolved_[control]   = 0;
        if (value == 0) {
            continue;
        }

        // Travel away from zero until the current weight falls within the selected segment.
        const float* prior = nullptr;
        const float* next  = nullptr;
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const auto& key = keys[value > 0 ? i : keys.size() - 1 - i];
            if ((key > 0) != (value > 0)) {
                continue;
            }
            prior = next;
            next  = &key;
            if (std::abs(value) <= std::abs(key)) {
                break;
            }
        }
        if (!next) {
            continue;
        }

        // With no prior shape the implicit neutral pose supplies zero displacement.
        const double start = prior ? *prior : 0;
        const float  t     = static_cast<float>((value - start) / (*next - start));
        if (prior) {
            resolved_[first + static_cast<std::size_t>(prior - keys.data())] += 1.0f - t;
        }
        resolved_[first + static_cast<std::size_t>(next - keys.data())] += t;
    }
}

}  // namespace XOS::Nerion
