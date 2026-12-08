/**
 * @file sampling.cc
 * @brief Implements weighted replacement and sparse non-replacement sampling.
 */

#include "generator.h"
#include "../numerics/checked-math.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace XOS::Common::Random {

/**
 * @brief Choose indices with replacement using a validated cumulative weight table.
 * @param populationSize Number of candidate items.
 * @param count Number of samples requested.
 * @param weights Relative or cumulative values.
 * @param cumulative Whether the supplied weights are already accumulated.
 * @return Ordered indices or an invalid-weight error.
 */
SampleResult<std::vector<std::size_t>> Generator::Choices(
    std::size_t             populationSize,
    std::size_t             count,
    std::span<const double> weights,
    bool                    cumulative) {
    using Return = SampleResult<std::vector<std::size_t>>;
    if ((!populationSize && count) || (!weights.empty() && weights.size() != populationSize)) {
        return Return::Failure(std::errc::invalid_argument);
    }
    std::vector<double> totals;
    if (!weights.empty()) {
        double previous = 0;
        if (!cumulative) {
            totals.reserve(weights.size());
        }
        for (const auto weight : weights) {
            if (!std::isfinite(weight) || weight < (cumulative ? previous : 0)) {
                return Return::Failure(std::errc::invalid_argument);
            }
            previous = cumulative ? weight : previous + weight;
            if (!cumulative) {
                totals.push_back(previous);
            }
        }
        if (!std::isfinite(previous) || previous == 0) {
            return Return::Failure(std::errc::invalid_argument);
        }
        if (!cumulative) {
            weights = totals;
        }
    }
    std::vector<std::size_t> result;
    // Invalid weights were already rejected. An empty sample does not consume the generator.
    if (count == 0) {
        return Return::Success(std::move(result));
    }
    result.reserve(count);
    if (weights.empty()) {
        const auto edge  = static_cast<double>(populationSize);
        const auto upper = std::nextafter(edge, 0.0);
        while (count--) {
            const auto point = std::min(Random() * edge, upper);
            result.push_back(static_cast<std::size_t>(point));
        }
        return Return::Success(std::move(result));
    }
    // The rounding bound depends only on the cumulative weights, not on the draw.
    const auto total = weights.back();
    const auto upper = std::nextafter(total, 0.0);
    while (count--) {
        const auto point    = std::min(Random() * total, upper);
        const auto selected = std::upper_bound(weights.begin(), weights.end(), point);
        result.push_back(static_cast<std::size_t>(selected - weights.begin()));
    }
    return Return::Success(std::move(result));
}

/**
 * @brief Sample a virtual population, storing only selected positions or substitutions.
 * @param populationSize Number of candidate entries.
 * @param count Number of samples required.
 * @param counts Optional count for each entry in the population.
 * @return Ordered indices or an invalid sample specification.
 */
SampleResult<std::vector<std::size_t>> Generator::Sample(
    std::size_t                  populationSize,
    std::size_t                  count,
    std::span<const std::size_t> counts) {
    using Return = SampleResult<std::vector<std::size_t>>;
    if (!counts.empty()) {
        if (counts.size() != populationSize) {
            return Return::Failure(std::errc::invalid_argument);
        }
        std::vector<std::size_t> cumulative;
        cumulative.reserve(counts.size());
        std::size_t total = 0;
        for (const auto copies : counts) {
            const auto next = CheckedAdd(total, copies);
            if (!next) {
                return Return::Failure(std::errc::value_too_large);
            }
            total = *next;
            cumulative.push_back(total);
        }
        auto chosen = Sample(total, count);
        if (chosen) {
            for (auto& index : chosen.GetValue()) {
                index = static_cast<std::size_t>(
                    std::upper_bound(cumulative.begin(), cumulative.end(), index) -
                    cumulative.begin());
            }
        }
        return chosen;
    }
    if (count > populationSize) {
        return Return::Failure(std::errc::invalid_argument);
    }
    std::vector<std::size_t> result;
    result.reserve(count);
    // Small samples of large ranges rarely collide, so a set avoids loading a pool.
    std::size_t poolThreshold = 21;
    if (count > 5) {
        const auto  goal  = count > (std::numeric_limits<std::size_t>::max() / 3)
                                ? std::numeric_limits<std::size_t>::max()
                                : count * 3;
        std::size_t power = 1;
        while (power < goal && power <= (std::numeric_limits<std::size_t>::max() / 4)) {
            power *= 4;
        }
        poolThreshold =
            CheckedAdd(poolThreshold, power).value_or(std::numeric_limits<std::size_t>::max());
    }
    if (populationSize > poolThreshold) {
        std::unordered_set<std::size_t> chosen;
        chosen.reserve(count);
        while (result.size() < count) {
            const auto index = static_cast<std::size_t>(Below(populationSize));
            if (chosen.insert(index).second) {
                result.push_back(index);
            }
        }
    } else {
        // Move the last unselected position into each selected slot without materializing
        // the whole population.
        std::unordered_map<std::size_t, std::size_t> moved;
        moved.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            const auto tail     = populationSize - index - 1;
            const auto slot     = static_cast<std::size_t>(Below(tail + 1));
            const auto selected = moved.find(slot);
            result.push_back(selected == moved.end() ? slot : selected->second);
            const auto replacement = moved.find(tail);
            const auto value       = replacement == moved.end() ? tail : replacement->second;
            moved[slot]            = value;
            moved.erase(tail);
        }
    }
    return Return::Success(std::move(result));
}

}  // namespace XOS::Common::Random
