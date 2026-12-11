/**
 * @file gradient-runs.cc
 * @brief Projects rounded color transitions to scanlines for planar, radial and angular gradients.
 */

#include "../core/gradient.h"
#include "fill.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

namespace XOS::Picasso {
namespace Detail {

/**
 * @brief Immutable color intervals sorted by linear projection, squared radius, or ray slope.
 */
struct GradientRuns {
    /**
     * @brief Ascending device-x traversals. Radial rows have two sides and conic rows two
     * half-planes.
     */
    std::array<std::vector<std::pair<double, std::uint32_t>>, 2> halves_;

    /**
     * @brief Squared-radius cells for fractional centers. Constant cells hold premultiplied colors.
     * Marked cells hold the first possible boundary index plus one in a transparent-colored word.
     */
    std::vector<std::uint32_t> distance_;
};

}

/**
 * @brief Splits each stop interval at its four channels' half-integer rounding boundaries.
 */
void Gradient::PrepareColorRuns() {
    constexpr std::size_t kMaxCuts = 2048;
    constexpr double      kPi      = std::numbers::pi;
    constexpr double      kTurn    = 2 * kPi;
    if (stops_.empty() || stops_.size() > kMaxCuts || color_runs_) {
        return;
    }
    std::size_t capacity = stops_.size() + 2;
    for (std::size_t i = 1; i < stops_.size() && capacity <= kMaxCuts; ++i) {
        if (stops_[i - 1].offset_ != stops_[i].offset_) {
            for (unsigned shift = 0; shift < 32; shift += 8) {
                capacity += std::abs(
                    int((stops_[i].color_ >> shift) & 255) -
                    int((stops_[i - 1].color_ >> shift) & 255));
            }
        }
    }
    if (capacity > kMaxCuts) {
        return;
    }
    std::vector<double> cuts;
    cuts.reserve(capacity);
    /**
     * @brief Adds a color transition in the gradient's search coordinate.
     * @param position Normalized stop or half-integer channel crossing.
     */
    const auto cut = [&](double position) {
        cuts.push_back(
            kind_ == Kind::CONIC ? std::remainder(first_ + kTurn * position, kTurn) : position);
    };
    cut(0);
    cut(1);
    for (std::size_t i = 0; i < stops_.size(); ++i) {
        const auto& stop = stops_[i];
        cut(stop.offset_);
        if (!i || stop.offset_ == stops_[i - 1].offset_) {
            continue;
        }
        const auto& previous = stops_[i - 1];
        for (unsigned shift = 0; shift < 32; shift += 8) {
            const int a     = (previous.color_ >> shift) & 255;
            const int b     = (stop.color_ >> shift) & 255;
            const int count = std::abs(b - a);
            for (int step = 0; step < count; ++step) {
                cut(std::lerp(previous.offset_, stop.offset_, (step + 0.5) / count));
            }
        }
    }
    std::ranges::sort(cuts);
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    auto runs = std::make_shared<Detail::GradientRuns>();
    if (kind_ != Kind::CONIC) {
        const double dx = to_.x_ - from_.x_, dy = to_.y_ - from_.y_;
        const double scale = kind_ == Kind::LINEAR ? (dx * dx + dy * dy) / dx : second_;
        if (!std::isfinite(scale) || scale == 0) {
            return;
        }
        for (unsigned half = 0; half < (kind_ == Kind::RADIAL ? 2u : 1u); ++half) {
            const bool reverse = half || scale < 0;
            auto&      out     = runs->halves_[half];
            out.reserve(cuts.size() + 1);
            double      previous = reverse ? 1.0 : 0.0;
            std::size_t next     = 0;
            for (std::size_t j = 0; j < cuts.size(); ++j) {
                const double t      = reverse ? cuts[cuts.size() - 1 - j] : cuts[j];
                const double radius = t * scale;
                const double limit =
                    kind_ == Kind::RADIAL ? (half ? -radius * radius : radius * radius) : radius;
                const auto color = ColorAt(std::midpoint(previous, t), next);
                out.emplace_back(limit, color);
                previous = t;
            }
            out.emplace_back(
                std::numeric_limits<double>::infinity(), ColorAt(reverse ? 0 : 1, next));
        }
#if XOS_PICASSO_RADIAL_TABLE_KIB > 0
        if (kind_ == Kind::RADIAL && second_ >= 32.0 && cuts.size() >= 8 &&
            2 * from_.x_ != std::floor(2 * from_.x_)) {
            constexpr std::size_t kCells =
                XOS_PICASSO_RADIAL_TABLE_KIB * 1024 / sizeof(std::uint32_t);
            const double radius2 = second_ * second_;
            const double error   = 64 * std::numeric_limits<double>::epsilon() * radius2;
            auto&        lookup  = runs->distance_;
            const auto&  edges   = runs->halves_[0];
            std::size_t  first   = 0;
            lookup.resize(kCells);
            for (std::size_t i = 0; i < kCells; ++i) {
                const double low  = i * (radius2 / kCells) - error;
                const double high = (i + 1) * (radius2 / kCells) + error;
                while (edges[first].first < low) {
                    ++first;
                }
                lookup[i] = edges[first].first > high ? edges[first].second
                                                      : static_cast<std::uint32_t>(first + 1);
            }
        }
#endif
        color_runs_ = std::move(runs);
        return;
    }
    for (unsigned half = 0; half < 2; ++half) {
        auto&      out  = runs->halves_[half];
        const auto zero = std::lower_bound(cuts.begin(), cuts.end(), 0.0);
        out.reserve(static_cast<std::size_t>(half ? zero - cuts.begin() : cuts.end() - zero) + 1);
        double      previous = half ? -kPi : kPi;
        std::size_t next     = 0;
        /**
         * @brief Closes a constant-color angular interval with its next boundary ray.
         * @param angle Ending angle in radians.
         * @param slope Horizontal displacement per unit of absolute vertical distance.
         */
        const auto finish = [&](double angle, double slope) {
            const double middle = std::midpoint(previous, angle);
            out.emplace_back(slope, SamplePosition((middle - first_) / kTurn, next));
            previous = angle;
        };
        for (std::size_t j = 0; j < cuts.size(); ++j) {
            const double angle = half ? cuts[j] : cuts[cuts.size() - 1 - j];
            if ((half && angle > -kPi && angle < 0) || (!half && angle > 0 && angle < kPi)) {
                finish(angle, std::cos(angle) / std::abs(std::sin(angle)));
            }
        }
        finish(0, std::numeric_limits<double>::infinity());
        if (!std::is_sorted(out.begin(), out.end(), [](const auto& a, const auto& b) {
                return a.first < b.first;
            })) {
            return;
        }
    }
    color_runs_ = std::move(runs);
}

/**
 * @brief Intersects projected color intervals with one row and writes their premultiplied pixels.
 * @param first Device-space first pixel center.
 * @param pixels Destination span for this scanline.
 * @return False when the exact scalar evaluator should handle a near-axis or short row.
 */
bool Gradient::SampleColorRuns(Point first, std::span<std::uint32_t> pixels) const noexcept {
    const double dx    = first.x_ - from_.x_;
    const double dy    = first.y_ - from_.y_;
    const double width = static_cast<double>(pixels.size());
    if (pixels.size() < 8) {
        return false;
    }
    /*
     * All three parameterizations reduce to sorted crossings on a horizontal line.
     * Ambiguous centers are evaluated with the original formula, including at hard stops.
     */
    /**
     * @brief Writes one monotone portion of a row in increasing destination order.
     * @param half Prepared interval set.
     * @param i First destination index.
     * @param stop Exclusive last destination index.
     * @param firstKey Lower bound for the first center, including rounding uncertainty.
     * @param guard Horizontal uncertainty in pixels at a color transition.
     * @param project Recovers a pixel-space intersection from a stored boundary.
     */
    const auto write = [&](unsigned    half,
                           std::size_t i,
                           std::size_t stop,
                           double      firstKey,
                           double      guard,
                           const auto& project) {
        const auto& runs = color_runs_->halves_[half];
        auto        run =
            std::lower_bound(runs.begin(), runs.end(), firstKey, [](const auto& edge, double key) {
                return edge.first < key;
            });
        auto       cursor = static_cast<int>(i);
        const auto limit  = static_cast<int>(stop);
        while (cursor < limit) {
            const double crossing = project(run->first);
            if (crossing > static_cast<double>(stop - 1) + guard) {
                Detail::FillPixels(pixels.subspan(cursor, limit - cursor), run->second);
                break;
            }
            if (crossing + guard >= cursor) {
                const int  end   = static_cast<int>(std::ceil(crossing - guard));
                const auto color = run->second;
                if (end > cursor) {
                    if (end - cursor <= 8 && limit - cursor >= 8) {
                        /*
                         * The next run overwrites any trailing lanes within this
                         * destination span. Eight equal words fit two SIMD stores.
                         */
                        std::fill_n(pixels.data() + cursor, 8, color);
                    } else {
                        std::fill_n(pixels.data() + cursor, end - cursor, color);
                    }
                    cursor = end;
                }
                if (cursor < limit && cursor <= crossing + guard) {
                    pixels[cursor] = Sample({first.x_ + cursor, first.y_});
                    ++cursor;
                }
            }
            ++run;
        }
    };
    constexpr double kEpsilon = 64 * std::numeric_limits<double>::epsilon();
    const double     far      = std::max(std::abs(dx), std::abs(dx + width)) + 1;
    if (kind_ == Kind::LINEAR) {
        const double ax = to_.x_ - from_.x_, ay = to_.y_ - from_.y_;
        const double row  = dx + dy * (ay / ax);
        const double unit = (ax * ax + ay * ay) / ax;
        const double guard =
            kEpsilon * (1 + std::abs(first.x_) + far + std::abs(row) + std::abs(unit));
        if (!(guard < 0.25)) {
            return false;
        }
        write(0, 0, pixels.size(), row - guard, guard, [&](double edge) { return edge - row; });
        return true;
    }
    if (kind_ == Kind::RADIAL) {
        /*
         * Squared-distance error is largest at the horizontal tangent. Its square
         * root bounds the uncertainty in the recovered screen-space crossing there.
         */
        const double guard = std::sqrt(kEpsilon) * (1 + far + std::abs(dy) + second_);
        if (!(guard < 0.25)) {
            return false;
        }
        const double yy     = dy * dy;
        const auto   middle = static_cast<std::size_t>(std::ceil(std::clamp(-dx, 0.0, width)));
        if (!color_runs_->distance_.empty() && -2.0 * dx != std::floor(-2.0 * dx)) {
            const auto&  lookup  = color_runs_->distance_;
            const auto&  edges   = color_runs_->halves_[0];
            const double radius2 = second_ * second_;
            const double error   = 64 * std::numeric_limits<double>::epsilon() * radius2;
            const auto   pad     = edges.back().second;
            if (yy > radius2 + error) {
                Detail::FillPixels(pixels, pad);
                return true;
            }
            const double reach = std::sqrt(std::max(0.0, radius2 - yy)) + guard;
            const int    begin = static_cast<int>(std::clamp(std::ceil(-dx - reach), 0.0, width));
            const int end = static_cast<int>(std::clamp(std::floor(-dx + reach) + 1, 0.0, width));
            Detail::FillPixels(pixels.first(begin), pad);
            const unsigned last  = static_cast<unsigned>(lookup.size()) - 1;
            const double   scale = (last + 1) / radius2;
            for (int i = begin; i < end; ++i) {
                const double px    = (first.x_ + i) - from_.x_;
                const double value = px * px + yy;
                const auto   slot  = std::min(static_cast<unsigned>(value * scale), last);
                auto         color = lookup[slot];
                if (color && !(color >> 24)) {
                    auto index = static_cast<std::size_t>(color - 1);
                    while (edges[index].first < value - error) {
                        ++index;
                    }
                    color = edges[index].first <= value + error ? Sample({first.x_ + i, first.y_})
                                                                : edges[index].second;
                }
                pixels[i] = color;
            }
            Detail::FillPixels(pixels.subspan(end), pad);
            return true;
        }
        if (middle) {
            const double key = dx - guard;
            write(1, 0, middle, -(key * key + yy), guard, [&](double edge) {
                return edge >= -yy ? std::numeric_limits<double>::infinity()
                                   : -std::sqrt(-edge - yy) - dx;
            });
            if (std::abs(dx + static_cast<double>(middle - 1)) <= guard) {
                pixels[middle - 1] = Sample({first.x_ + static_cast<double>(middle - 1), first.y_});
            }
        }
        if (middle < pixels.size()) {
            /*
             * The center itself may lie precisely on a tangential color transition.
             */
            std::size_t  start  = middle;
            const double mirror = -2.0 * dx;
            if (middle && mirror == std::floor(mirror) && mirror < 2.0 * width) {
                /*
                 * Reflected pixel centers have exactly opposite half-integer horizontal
                 * displacement. Their squared radii and every output channel are identical.
                 */
                const auto axis = static_cast<std::size_t>(mirror);
                start           = axis - (middle - 1);
                if (start > middle) {
                    pixels[middle] = Sample({first.x_ + static_cast<double>(middle), first.y_});
                }
                const auto count = std::min(middle, pixels.size() - start);
                std::reverse_copy(
                    pixels.begin() + middle - count,
                    pixels.begin() + middle,
                    pixels.begin() + start);
                start += count;
            }
            if (start < pixels.size() && dx + start <= guard) {
                pixels[start] = Sample({first.x_ + static_cast<double>(start), first.y_});
                ++start;
            }
            if (start < pixels.size()) {
                const double key = dx + start - guard;
                write(0, start, pixels.size(), key * key + yy, guard, [&](double edge) {
                    return std::sqrt(std::max(0.0, edge - yy)) - dx;
                });
            }
        }
        return true;
    }
    const double height = std::abs(dy);
    if (height == 0) {
        return false;
    }
    /*
     * The derivative of the ray crossing with respect to its angle is abs(y) + x*x/abs(y).
     */
    const double guard =
        kEpsilon * (1 + std::abs(first.x_) + std::abs(from_.x_) + height + far * (far / height));
    if (!(guard < 0.25)) {
        return false;
    }
    write(dy < 0, 0, pixels.size(), (dx - guard) / height, guard, [&](double slope) {
        return slope * height - dx;
    });
    return true;
}
}
