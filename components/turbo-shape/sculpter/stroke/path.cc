/**
 * @file path.cc
 * @brief Resample on the original view plane, carrying pressure and stroke phase across rays.
 */
#include "path.h"
#include "dial.h"
#include "pressure.h"
#include "sculpter/sculpter.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Sculpter {
namespace {

/**
 * @brief Sanitize tablet samples before interpolation so one missing value stays local.
 * @param value Raw force from the input stream.
 * @return Normalized nonzero force.
 */
double Force(double value) noexcept {
    return std::isfinite(value) ? std::clamp(value, .01, 1.) : 1.;
}

/**
 * @brief Find the first position spaced by the mean of the previous and next tip strides.
 * @param prior Previous dab stride.
 * @param carried Distance already travelled since that dab.
 * @param length Unconsumed distance on the current input segment.
 * @param strideAt Next stride at a fraction of this segment, including the pixel floor.
 * @return Distance from the segment cursor, or infinity when the segment is too short.
 */
double Travel(double prior, double carried, double length, const auto& strideAt) {
    const auto   start   = strideAt(0.);
    const auto   end     = strideAt(1.);
    const double initial = .5 * (prior + start) - carried;
    if (initial <= 0. || start == end) {
        return std::max(0., initial);
    }
    const auto surplus = [&](double f) {
        return carried + f * length - .5 * (prior + strideAt(f));
    };
    const double tolerance = prior * 1.e-10;
    double       low       = 0.;
    double       high      = 1.;
    if (surplus(high) < -tolerance) {
        if (end < start || initial > length + tolerance) {
            return std::numeric_limits<double>::infinity();
        }
        /*
         * The stride curves are convex. A steep pressure rise can cross the spacing
         * threshold and fall below it again within one report. Bracket the first root
         * with the maximum of the concave surplus, including at a radius floor.
         */
        double left = 0., right = 1.;
        for (int i = 0; i < 60; ++i) {
            const auto a = std::lerp(left, right, 1. / 3.);
            const auto b = std::lerp(left, right, 2. / 3.);
            if (surplus(a) < surplus(b)) {
                left = a;
            } else {
                right = b;
            }
        }
        high = .5 * (left + right);
        if (surplus(high) < -tolerance) {
            return std::numeric_limits<double>::infinity();
        }
    }
    for (int i = 0; i < 48; ++i) {
        const double mid = .5 * (low + high);
        if (surplus(mid) < 0.) {
            low = mid;
        } else {
            high = mid;
        }
    }
    return length * high;
}

/** @brief Feed one active stroke without retaining the input stream or a display version. */
void Trace(
    Session&              session,
    const Brush&          brush,
    const RaySource&      next,
    const StrokeOptions&  options,
    const StrokeObserver& observe,
    std::stop_token       stop,
    const StrokeRay&      first,
    const RayHit&         anchor) {
    const auto radius = brush.radius_;
    const auto dab    = [&](const Sample& sample) {
        if (session.Dab(sample, stop) && observe && !stop.stop_requested()) {
            observe(StrokeEvent::CHANGED);
        }
    };
    const bool   anchored = IsAnchored(brush.tool_);
    const auto   plane    = glm::normalize(first.direction_);
    const double spacing  = radius * std::clamp(options.spacing_, .01, 1.);
    const double pixel    = first.pixels_ > 0 ? radius / first.pixels_ : 0.;
    const auto   stride   = [&](double scale) { return std::max(pixel, spacing * scale); };
    Sample       previous{anchor.point_, anchor.normal_};
    const auto   pressure = [&](Sample& sample, double value) {
        value                = Force(value);
        sample.pressure_     = options.pressure_strength_ ? value : 1.;
        sample.radius_scale_ = options.pressure_radius_ ? RadiusScale(brush.tool_, value) : 1.;
    };
    previous.face_  = anchor.face_;
    previous.view_  = -plane;
    previous.right_ = glm::normalize(first.offset_);
    pressure(previous, first.pressure_);
    // Establish the direction before painting. Preserve a deliberate stationary
    // tap by depositing it on release if no scheduled step was ever reached.
    const auto family     = Presets()[size_t(brush.tool_)].family_;
    bool       pendingTap = family == "PAINT" || brush.tool_ == Tool::BLUR;
    if (!pendingTap) {
        dab(previous);
    }
    /*
     * An observer may cancel synchronously on the first change. Never start a
     * preview or freeze a pick index for a stroke that was just abandoned.
     */
    if (stop.stop_requested()) {
        return;
    }
    if (observe) {
        observe(StrokeEvent::START);
    }
    if (stop.stop_requested()) {
        return;
    }

    /*
     * Measure arc length on the original view plane. A raised surface must never
     * count as pointer motion. Carry the unused fraction across input events.
     */
    auto       lastRay      = first;
    auto       lastPosition = anchor.point_;
    double     residual     = 0.0;
    bool       gap          = false;
    bool       moved        = false;
    Dial       dial;
    const auto tool  = brush.tool_;
    const bool fixed = !brush.dynamic_topology_ &&
                       (tool == Tool::DRAW || tool == Tool::DRAW_SHARP || tool == Tool::LAYER ||
                        tool == Tool::BLOB || tool == Tool::CREASE || tool == Tool::CREASE_SHARP ||
                        tool == Tool::INFLATE || tool == Tool::SCRAPE_MULTIPLANE);
    const bool hook =
        tool == Tool::SNAKE_HOOK || tool == Tool::PULL || tool == Tool::ELASTIC_SNAKE_HOOK;
    const auto reference = fixed ? session.FreezeRaycast() : Session::RayQuery{};
    const auto probe     = [&](const StrokeRay& pointer) {
        return reference ? reference(pointer.origin_, pointer.direction_)
                             : session.Raycast(pointer.origin_, pointer.direction_);
    };
    const auto deposit = [&](const StrokeRay& pointer) {
        pendingTap = false;
        // Carry the hook from the previous handle to the new cursor on the
        // original view plane. The pen can pull past the mesh silhouette.
        if (hook && !gap) {
            const double depth = glm::dot(pointer.direction_, plane);
            if (std::abs(depth) < 1.e-10) {
                gap = true;
                return;
            }
            const auto position =
                pointer.origin_ +
                pointer.direction_ * (glm::dot(plane, anchor.point_ - pointer.origin_) / depth);
            previous.drag_ = position - previous.center_;
            pressure(previous, pointer.pressure_);
            dab(previous);
            previous.center_ = position;
            previous.face_   = {};
            moved            = true;
            return;
        }
        const auto hit = probe(pointer);
        if (!hit) {
            gap = true;
            return;
        }
        Sample sample{hit->point_, hit->normal_};
        sample.face_  = hit->face_;
        sample.view_  = -glm::normalize(pointer.direction_);
        sample.right_ = previous.right_;
        if (!gap) {
            sample.drag_ = hit->point_ - previous.center_;
            if (tool == Tool::NUDGE) {
                sample.drag_ -= plane * glm::dot(sample.drag_, plane);
            }
            moved = true;
        }
        pressure(sample, pointer.pressure_);
        dab(sample);
        previous = sample;
        gap      = false;
    };
    while (!stop.stop_requested()) {
        const auto ray = next();
        if (!ray || stop.stop_requested()) {
            break;
        }
        if (anchored) {
            // An up event at the previous handle is not a second deformation.
            if (ray->origin_ == lastRay.origin_ && ray->direction_ == lastRay.direction_ &&
                ray->pressure_ == lastRay.pressure_ && ray->twist_ == lastRay.twist_) {
                continue;
            }
            lastRay        = *ray;
            const auto dot = glm::dot(plane, ray->direction_);
            if (std::abs(dot) < 1.e-8) {
                continue;
            }
            auto sample = previous;
            pressure(sample, ray->pressure_);
            sample.drag_ = ray->origin_ +
                           ray->direction_ * (glm::dot(anchor.point_ - ray->origin_, plane) / dot) -
                           anchor.point_;
            if (tool == Tool::TWIST) {
                if (ray->twist_) {
                    sample.angle_ = *ray->twist_;
                } else {
                    const auto up = glm::cross(previous.right_, plane);
                    sample.angle_ = dial.Move(
                        glm::dot(sample.drag_, previous.right_),
                        glm::dot(sample.drag_, up),
                        5. * pixel);
                }
                // A radial drag defines the handle. Returning to zero must
                // restore the original patch and leave no history entry.
                sample.drag_ = {};
                if (sample.angle_ == previous.angle_ &&
                    (sample.angle_ == 0. || (sample.pressure_ == previous.pressure_ &&
                                             sample.radius_scale_ == previous.radius_scale_))) {
                    continue;
                }
                previous = sample;
            } else {
                sample.angle_ = glm::dot(sample.drag_, previous.right_) / radius;
            }
            dab(sample);
        } else {
            const double depth = glm::dot(plane, ray->direction_);
            if (!std::isfinite(depth) || std::abs(depth) < 1.e-10) {
                gap = true;
                continue;
            }
            const auto position =
                ray->origin_ +
                ray->direction_ * (glm::dot(plane, anchor.point_ - ray->origin_) / depth);
            const double length = glm::distance(position, lastPosition);
            if (!std::isfinite(length)) {
                gap = true;
                continue;
            }

            /*
             * Bound the work for jumps across the window. A miss starts a
             * new subpath, never an impulse spanning disconnected surfaces.
             */
            if (gap || length > 256.0 * stride(1.)) {
                gap      = true;
                residual = 0;
                moved    = false;
                deposit(*ray);
            } else if (length > 0) {
                const double from   = Force(lastRay.pressure_);
                const double to     = Force(ray->pressure_);
                double       cursor = 0.;
                while (!stop.stop_requested()) {
                    const double remaining = length - cursor;
                    const double startStep = stride(previous.radius_scale_);
                    double       needed    = std::max(0., startStep - residual);
                    if (options.pressure_radius_) {
                        const auto current = std::lerp(from, to, cursor / length);
                        needed             = Travel(startStep, residual, remaining, [&](double f) {
                            return stride(RadiusScale(tool, std::lerp(current, to, f)));
                        });
                    }
                    if (remaining + startStep * 1.e-10 < needed) {
                        residual += remaining;
                        break;
                    }
                    cursor             = std::min(length, cursor + needed);
                    residual           = 0;
                    const double f     = cursor / length;
                    auto         point = *ray;
                    point.origin_      = glm::mix(lastRay.origin_, ray->origin_, f);
                    /*
                     * Interpolate perspective contacts in the plane used to measure spacing.
                     * Mixing normalized ray directions instead biases dabs toward the eye axis.
                     */
                    if (ray->perspective_ && lastRay.perspective_ && f < 1. && depth > 0.) {
                        point.direction_ = glm::mix(lastPosition, position, f) - point.origin_;
                    } else {
                        point.direction_ = glm::mix(lastRay.direction_, ray->direction_, f);
                    }
                    point.pressure_ = float(std::lerp(from, to, f));
                    deposit(point);
                    if (stop.stop_requested()) {
                        return;
                    }
                    if (cursor < length && observe) {
                        observe(StrokeEvent::STEP);
                    }
                    if (cursor >= length) {
                        break;
                    }
                }
            }
            // A short excursion over empty space may not have produced a scheduled dab.
            if (!stop.stop_requested() && length > 0. && residual > 0. && !gap && !hook &&
                !probe(*ray)) {
                gap      = true;
                residual = 0.;
                moved    = false;
            }
            lastPosition = position;
            lastRay      = *ray;
        }
        if (observe && !stop.stop_requested()) {
            observe(StrokeEvent::INPUT);
        }
    }
    if (stop.stop_requested()) {
        return;
    }
    if (pendingTap) {
        dab(previous);
    }
    // Preserve a deliberate sub-step directional gesture. Ordinary spacing
    // brushes end on the last scheduled sample without a heavier release spot.
    if (!stop.stop_requested() && !anchored && !gap && residual > 0 && !moved &&
        RequiresMotion(tool)) {
        deposit(lastRay);
    }
    if (observe && !stop.stop_requested()) {
        observe(StrokeEvent::FINISH);
    }
}
}

