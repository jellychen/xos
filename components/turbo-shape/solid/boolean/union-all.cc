/**
 * @file union-all.cc
 * @brief Groups separated shells and reduces overlapping solids in spatial order.
 * @details C++20 adaptation of SolidCore boolean/api_brep.rs. See solid/NOTICE.
 */

#include "boolean.h"

#include "solid/curve/plane-section.h"
#include "solid/execution.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <numeric>
#include <glm/common.hpp>

namespace XOS::TS::Solid {

namespace {

using Point = glm::dvec3;
using Box3  = std::pair<Point, Point>;

/**
 * @brief An intermediate union of mutually separated connected components.
 */
struct Item {
    /**
     * @brief Smallest original operand ordinal in this subtree.
     */
    std::size_t index_;

    /**
     * @brief Conservative hull enlarged by the intersection tolerance.
     */
    std::optional<Box3> bounds_;

    /**
     * @brief Nonempty collection of immutable closed solids.
     */
    std::vector<Body> parts_;

    /**
     * @brief Spatial sort key computed once per reduction.
     */
    std::uint64_t key_ = 0;
};

using Level = std::vector<Item>;

/**
 * @brief Enlarges the support bounds before certifying separation.
 * @param body One connected component.
 * @return Padded box or no value when unavailable.
 */
std::optional<Box3> Envelope(const Body& body) {
    auto box = body.Bounds();
    if (box) {
        box->first -= 2. * ZoneTolerance();
        box->second += 2. * ZoneTolerance();
    }
    return box;
}

/**
 * @brief Tests strict separation on any world axis.
 * @param a First padded box.
 * @param b Second padded box.
 * @return True only with a separating interval.
 */
bool Apart(const Box3& a, const Box3& b) noexcept {
    return glm::any(glm::lessThan(a.second, b.first)) || glm::any(glm::lessThan(b.second, a.first));
}

/**
 * @brief Expands a hull while propagating unavailable bounds.
 * @param box Mutable extent.
 * @param other Additional extent.
 */
void Extend(std::optional<Box3>& box, const std::optional<Box3>& other) {
    if (box && other) {
        box->first  = glm::min(box->first, other->first);
        box->second = glm::max(box->second, other->second);
    } else {
        box.reset();
    }
}

/**
 * @brief Visits each possible contact once, stopping at the right end of the X interval.
 * @param items Current operands.
 * @param visit Callback taking the two source positions.
 * @return False when a stop interrupts the sweep.
 */
template <class Visitor>
bool Overlaps(const Level& items, Visitor visit) {
    std::vector<std::size_t> order;
    order.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i % 256 == 0 && WorkScope::Cancelled()) {
            return false;
        }
        if (items[i].bounds_) {
            order.push_back(i);
        } else {
            for (std::size_t j = 0; j < items.size(); ++j) {
                if (j < i || (j > i && items[j].bounds_)) {
                    visit(i, j);
                }
            }
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) {
        return items[a].bounds_->first.x < items[b].bounds_->first.x;
    });
    for (std::size_t p = 0; p < order.size(); ++p) {
        if (p % 64 == 0 && WorkScope::Cancelled()) {
            return false;
        }
        const auto  i = order[p];
        const auto& a = *items[i].bounds_;
        for (auto q = p + 1; q < order.size(); ++q) {
            const auto  j = order[q];
            const auto& b = *items[j].bounds_;
            if (b.first.x > a.second.x) {
                break;
            }
            if (!Apart(a, b)) {
                visit(i, j);
            }
        }
    }
    return true;
}

/**
 * @brief Partitions the overlap graph in order of the first input in each component.
 * @param items Owned input nodes.
 * @return Components preserving input order within each group.
 */
std::vector<Level> Partition(Level items) {
    std::vector<Level> groups;
    if (items.size() < 2 || std::ranges::any_of(items, [](const auto& i) { return !i.bounds_; })) {
        groups.push_back(std::move(items));
        return groups;
    }
    std::vector<std::size_t> links(items.size());
    std::iota(links.begin(), links.end(), std::size_t{0});
    const auto root = [&](std::size_t i) {
        while (i != links[i]) {
            links[i] = links[links[i]];
            i        = links[i];
        }
        return i;
    };
    if (!Overlaps(items, [&](auto i, auto j) {
            const auto a = root(i), b = root(j);
            links[std::max(a, b)] = std::min(a, b);
        })) {
        return {};
    }
    std::vector<std::size_t> slots(items.size(), items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        auto& slot = slots[root(i)];
        if (slot == items.size()) {
            slot = groups.size();
            groups.emplace_back();
        }
        groups[slot].push_back(std::move(items[i]));
    }
    return groups;
}

