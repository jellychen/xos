/**
 * @file loft-section.cc
 * @brief Validates station loops and preserves landmark order through winding changes.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "loft-section.h"
#include "profile.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Rephases a complete circle only when the preceding loop is also a circle.
 * @param curve Candidate section curve.
 * @param previous Earlier station with normalized winding.
 * @param loop Index of the corresponding loop.
 * @param epsilon Resolution of the new section.
 * @return Rephased circle, or no value to retain the original parameterization.
 */
std::optional<Curve>
Rephase(const Curve& curve, const LoftSection& previous, unsigned loop, double epsilon) {
    const auto& offsets = previous.cap_.offsets_;
    if (loop + 1 >= offsets.size() || !curve.IsClosed()) {
        return {};
    }
    PlaneForm    frame;
    const double radius = CircularFrame(curve, frame);
    if (!(radius > epsilon)) {
        return {};
    }
    const auto normal = glm::cross(frame.du_, frame.dv_);
    const auto begin = offsets[loop], end = offsets[loop + 1];
    PlaneForm  prior;
    const auto r = CircularFrame(previous.curves_[begin], prior);
    if (!(r > 0.) || glm::length(glm::cross(normal, glm::cross(prior.du_, prior.dv_))) > 1.e-12) {
        return {};
    }
    for (auto i = begin + 1; i < end; ++i) {
        PlaneForm part;
        if (std::abs(CircularFrame(previous.curves_[i], part) - r) > 1.e-11 * r ||
            glm::distance(part.origin_, prior.origin_) > 1.e-11 * r) {
            return {};
        }
    }
    return Curve::Arc(frame.origin_, radius * prior.du_, normal, 2. * std::numbers::pi);
}
}

/**
 * @brief Validates the region before converting directed edges to spatial lines.
 * @param region Borrowed polygonal sketch.
 * @param lines Empty destination receiving checked lines in loop order.
 * @return False for invalid boundaries or frames.
 */
bool SketchLines(const Region& region, std::vector<Curve>& lines) {
    Section cap;
    if (PrepareLoops(region.outer_, region.holes_, region.frame_, cap) != BodyStatus::SUCCESS) {
        return false;
    }
    const auto point = [&](unsigned i) {
        const auto p = cap.points_[i];
        return cap.frame_.origin_ + p.x * cap.frame_.du_ + p.y * cap.frame_.dv_;
    };
    lines.reserve(cap.points_.size());
    for (unsigned i = 0; i < cap.points_.size(); ++i) {
        auto line = Curve::LineChecked(point(i), point(cap.next_[i]));
        if (!line) {
            return false;
        }
        lines.push_back(std::move(*line));
    }
    return true;
}

/**
 * @brief Estimates a plane-facing direction independently of the first seam.
 * @param curves Ordered section curves.
 * @return Mean of their Cartesian control points, or no value on invalid input.
 */
std::optional<Point> SectionCenter(std::span<const Curve> curves) {
    if (curves.empty() || curves.size() > 4096) {
        return {};
    }
    Point       center{};
    std::size_t count = 0;
    for (const auto& curve : curves) {
        count += curve.Controls().size();
        if (count > 16384 || curve.Controls().size() < 2) {
            return {};
        }
        for (const auto p : curve.Controls()) {
            if (!(p.w > 0.)) {
                return {};
            }
            center += Point(p) / p.w;
        }
    }
    if (!std::isfinite(glm::length(center))) {
        return {};
    }
    return center / double(count);
}

/**
 * @brief Orients and validates the loop structure of a placed station.
 * @param input Borrowed planar section.
 * @param travel Approximate direction of progression.
 * @param previous Prior station for alignment, null to preserve given circle starts.
 * @param output Empty station receiving owned spans.
 * @return True for ordered non-intersecting chord loops.
 */
bool PrepareLoft(
    std::span<const Curve> input,
    Point                  travel,
    const LoftSection*     previous,
    LoftSection&           output) {
    Region region;
    auto&  frame = region.frame_;
    double epsilon;
    if (!Placement(input, glm::normalize(travel), frame, epsilon)) {
        return false;
    }
    std::vector<Curve> aligned;
    if (previous) {
        unsigned loop = 0;
        Point    start{};
        bool     first = true;
        for (unsigned i = 0; i < input.size(); ++i) {
            const auto row = input[i].Controls();
            if (first) {
                start = Point(row.front()) / row.front().w;
                if (auto circle = Rephase(input[i], *previous, loop, epsilon)) {
                    if (aligned.empty()) {
                        aligned.assign(input.begin(), input.end());
                    }
                    aligned[i] = std::move(*circle);
                }
            }
            first = glm::distance(Point(row.back()) / row.back().w, start) <= epsilon;
            loop += first;
        }
    }
    std::vector<unsigned> offsets;
    auto&                 spans = output.curves_;
    if (!Chains(
            aligned.empty() ? input : std::span<const Curve>(aligned), epsilon, spans, offsets)) {
        return false;
    }
    for (unsigned l = 1; l < offsets.size(); ++l) {
        auto& ring = l == 1 ? region.outer_ : region.holes_.emplace_back();
        ring.reserve(offsets[l] - offsets[l - 1]);
        for (auto i = offsets[l - 1]; i < offsets[l]; ++i) {
            const auto p = spans[i].Controls().front();
            const auto d = Point(p) / p.w - frame.origin_;
            ring.emplace_back(glm::dot(d, frame.du_), glm::dot(d, frame.dv_));
        }
    }
    auto& cap = output.cap_;
    if (PrepareLoops(region.outer_, region.holes_, frame, cap) != BodyStatus::SUCCESS ||
        cap.offsets_ != offsets) {
        return false;
    }
    for (unsigned l = 1; l < offsets.size(); ++l) {
        const auto& ring  = l == 1 ? region.outer_ : region.holes_[l - 2];
        const auto  begin = offsets[l - 1], end = offsets[l];
        if (ring[1] != cap.points_[begin + 1]) {
            std::reverse(spans.begin() + begin, spans.begin() + end);
            for (auto i = begin; i < end; ++i) {
                auto span = spans[i].ReversedChecked();
                if (!span) {
                    return false;
                }
                spans[i] = std::move(*span);
            }
        }
    }
    return true;
}

}