StrokeResult ApplyRayStroke(
    Session&              session,
    Brush                 brush,
    const RaySource&      next,
    const StrokeOptions&  options,
    const StrokeObserver& observe,
    std::stop_token       stop) {
    if (stop.stop_requested()) {
        return StrokeResult::CANCELLED;
    }
    if (!next || !std::isfinite(options.spacing_) || !(options.spacing_ > 0.) ||
        !std::isfinite(options.detail_) || !(options.detail_ > 0.)) {
        return StrokeResult::INVALID;
    }
    const auto first = next();
    if (stop.stop_requested()) {
        return StrokeResult::CANCELLED;
    }
    if (!first) {
        return StrokeResult::UNCHANGED;
    }
    const auto hit = session.Raycast(first->origin_, first->direction_);
    if (!hit) {
        return StrokeResult::MISSED;
    }
    brush.radius_ = glm::length(first->offset_) *
                    (first->perspective_ ? hit->distance_ / glm::length(first->direction_) : 1.);
    if (!(brush.radius_ > 0.) || !std::isfinite(brush.radius_) ||
        !(brush.radius_ * brush.radius_ > 0.)) {
        return StrokeResult::INVALID;
    }
    if (brush.detail_ == 0.) {
        brush.detail_ = brush.radius_ * options.detail_;
    }
    if (!session.BeginStroke(brush)) {
        return StrokeResult::INVALID;
    }
    try {
        Trace(session, brush, next, options, observe, stop, *first, *hit);
        if (!stop.stop_requested()) {
            return session.EndStroke() ? StrokeResult::COMMITTED : StrokeResult::UNCHANGED;
        }
    } catch (...) {
        session.CancelStroke();
        throw;
    }
    session.CancelStroke();
    return StrokeResult::CANCELLED;
}
}
