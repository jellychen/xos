/**
 * @file variable-law.h
 * @brief Evaluates the mapped radius law across successive rolling-sphere trials.
 * @details Adapted from SmBSplineFilletLaw and NL_CrvAdv.cpp. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_LAW_H
#define TS_SOLID_BLEND_VARIABLE_LAW_H

#include "radius-jet.h"
#include "variable-seed.h"

#include "solid/curve/joints.h"

#include <numbers>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Continues the end polynomial, then removes the temporary joining knots.
 * @param curve Clamped scalar profile of degree one through three.
 * @param target Parameter outside the domain by at most 90% of the current length.
 * @return Extended homogeneous curve, absent on invalid data or failed refinement.
 */
[[nodiscard]] inline std::optional<Curve> ContinueVariableLaw(const Curve& curve, double target) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto& space  = curve.Space();
    const auto  degree = space.Degree();
    const auto  range  = space.Range();
    if (degree > 3 || !space.IsClamped() || !std::isfinite(target) ||
        (target >= range.x && target <= range.y)) {
        return {};
    }
    const bool first = target < range.x;
    const auto end   = first ? range.x : range.y;
    const auto inner = space.Knots()[first ? degree + 1 : space.Count() - 1];
    const auto width = std::abs(inner - end);
    if (!(width > 0.)) {
        return {};
    }

    /* Isolate the terminal Bezier span before forming its derivatives. */
    const Curve*         active = &curve;
    std::optional<Curve> refined;
    const auto     multiplicity = std::count(space.Knots().begin(), space.Knots().end(), inner);
    const unsigned insertions   = multiplicity < degree ? degree - unsigned(multiplicity) : 0;
    for (unsigned i = 0; i < insertions; ++i) {
        refined = active->Insert(inner);
        if (!refined) {
            return {};
        }
        active = &*refined;
    }
    const auto              source = active->Controls();
    const auto              knots  = active->Space().Knots();
    std::vector<glm::dvec4> points(source.size() + degree);
    std::vector<double>     result(knots.size() + degree, target);
    std::copy(source.begin(), source.end(), points.begin() + (first ? degree : 0));
    if (first) {
        std::copy(knots.begin() + 1, knots.end(), result.begin() + degree + 1);
    } else {
        std::copy(knots.begin(), knots.end() - 1, result.begin());
    }

    const auto input  = [&](unsigned i) { return source[first ? i : source.size() - 1 - i]; };
    const auto output = [&](unsigned i) -> glm::dvec4& {
        return points[first ? degree - i : source.size() - 1 + i];
    };
    const double length     = std::abs(target - end);
    double       derivative = (first ? double(degree) : -double(degree)) / width;
    double       scale      = length / degree;
    for (unsigned i = 1; i <= degree; ++i) {
        auto   delta = input(i);
        double sign  = i % 2 ? -1. : 1.;
        for (unsigned k = 0; k < i; ++k) {
            delta += (sign * kBinomial[i][k]) * input(k);
            sign = -sign;
        }
        delta *= derivative;
        sign        = i % 2 ? 1. : -1.;
        auto& point = output(i);
        point       = delta * (first ? -sign * scale : scale);
        for (unsigned k = 0; k < i; ++k) {
            point += (sign * kBinomial[i][k]) * output(k);
            sign = -sign;
        }
        if (!(point.w >= .001 && point.w <= 100.)) {
            return {};
        }
        if (i < degree) {
            derivative = (first ? derivative : -derivative) * (degree - i) / width;
            scale      = scale * length / (degree - i);
        }
    }
    auto basis = Basis::Adopt(degree, std::move(result));
    if (!basis) {
        return {};
    }
    auto joined = Curve::Adopt(std::move(*basis), std::move(points));
    if (!joined) {
        return {};
    }
    auto smooth = RemoveKnot(*joined, end, degree, 1.e-7);
    if (smooth && insertions) {
        return RemoveKnot(*smooth, inner, insertions, 1.e-7);
    }
    return smooth;
}

