/**
 * @file ear-clipper.cc
 * @brief Preserves input indices while reducing a projected ring to triangles.
 */

#include "ear-clipper.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace XOS::TS::Detail {

/**
 * @brief Computes the turn result for polygon tessellation.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @return Computed double.
 */
double EarClipper::Turn(const Node& a, const Node& b, const Node& c) {
    return (b.x_ - a.x_) * (c.y_ - b.y_) - (b.y_ - a.y_) * (c.x_ - b.x_);
}

/**
 * @brief Removes the specified entry from the active collection.
 * @param index Zero-based element index.
 */
void EarClipper::Remove(unsigned index) {
    auto& node                   = nodes_[index];
    nodes_[node.previous_].next_ = node.next_;
    nodes_[node.next_].previous_ = node.previous_;
    node.active_                 = false;
}

/**
 * @brief Tests whether the ear clipper is ear.
 * @param index Zero-based element index.
 * @return True when the ear clipper is ear.
 */
bool EarClipper::IsEar(unsigned index) const {
    const auto& b = nodes_[index];
    const auto& a = nodes_[b.previous_];
    const auto& c = nodes_[b.next_];
    if (Turn(a, b, c) <= 0) {
        return false;
    }
    const double left = std::min({a.x_, b.x_, c.x_}), right = std::max({a.x_, b.x_, c.x_});
    const double low = std::min({a.y_, b.y_, c.y_}), high = std::max({a.y_, b.y_, c.y_});
    auto         blocks = [&](unsigned i) {
        const auto& p = nodes_[i];
        return p.active_ && p.y_ >= low && p.y_ <= high && p.x_ >= left && p.x_ <= right &&
               Turn(a, b, p) >= 0 && Turn(b, c, p) >= 0 && Turn(c, a, p) >= 0 &&
               Turn(nodes_[p.previous_], p, nodes_[p.next_]) <= 0;
    };
    if (order_.empty()) {
        for (auto i = c.next_; i != b.previous_; i = nodes_[i].next_) {
            if (blocks(i)) {
                return false;
            }
        }
    } else {
        auto it =
            std::lower_bound(order_.begin(), order_.end(), left, [&](unsigned id, double value) {
                return nodes_[id].x_ < value;
            });
        for (; it != order_.end() && nodes_[*it].x_ <= right; ++it) {
            if (*it != b.previous_ && *it != index && *it != b.next_ && blocks(*it)) {
                return false;
            }
        }
    }

    return true;
}

/**
 * @brief Reduces mesh complexity while preserving the active constraints.
 * @param start Initial position or index.
 * @param count Number of entries to process.
 * @return True if the requested operation succeeds.
 */
bool EarClipper::Simplify(unsigned& start, unsigned& count) {
    const auto original  = count;
    auto       i         = start;
    unsigned   unchanged = 0;
    while (count > 2 && unchanged < count) {
        const auto& p = nodes_[i];
        if (Turn(nodes_[p.previous_], p, nodes_[p.next_]) == 0) {
            Remove(i);
            start = i = p.previous_;
            --count;
            unchanged = 0;
        } else {
            i = p.next_;
            ++unchanged;
        }
    }

    return count < original;
}

/**
 * @brief Clips projected ears with an optional exact corner-count requirement.
 * @param preserveOrder Restore input winding and forbid corner simplification.
 */
void EarClipper::Run(bool preserveOrder) {
    unsigned count = static_cast<unsigned>(nodes_.size());
    double   area  = 0;
    for (unsigned i = 0, j = count - 1; i < count; j = i++) {
        const auto& a = nodes_[j];
        const auto& b = nodes_[i];
        area += (a.x_ - b.x_) * (a.y_ + b.y_);
    }
    if (!std::isfinite(area) || area == 0) {
        return;
    }

    for (unsigned i = 0, j = count - 1; i < count; j = i++) {
        const auto from = area > 0 ? j : i, to = area > 0 ? i : j;
        nodes_[from].next_   = to;
        nodes_[to].previous_ = from;
    }
    unsigned    cursor = area > 0 ? count - 1 : 0;
    const auto& first  = nodes_[nodes_[cursor].next_];
    if (first.x_ == nodes_[cursor].x_ && first.y_ == nodes_[cursor].y_) {
        if (preserveOrder) {
            return;
        }
        Remove(cursor);
        cursor = nodes_[cursor].next_;
        --count;
    }

    /*
     * A static coordinate index permits binary range scans on large outlines.
     * Removed nodes stay in the index and are excluded by their active flag.
     */
    order_.clear();
    if (count > 80) {
        order_.resize(nodes_.size());
        std::iota(order_.begin(), order_.end(), 0u);
        std::sort(order_.begin(), order_.end(), [&](unsigned a, unsigned b) {
            return nodes_[a].x_ < nodes_[b].x_;
        });
    }
    triangles_.reserve(3ull * (count - 2));
    unsigned attempts = 0;
    while (count > 2) {
        const auto& current = nodes_[cursor];
        if (IsEar(cursor)) {
            triangles_.insert(triangles_.end(), {current.previous_, cursor, current.next_});
            Remove(cursor);
            cursor = nodes_[current.next_].next_;
            --count;
            attempts = 0;
        } else {
            cursor = current.next_;
            if (++attempts == count) {
                if (preserveOrder || !Simplify(cursor, count)) {
                    triangles_.clear();
                    return;
                }
                attempts = 0;
            }
        }
    }

    /*
     * Near cancellation, the spatial normal and the projected signed area can
     * disagree. Preserve the directed boundary even on those contours.
     */
    if (preserveOrder && area < 0) {
        for (size_t i = 0; i < triangles_.size(); i += 3) {
            std::swap(triangles_[i + 1], triangles_[i + 2]);
        }
    }
}
}
