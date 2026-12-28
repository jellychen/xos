/**
 * @file distance-grid.cc
 * @brief Implements sparse distance lookup and non-destructive level-set composition.
 */

#include "distance-grid.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Computes the lower result for level sets.
 * @param line Line in model coordinates.
 * @param z Z component.
 * @return Lower.
 */
auto Lower(auto& line, int z) {
    return std::lower_bound(line.begin(), line.end(), z, [](const auto& sample, int height) {
        return sample.first < height;
    });
}
}

/**
 * @brief Accesses the element at the requested position.
 * @param p Sample or position in model space.
 * @return Value at the specified index.
 */
float DistanceGrid::At(const Lattice& p) const {
    const auto found = lines_.find(Column(p.x, p.y));
    if (found == lines_.end()) {
        return limit_;
    }
    const auto& line = found->second;
    const auto  next = Lower(line, p.z);
    if (next != line.end() && next->first == p.z) {
        return next->second;
    }

    /*
     * A closed surface bounds every negative run above and below. No samples
     * are allocated in the intervening interior or in unbounded exterior space.
     */
    auto runs = interior_.find(found->first);
    if (runs != interior_.end()) {
        for (const auto& [first, last] : runs->second) {
            if (p.z >= first && p.z <= last) {
                return -limit_;
            }
        }
    }

    return limit_;
}

/**
 * @brief Tests whether the requested sample is in the active range.
 * @param p Sample or position in model space.
 * @return True if the requested operation succeeds.
 */
bool DistanceGrid::Active(const Lattice& p) const {
    const auto found = lines_.find(Column(p.x, p.y));
    if (found == lines_.end()) {
        return false;
    }
    const auto next = Lower(found->second, p.z);
    return next != found->second.end() && next->first == p.z;
}

/**
 * @brief Adds the new entry at the specified position.
 * @param line Line in model coordinates.
 * @param z Z component.
 * @param value Value to store or compare.
 */
void DistanceGrid::Insert(Line& line, int z, float value) {
    if (line.empty() || z > line.back().first) {
        line.emplace_back(z, value);
        return;
    }
    const auto next = Lower(line, z);
    if (next->first == z) {
        next->second = std::min(value, next->second);
    } else {
        line.emplace(next, z, value);
    }
}

/**
 * @brief Updates the interior.
 */
void DistanceGrid::UpdateInterior() {
    interior_.clear();
    for (const auto& [key, line] : lines_) {
        int  start = 0, previous = 0;
        bool inside = false;
        for (const auto& [z, value] : line) {
            if (value < 0) {
                if (!inside) {
                    start = z;
                }
                previous = z;
                inside   = true;
            } else if (inside) {
                interior_[key].emplace_back(start, previous);
                inside = false;
            }
        }
        if (inside) {
            interior_[key].emplace_back(start, previous);
        }
    }
}

/**
 * @brief Removes leading and trailing whitespace in place.
 */
void DistanceGrid::Trim() {
    UpdateInterior();
    for (auto it = lines_.begin(); it != lines_.end();) {
        auto& line = it->second;
        std::erase_if(
            line, [&](const Sample& sample) { return std::abs(sample.second) >= limit_; });
        if (line.empty()) {
            it = lines_.erase(it);
        } else {
            ++it;
        }
    }
}

/**
 * @brief Refresh interior spans from the signed narrow band.
 */
void DistanceGrid::FloodFill() {
    /*
     * Column interiors are filled lazily by At. Rebuild their end points from
     * the current signed band after a filter has moved the zero crossing.
     */
    Trim();
}

/**
 * @brief Combines the two inputs into a single result.
 * @param a First operand.
 * @param b Second operand.
 * @param intersection Flag controlling intersection.
 * @param difference Flag controlling difference.
 */
void DistanceGrid::Combine(
    const DistanceGrid& a,
    const DistanceGrid& b,
    bool                intersection,
    bool                difference) {
    auto evaluate = [&](const Lattice& p, float) {
        const float left = a.At(p), right = b.At(p);
        const float value = difference     ? std::max(left, -right)
                            : intersection ? std::max(left, right)
                                           : std::min(left, right);
        if (std::abs(value) < limit_) {
            Insert(lines_[Column(p.x, p.y)], p.z, value);
        }
    };
    a.Visit(evaluate);
    b.Visit([&](const Lattice& p, float v) {
        if (!a.Active(p)) {
            evaluate(p, v);
        }
    });
    UpdateInterior();
}
}
