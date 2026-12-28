/**
 * @file dxf-polyline.cc
 * @brief Packs continuous DXF runs without joining disconnected geometry.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#include "dxf-conversion.h"

#include "solid/curve/drawing-angle.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid::Detail {

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace {
using Point = glm::dvec2;

/**
 * @brief Maximum aggregate departure and terminal vertices per export.
 */
constexpr std::size_t kLimit = 200000;

/**
 * @brief Holds one unfinished chain and all previously completed entities.
 */
struct Runs {
    /**
     * @brief Completed entities and uncommitted departures.
     */
    std::vector<DxfShape>  shapes_;
    std::vector<DxfVertex> vertices_;

    /**
     * @brief Current endpoint and collapsed leading run for seam closure.
     */
    std::optional<Point>      end_;
    std::optional<PlanarLine> lead_;

    /**
     * @brief Total vertex consumption and start of the trailing zero-length edges.
     */
    std::size_t count_ = 0, suffix_ = 0;

    /**
     * @brief Pending suffix relocation and whole-path continuity.
     */
    bool dirty_ = false, continuous_ = true;

    /**
     * @brief Applies a collapsed point translation only once per group of zero edges.
     */
    void Materialize() {
        if (dirty_) {
            for (std::size_t i = suffix_; i < vertices_.size(); ++i) {
                vertices_[i].point_ = *end_;
            }
            dirty_ = false;
        }
    }

    /**
     * @brief Retains the original source seam through a leading collapsed run.
     * @param a Original start.
     * @param b Original end.
     */
    void Extend(Point a, Point b) {
        if (!lead_) {
            lead_ = PlanarLine{a, b};
        } else if (lead_->back() == a) {
            lead_->back() = b;
        } else {
            continuous_ = false;
            lead_.reset();
        }
    }

    /**
     * @brief Advances over a source piece indistinguishable from a single written point.
     * @param a Source start.
     * @param b Source end.
     */
    void Skip(Point a, Point b) {
        if (end_ && *end_ == a) {
            const bool shifted = suffix_ < vertices_.size();
            dirty_ |= shifted;
            end_ = b;
            if (shifted && suffix_ == 0 && continuous_ && shapes_.empty()) {
                Extend(a, b);
            }
        } else if (!end_ && continuous_ && shapes_.empty()) {
            Extend(a, b);
        } else {
            continuous_ = false;
        }
    }

    /**
     * @brief Ends a chain without duplicating its first point at a closed seam.
     * @param close True for a proven closed loop.
     * @return False if the terminal vertex would exceed the budget.
     */
    bool Flush(bool close) {
        if (!end_) {
            return true;
        }
        Materialize();
        if (!close) {
            if (count_ == kLimit) {
                return false;
            }
            vertices_.push_back({*end_, 0.});
            ++count_;
        }
        shapes_.emplace_back(DxfPolyline{std::exchange(vertices_, {}), close});
        end_.reset();
        suffix_ = 0;
        return true;
    }

    /**
     * @brief Adds a continuous edge or starts a new run after a gap.
     * @param a Departure point.
     * @param b Arrival point.
     * @param bulge Signed bulge.
     * @return False if the path budget would be exceeded.
     */
    bool Append(Point a, Point b, double bulge) {
        if (end_ && *end_ != a) {
            if (!Flush(false)) {
                return false;
            }
            continuous_ = false;
        } else if (!end_ && lead_ && lead_->back() != a) {
            continuous_ = false;
        }
        if (count_ == kLimit) {
            return false;
        }
        const bool straight = a == b && bulge == 0.;
        if (!straight) {
            Materialize();
        }
        vertices_.push_back({a, bulge});
        ++count_;
        end_ = b;
        if (!straight) {
            suffix_ = vertices_.size();
        }
        return true;
    }

    /**
     * @brief Tests exact source closure and distinct written seam endpoints.
     * @param encode Optional coordinate encoder.
     * @return True when a closed flag is safe.
     */
    bool Closes(DxfEncoding encode) const {
        if (!continuous_ || vertices_.size() < 2) {
            return false;
        }
        const auto first = vertices_.front().point_;
        if (first != end_ && !(lead_ && lead_->back() == first && lead_->front() == end_)) {
            return false;
        }
        const auto a = DxfEncoded(first, encode), b = DxfEncoded(vertices_.back().point_, encode);
        return a && b && a != b;
    }
};