/**
 * @brief Interleaves a box center's three normalized 21-bit coordinates.
 * @param box Padded bounds of a single node.
 * @param total Padded bounds of the level.
 * @return Morton key with the x coordinate in the least significant lane.
 */
std::uint64_t Morton(const Box3& box, const Box3& total) noexcept {
    const auto    mid = (box.first + box.second) * .5;
    std::uint64_t key = 0;
    for (unsigned axis = 0; axis < 3; ++axis) {
        const auto span = total.second[axis] - total.first[axis];
        if (!(span > 0. && std::isfinite(span))) {
            continue;
        }
        const double t = (mid[axis] - total.first[axis]) / span;
        if (!(t > 0.)) {
            continue;
        }
        auto v = static_cast<std::uint64_t>(std::min(t, 1.) * 2097151.);
        v      = (v | (v << 32)) & 0x001f00000000ffffULL;
        v      = (v | (v << 16)) & 0x001f0000ff0000ffULL;
        v      = (v | (v << 8)) & 0x100f00f00f00f00fULL;
        v      = (v | (v << 4)) & 0x10c30c30c30c30c3ULL;
        v      = (v | (v << 2)) & 0x1249249249249249ULL;
        key |= v << axis;
    }
    return key;
}

/**
 * @brief Orders a large reduction level, breaking equal spatial keys by source id.
 * @param level Nodes to permute.
 */
void Order(Level& level) {
    std::optional<Box3> extent;
    for (const auto& item : level) {
        if (item.bounds_) {
            if (extent) {
                Extend(extent, item.bounds_);
            } else {
                extent = item.bounds_;
            }
        }
    }
    for (auto& item : level) {
        item.key_ = item.bounds_ ? Morton(*item.bounds_, *extent)
                                 : std::numeric_limits<std::uint64_t>::max();
    }
    std::ranges::sort(level, [](const Item& a, const Item& b) {
        return a.key_ == b.key_ ? a.index_ < b.index_ : a.key_ < b.key_;
    });
}

/**
 * @brief Concatenates previously separated subtrees without recomputing their shells.
 * @param groups Nonempty component results.
 * @return Combined item carrying the earliest source id.
 */
Item Join(Level groups) {
    std::size_t count = 0;
    for (const auto& item : groups) {
        count += item.parts_.size();
    }
    auto result = std::move(groups.front());
    result.parts_.reserve(count);
    for (std::size_t i = 1; i < groups.size(); ++i) {
        auto& next = groups[i];
        Extend(result.bounds_, next.bounds_);
        result.index_ = std::min(result.index_, next.index_);
        std::ranges::move(next.parts_, std::back_inserter(result.parts_));
    }
    return result;
}

/**
 * @brief Unites two subtrees whose members are disjoint within each operand.
 * @param a Left component list.
 * @param b Right component list.
 * @return Combined parts or no value if a contact cannot be resolved.
 */
std::optional<Item> Merge(Item a, Item b) {
    const bool disjoint = a.bounds_ && b.bounds_ && Apart(*a.bounds_, *b.bounds_);
    Extend(a.bounds_, b.bounds_);
    a.index_ = std::min(a.index_, b.index_);
    if (disjoint) {
        a.parts_.reserve(a.parts_.size() + b.parts_.size());
        std::ranges::move(b.parts_, std::back_inserter(a.parts_));
        return a;
    }

    /*
     * One solid from the right can bridge several left components.
     * Each consumed shell contributes exactly once. Two components
     * returned by the regularized union remain independent.
     */
    for (auto& next : b.parts_) {
        std::size_t kept = 0;
        for (std::size_t j = 0; j < a.parts_.size(); ++j) {
            auto& current = a.parts_[j];
            auto  parts   = Boolean(current, next, BoolOp::UNION);
            if (!parts || parts->empty() || parts->size() > 2) {
                return {};
            }
            if (parts->size() == 1) {
                next = std::move(parts->front());
            } else {
                if (kept != j) {
                    a.parts_[kept] = std::move(current);
                }
                ++kept;
            }
        }
        a.parts_.resize(kept);
        a.parts_.push_back(std::move(next));
    }
    return a;
}

