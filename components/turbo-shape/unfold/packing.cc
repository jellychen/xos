/**
 * @file packing.cc
 * @brief Packs island bounds using MaxRects with best-long-side-fit placement.
 */

#include "chart.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Rect for UV parameterization.
 */
struct Rect {
    /**
     * @brief X coordinate, Y coordinate, Horizontal extent, Vertical extent.
     */
    int x_ = 0, y_ = 0, width_ = 0, height_ = 0;

    /**
     * @brief Computes the right child position in the heap.
     * @return Right.
     */
    [[nodiscard]] int Right() const noexcept {
        return x_ + width_;
    }

    /**
     * @brief Retrieves the bottom of the rect.
     * @return Bottom.
     */
    [[nodiscard]] int Bottom() const noexcept {
        return y_ + height_;
    }

    /**
     * @brief Tests membership in the current set or spatial domain.
     * @param b Second operand.
     * @return True if the specified element is present.
     */
    [[nodiscard]] bool Contains(const Rect& b) const noexcept {
        return x_ <= b.x_ && y_ <= b.y_ && Right() >= b.Right() && Bottom() >= b.Bottom();
    }
};

/**
 * @brief Splits all intersecting free rectangles and discards fully covered remnants.
 * @param free Current maximal free rectangles.
 * @param used Rectangle consumed by the next chart.
 */
void CarveSpace(std::vector<Rect>& free, const Rect& used) {
    std::vector<Rect> next;
    auto              insert = [&](Rect box) {
        for (const auto& existing : next) {
            if (existing.Contains(box)) {
                return;
            }
        }
        std::erase_if(next, [&](const auto& existing) { return box.Contains(existing); });
        next.push_back(box);
    };
    for (const auto& r : free) {
        if (r.x_ >= used.Right() || r.Right() <= used.x_ || r.y_ >= used.Bottom() ||
            r.Bottom() <= used.y_) {
            insert(r);
            continue;
        }
        if (used.y_ > r.y_) {
            insert({r.x_, r.y_, r.width_, used.y_ - r.y_});
        }
        if (used.Bottom() < r.Bottom()) {
            insert({r.x_, used.Bottom(), r.width_, r.Bottom() - used.Bottom()});
        }
        if (used.x_ > r.x_) {
            insert({r.x_, r.y_, used.x_ - r.x_, r.height_});
        }
        if (used.Right() < r.Right()) {
            insert({used.Right(), r.y_, r.Right() - used.Right(), r.height_});
        }
    }
    free.swap(next);
}
}

/**
 * @brief Performs the pack step for UV parameterization.
 * @param charts Charts.
 * @throws std::length_error UV bounds exceed packing range.
 */
void Pack(std::vector<Chart>& charts) {
    /*
     * Extent.
     */
    constexpr int kExtent = 100000000;

    /*
     * Scale.
     */
    constexpr float     kScale = 1000;
    std::vector<size_t> pending;
    std::vector<Rect>   sizes(charts.size());
    for (size_t i = 0; i < charts.size(); ++i) {
        auto& chart = charts[i];
        if (chart.fixed_) {
            continue;
        }
        const auto [low, high] = Extents(chart);
        const Texel span       = high - low;
        for (auto& p : chart.coordinates_) {
            p -= low;
        }
        if (charts.size() == 1) {
            if (span.maxCoeff() > 0) {
                for (auto& p : chart.coordinates_) {
                    p /= span.maxCoeff();
                }
            }

            return;
        }
        if (span.maxCoeff() * kScale > kExtent) {
            throw std::length_error("UV bounds exceed packing range");
        }
        sizes[i].width_  = std::max(1, static_cast<int>(span.x() * kScale));
        sizes[i].height_ = std::max(1, static_cast<int>(span.y() * kScale));
        pending.push_back(i);
    }
    std::vector<Rect> free{
        {0, 0, kExtent, kExtent}
    };
    int extent = 1;
    while (!pending.empty()) {
        std::pair<int, int> best{kExtent, kExtent};
        size_t              chosen = 0;
        Rect                placement;
        for (size_t pos = pending.size(); pos-- > 0;) {
            auto size = sizes[pending[pos]];
            for (auto space = free.rbegin(); space != free.rend(); ++space) {
                for (int rotation = 0; rotation < 2; ++rotation) {
                    const int dx = space->width_ - size.width_, dy = space->height_ - size.height_;
                    std::pair score{std::max(dx, dy), std::min(dx, dy)};
                    if (dx >= 0 && dy >= 0 && score < best) {
                        chosen    = pos;
                        best      = score;
                        placement = {space->x_, space->y_, size.width_, size.height_};
                    }
                    std::swap(size.width_, size.height_);
                }
            }
        }
        if (!placement.width_) {
            throw std::length_error("No space for UV chart");
        }
        const auto id = pending[chosen];
        pending.erase(pending.begin() + chosen);
        CarveSpace(free, placement);
        sizes[id].x_ = placement.x_;
        sizes[id].y_ = placement.y_;
        extent       = std::max({extent, sizes[id].Right(), sizes[id].Bottom()});
    }

    for (size_t i = 0; i < charts.size(); ++i) {
        if (charts[i].fixed_) {
            continue;
        }
        const Texel offset(sizes[i].x_, sizes[i].y_);
        for (auto& p : charts[i].coordinates_) {
            p.x() = std::fma(p.x(), kScale, offset.x()) / extent;
            p.y() = std::fma(p.y(), kScale, offset.y()) / extent;
        }
    }
}
}