/**
 * @brief Holds the mutable extension of one mapped fillet law per solver.
 */
class VariableLaw {
public:

    /**
     * @brief Starts with an owned homogeneous radius profile.
     * @param profile Original curve before the first trial.
     */
    explicit VariableLaw(Curve profile) : profile_(std::move(profile)) {
    }

    /**
     * @brief Returns the current law including all successful extensions.
     * @return Active spline.
     */
    [[nodiscard]] const Curve& Profile() const noexcept {
        return profile_;
    }

    /**
     * @brief Maps a trial parameter and evaluates radius, slope and second derivative.
     * @param parameter Trial value, possibly beyond the edge interval.
     * @param interval Edge parameter interval.
     * @param map Subinterval of the original radius profile.
     * @param reversed Whether the edge traversal is reversed.
     * @return Finite jet or no value, preserving the previous profile on failure.
     */
    [[nodiscard]] std::optional<glm::dvec3>
    Evaluate(double parameter, glm::dvec2 interval, glm::dvec2 map, bool reversed) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const double span = interval.y - interval.x;
        if (map.x <= map.y && map.y - map.x < 1.e-12) {
            map = {0., 1.};
        }
        const double size = map.y - map.x;
        if (!(span > 0. && size > 0.) || !std::isfinite(span) || !std::isfinite(size)) {
            return {};
        }
        const double scale   = span / size;
        const double unit    = (reversed ? interval.y - parameter : parameter - interval.x) / span;
        const double t       = unit == 0. ? map.x : unit == 1. ? map.y : map.x + unit * size;
        const auto   request = RequestVariableSpine(profile_.Space().Range(), t);
        if (!request || !(scale > 0.) || !std::isfinite(scale)) {
            return {};
        }

        const Curve*         active = &profile_;
        std::optional<Curve> extension;
        double               parameterOnLaw = request->parameter_;
        if (request->extension_) {
            const auto closed = Closed();
            if (!closed) {
                return {};
            }
            if (*closed) {
                /*
                 * The native unbounded call wraps its temporary evaluation only.
                 * The returned copy retains its domain and Evaluate clamps to it.
                 */
                const auto range = profile_.Space().Range();
                parameterOnLaw   = std::clamp(parameterOnLaw, range.x, range.y);
            } else {
                const double target = *request->extension_;
                for (;;) {
                    const auto   range = active->Space().Range();
                    const bool   first = target < range.x;
                    const double end   = first ? range.x : range.y;
                    const double limit = .9 * (range.y - range.x);
                    const double next  = std::abs(target - end) <= limit ? target
                                         : first                         ? end - limit
                                                                         : end + limit;
                    extension          = ContinueVariableLaw(*active, next);
                    if (!extension) {
                        return {};
                    }
                    active = &*extension;
                    if (next == target) {
                        break;
                    }
                }
            }
        }
        const auto jet = RadiusJet(*active, parameterOnLaw, scale, reversed);
        if (!jet) {
            return {};
        }
        if (extension) {
            profile_ = std::move(*extension);
        }
        return jet;
    }

private:

    /**
     * @brief Checks G1 closure using the native distance and angular tolerances.
     * @return Whether the end derivatives agree, absent on a singular contact.
     */
    [[nodiscard]] std::optional<bool> Closed() const noexcept {
        const auto range = profile_.Space().Range();
        const auto a     = profile_.Jet(range.x, 1);
        const auto b     = profile_.Jet(range.y, 1);
        if (!a || !b) {
            return {};
        }
        if (glm::length((*a)[0] - (*b)[0]) > 1.e-7) {
            return false;
        }
        const double norm = glm::length((*a)[1]) * glm::length((*b)[1]);
        if (!(norm > 0.) || !std::isfinite(norm)) {
            return {};
        }
        const double cosine = glm::dot((*a)[1], (*b)[1]) / norm;
        return 180. * (std::acos(std::clamp(cosine, -1., 1.)) / std::numbers::pi) <= .1;
    }

    Curve profile_;
};

}

#endif