/**
 * @brief Reduces independent pairs with the same indexed slots on both execution backends.
 * @param level One connected overlap component.
 * @return Completed subtree or no value after any unsuccessful pair.
 */
std::optional<Item> Pairwise(Level level) {
    if (level.size() >= 5) {
        Order(level);
    }
    while (level.size() > 1) {
        const auto pairs = level.size() / 2;
        Level      next((level.size() + 1) / 2);
        Detail::ForRows(pairs, 1, [&](std::size_t first, std::size_t last) {
            for (std::size_t i = first; i < last; ++i) {
                if (WorkScope::Cancelled()) {
                    return;
                }
                auto merged = Merge(std::move(level[2 * i]), std::move(level[2 * i + 1]));
                if (!merged) {
                    return;
                }
                next[i] = std::move(*merged);
            }
        });
        if (level.size() % 2) {
            next.back() = std::move(level.back());
        }
        if (std::ranges::any_of(next, [](const auto& item) { return item.parts_.empty(); })) {
            return {};
        }
        std::ranges::sort(next, {}, &Item::index_);
        level = std::move(next);
    }
    return std::move(level.front());
}

/**
 * @brief Reduces disconnected low-degree groups before applying their shared hub solids.
 * @param items Connected overlap component.
 * @param depth Number of recursive hub partitions.
 * @return Reduced subtree or no value on failure.
 */
std::optional<Item> Reduce(Level items, unsigned depth) {
    if (depth >= 16 || items.size() < 5) {
        return Pairwise(std::move(items));
    }
    const auto               limit = std::max<std::size_t>(4, items.size() / 2);
    std::vector<std::size_t> degree(items.size());
    if (!Overlaps(items, [&](auto i, auto j) {
            degree[i] += degree[i] < limit;
            degree[j] += degree[j] < limit;
        })) {
        return {};
    }
    const auto count = std::size_t(std::ranges::count(degree, limit));
    if (!count || count == items.size()) {
        return Pairwise(std::move(items));
    }

    Level central, others;
    central.reserve(count + 1);
    others.reserve(items.size() - count);
    for (std::size_t i = 0; i < items.size(); ++i) {
        (degree[i] == limit ? central : others).push_back(std::move(items[i]));
    }
    auto groups = Partition(std::move(others));
    if (groups.empty()) {
        return {};
    }
    if (groups.size() == 1) {
        std::ranges::move(groups.front(), std::back_inserter(central));
    } else {
        Level separate;
        separate.reserve(groups.size());
        for (auto& group : groups) {
            auto part = Reduce(std::move(group), depth + 1);
            if (!part) {
                return {};
            }
            separate.push_back(std::move(*part));
        }
        central.push_back(Join(std::move(separate)));
    }
    return Pairwise(std::move(central));
}

}

/**
 * @brief Reduces a nonempty family of closed solids in deterministic spatial order.
 * @param bodies Immutable operands in source order.
 * @return One checked body per component or no value on an invalid or unresolved union.
 */
std::optional<std::vector<Body>> UnionAll(std::span<const Body> bodies) {
    if (bodies.empty() || WorkScope::Cancelled()) {
        return {};
    }
    Level items;
    items.reserve(bodies.size());
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (!bodies[i]) {
            return {};
        }
        items.push_back({i, Envelope(bodies[i]), {bodies[i]}});
    }
    auto groups = Partition(std::move(items));
    if (groups.empty()) {
        return {};
    }
    Level complete(groups.size());
    Detail::ForRows(groups.size(), 8, [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            if (WorkScope::Cancelled()) {
                return;
            }
            auto merged = Reduce(std::move(groups[i]), 0);
            if (!merged) {
                return;
            }
            complete[i] = std::move(*merged);
        }
    });
    if (std::ranges::any_of(complete, [](const auto& item) { return item.parts_.empty(); })) {
        return {};
    }
    auto result = Join(std::move(complete));
    for (const auto& body : result.parts_) {
        if (!body.Check()) {
            return {};
        }
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    return std::move(result.parts_);
}

}