/**
 * @brief Checks all controls for collapse at writer precision.
 * @param points Noncircular controls.
 * @param encode Optional length encoder.
 * @return True for a nonconstant source with a single encoded point.
 */
bool Collapses(std::span<const Point> points, DxfEncoding encode) {
    if (!encode || points.empty()) {
        return false;
    }
    const auto first = DxfEncoded(points.front(), encode);
    return first && std::ranges::any_of(points, [&](Point p) { return p != points.front(); }) &&
           std::ranges::all_of(points, [&](Point p) { return DxfEncoded(p, encode) == first; });
}

/**
 * @brief Attempts to pack an arc as one or two bulges, without publishing a half arc.
 * @param runs Destination run.
 * @param arc Source support.
 * @param options Encoding policy.
 * @return Success, budget failure, or no value if a standalone arc is needed.
 */
std::optional<bool> Pack(Runs& runs, const CircularArc& arc, const DxfOptions& options) {
    constexpr auto kPi   = std::numbers::pi;
    const bool     split = std::abs(arc.sweep_) > kPi;
    const double   sweep = split ? .5 * arc.sweep_ : arc.sweep_;
    const double   w =
        std::abs(sweep) == kPi ? std::copysign(1., sweep) : DrawingTangent(.25 * sweep);
    const double mid = arc.start_ + sweep, end = arc.start_ + arc.sweep_;
    if (std::abs(arc.sweep_) >= 2. * kPi || (split && (mid == arc.start_ || mid == end))) {
        return {};
    }
    const auto at = [&](double t) { return arc.center_ + DrawingDirection(t) * arc.radius_; };
    const auto a = at(arc.start_), b = at(end), m = split ? at(mid) : b;
    if (!CanPackDxf(a, m, w, arc) || (split && !CanPackDxf(m, b, w, arc))) {
        return {};
    }
    const auto encoded = options.scalar_ ? options.scalar_(w) : std::optional(w);
    const auto x = DxfEncoded(a, options.length_), y = DxfEncoded(m, options.length_),
               z = split ? DxfEncoded(b, options.length_) : y;
    if (!encoded || !std::isfinite(*encoded) || !*encoded || !x || !y || !z || x == y ||
        (split && y == z)) {
        return {};
    }
    return runs.Append(a, m, w) && (!split || runs.Append(m, b, w));
}
}

/**
 * @brief Groups continuous line and arc runs after admission and whole-curve recognition.
 * @param path Admitted segments.
 * @param closed Allows closing a single continuous run.
 * @param options Writer precision checks.
 * @return Owned records or the original failure.
 */
DxfResult<std::vector<DxfShape>>
DxfRuns(std::span<const SketchSegment> path, bool closed, const DxfOptions& options) {
    Runs       runs;
    const auto exhausted = []() { return DxfRefusal{{}, "polyline vertex budget exceeded"}; };
    for (std::size_t index = 0; index < path.size(); ++index) {
        const auto& piece = path[index];
        if (const auto* arc = std::get_if<CircularArc>(&piece)) {
            if (const auto packed = Pack(runs, *arc, options)) {
                if (!*packed) {
                    return exhausted();
                }
                continue;
            }
        } else {
            std::array<Point, 3> buffer;
            const auto           points = DxfControls(piece, buffer);
            if (Collapses(points, options.length_)) {
                runs.Skip(points.front(), points.back());
                continue;
            }
        }
        auto result = DxfPath::ExactPiece(piece, index, path.size(), options);
        if (auto* failure = std::get_if<DxfRefusal>(&result)) {
            return std::move(*failure);
        }
        auto& shape = std::get<DxfShape>(result);
        if (const auto* line = std::get_if<PlanarLine>(&shape)) {
            if (!runs.Append(line->front(), line->back(), 0.)) {
                return exhausted();
            }
        } else {
            if (!runs.Flush(false)) {
                return exhausted();
            }
            runs.continuous_ = false;
            runs.shapes_.emplace_back(std::move(shape));
        }
    }
    runs.Materialize();
    if (!runs.Flush(closed && runs.Closes(options.length_))) {
        return exhausted();
    }
    return std::move(runs.shapes_);
}

}
