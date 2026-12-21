/**
 * @file property.cc
 * @brief Preserves Newton steps, oscillation recovery and derivative secants for curve properties.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "property.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Range = glm::dvec2;

/**
 * @brief Numerical zero, requested objective accuracy and Newton acceptance threshold.
 */
constexpr double kZero = 1.e-12, kDesired = 1.e-24, kAcceptable = 1.e-6;

/**
 * @brief Parameter and the objective and slope evaluated there.
 */
struct Sample {
    /**
     * @brief Native parameter, nonnegative objective and its parameter derivative.
     */
    double t_, f_, slope_;
};

/**
 * @brief Evaluates both nonnegative objectives using unmodified derivatives.
 * @param t Native parameter.
 * @param property Objective requested by the solver.
 * @param v First derivative.
 * @param a Second derivative.
 * @param jerk Third derivative, unused for speed.
 * @return Value and first derivative or no value at a radius singularity.
 */
std::optional<Sample>
Evaluate(double t, CurveProperty property, Point v, Point a, Point jerk) noexcept {
    Sample result{t, glm::dot(v, v), 2. * glm::dot(v, a)};
    if (property == CurveProperty::RADIUS) {
        const double speed = std::sqrt(result.f_);
        const auto   axis  = glm::cross(v, a);
        const double area  = glm::length(axis);
        if (speed <= kZero || area <= kZero) {
            return {};
        }
        const double speedSlope = glm::dot(v, a) / speed;
        const double areaSlope  = glm::dot(axis, glm::cross(v, jerk)) / area;
        result.f_               = speed * speed * speed / area;
        result.slope_           = (3. * speed * speed * speedSlope - result.f_ * areaSlope) / area;
    }
    if (!std::isfinite(result.f_) || !std::isfinite(result.slope_)) {
        return {};
    }
    return result;
}

/**
 * @brief Refines an interior minimum by derivative secants or downhill bisection.
 * @param a First parameter bound.
 * @param best Initial interior sample.
 * @param b Opposite parameter bound.
 * @param evaluate Borrowed, deterministic property evaluator.
 * @return Final sample or no value on a failed evaluation or iteration limit.
 */
std::optional<Sample> Refine(double a, Sample best, double b, const auto& evaluate) noexcept {
    auto   low = std::min(a, b), high     = std::max(a, b);
    Sample recent{best.t_, 0., 0.}, older = recent;
    double step = 0., extent = 0.;
    for (unsigned i = 0; i < 100; ++i) {
        const double x = best.t_, tolerance = kDesired * std::abs(x) + kZero;
        bool         bisect = true;
        if (std::abs(extent) > tolerance) {
            // A secant must stay strictly inside the bracket and point downhill.
            const auto secant = [&](const Sample& other) {
                if (other.slope_ == best.slope_ || other.t_ == x) {
                    return 2. * (high - low);
                }
                return (other.t_ - x) * best.slope_ / (best.slope_ - other.slope_);
            };
            const auto usable = [&](double s) {
                const double u = x + s;
                return (low - u) * (u - high) > 0. && best.slope_ * s <= 0.;
            };
            const double first = secant(recent), second = secant(older);
            const bool   useFirst = usable(first), useSecond = usable(second);
            const double last = extent;
            extent            = step;
            if (useFirst || useSecond) {
                step =
                    useFirst && (!useSecond || std::abs(first) < std::abs(second)) ? first : second;
                if (std::abs(step) <= std::abs(.5 * last)) {
                    bisect         = false;
                    const double u = x + step;
                    if (u - low < 2. * tolerance || high - u < 2. * tolerance) {
                        step = step >= 0. ? tolerance : -tolerance;
                    }
                }
            }
        }
        if (bisect) {
            extent = best.slope_ >= 0. ? low - x : high - x;
            step   = .5 * extent;
        }

        const bool tiny = std::abs(step) < tolerance;
        double     t    = x + (tiny ? (step >= 0. ? tolerance : -tolerance) : step);
        if (tiny) {
            if (t <= low) {
                t = (x + low) / 2.;
            }
            if (t >= high) {
                t = (x + high) / 2.;
            }
        } else if (t == x) {
            return best;
        }
        const auto trial = evaluate(t);
        if (!trial) {
            return {};
        }
        if (tiny && (t == x || trial->f_ >= best.f_)) {
            return best;
        }

        // Keep the two secondary candidates in the reference update order.
        if (trial->f_ <= best.f_) {
            (t >= x ? low : high) = x;
            older                 = recent;
            recent                = best;
            best                  = *trial;
        } else {
            (t < x ? low : high) = t;
            if (trial->f_ <= recent.f_ || recent.t_ == x) {
                older  = recent;
                recent = *trial;
            } else if (trial->f_ < older.f_ || older.t_ == x || older.t_ == recent.t_) {
                older = *trial;
            }
        }
    }
    return {};
}

/**
 * @brief Tests three or more cycles in the physical order of the eight-slot iteration queue.
 * @param steps Previous parameter increments, including the initial zero.
 * @param count Total number of inserted increments.
 * @return True when the alternating sums nearly cancel.
 */
bool Oscillating(const std::array<double, 8>& steps, unsigned count) noexcept {
    if (count < 6) {
        return false;
    }
    double even = 0., odd = 0.;
    for (unsigned i = 0; i < std::min(8u, count); ++i) {
        (i % 2 ? odd : even) += steps[i];
    }
    return std::abs(even + odd) < (std::abs(even) + std::abs(odd)) / 100.;
}

/**
 * @brief Samples the interior of an oscillating pair before the final bracket solve.
 * @param previous Previous parameter.
 * @param current Latest sample.
 * @param evaluate Nonnegative property evaluator.
 * @return Updated solver record or no value for an unresolved bracket.
 */
std::optional<PropertyMinimum>
Recover(double previous, Sample current, const auto& evaluate) noexcept {
    auto best = evaluate(.5 * (previous + current.t_));
    if (!best) {
        return {};
    }
    constexpr std::array kFractions{.25, .75, .13, .38, .82, .87, .01, .99};
    for (double fraction : kFractions) {
        const auto sample = evaluate(previous + fraction * (current.t_ - previous));
        if (!sample) {
            continue;
        }
        if (sample->f_ < best->f_) {
            best = sample;
        }
        if (sample->f_ * current.f_ <= 0.) {
            // Both objectives are nonnegative. A sign bracket can only start at zero.
            return PropertyMinimum{sample->t_, sample->f_, sample->f_};
        }
    }
    const auto answer = Refine(previous, *best, current.t_, evaluate);
    if (!answer) {
        return {};
    }
    return PropertyMinimum{answer->t_, answer->f_, answer->f_};
}

/**
 * @brief Runs the bounded SmLocalSolve1d iteration for nonnegative objectives.
 * @param range Nonperiodic native interval.
 * @param seed Starting parameter.
 * @param evaluate Property and derivative callback.
 * @return Solver parameter, actual objective and original recorded value.
 */
std::optional<PropertyMinimum> Minimize(Range range, double seed, const auto& evaluate) noexcept {
    if (!(range.x < range.y && seed >= range.x - kAcceptable && seed <= range.y + kAcceptable)) {
        return {};
    }
    const double width = range.y - range.x, limit = width * .08 + kZero;
    const double guess = std::clamp(seed, range.x, range.y);
    auto         start = evaluate(guess);
    if (!start) {
        const double retry = guess + width / 1000.;
        start              = evaluate(retry <= range.y ? retry : guess - width / 1000.);
        if (!start) {
            return {};
        }
    }

    Sample                current = *start, previous = current;
    std::array<double, 8> steps{};
    unsigned              count = 0, lowHits = 0, highHits = 0, stagnant = 0;
    double                factor = 1., minimum = current.f_;
    for (unsigned i = 0; i < 100 && current.f_ >= kDesired; ++i) {
        if (Oscillating(steps, count)) {
            return Recover(previous.t_, current, evaluate);
        }
        double slope = current.slope_;
        if (std::abs(slope) <= kZero) {
            slope = slope < 0. ? -1. : 1.;
        }
        double step = -current.f_ / slope;
        if (std::abs(step) > limit) {
            step = step < 0. ? -.99 * limit : .99 * limit;
        }
        if (i == 99) {
            factor *= .5;
            if (factor > .0001) {
                i -= 20;
            }
        }
        step *= factor;
        const double next = current.t_ + step;
        lowHits           = next < range.x ? lowHits + 1 : 0;
        highHits          = next > range.y ? highHits + 1 : 0;
        if (lowHits > 2 || highHits > 2) {
            break;
        }

        const auto older = previous;
        steps[count % 8] = current.t_ - previous.t_;
        ++count;
        previous          = current;
        const auto sample = evaluate(std::clamp(next, range.x, range.y));
        if (!sample) {
            return {};
        }
        current = *sample;
        if (current.f_ < kDesired) {
            break;
        }
        if (current.f_ >= minimum) {
            if (++stagnant >= 4 && current.f_ < kAcceptable) {
                break;
            }
        } else {
            minimum  = current.f_;
            stagnant = 0;
        }

        if (i > 1 && current.f_ < previous.f_ && current.f_ < older.f_ &&
            current.t_ >= std::min(previous.t_, older.t_) &&
            current.t_ <= std::max(previous.t_, older.t_)) {
            const auto answer = Refine(previous.t_, current, older.t_, evaluate);
            if (!answer) {
                return {};
            }

            // The direct Brent return leaves the solver's last Newton value in m_vCurr.
            return PropertyMinimum{answer->t_, answer->f_, current.f_};
        }
        if (current.f_ >= previous.f_ && current.f_ * previous.f_ > 0. && std::abs(step) < kZero) {
            break;
        }
    }
    return PropertyMinimum{current.t_, current.f_, current.f_};
}
}

/**
 * @brief Uses the rational basis and the default span side of SmCurvePropertyEFO.
 * @param curve Native rational spline.
 * @param property Speed squared or curvature radius.
 * @param seed Initial parameter.
 * @param interval Optional bounded subinterval.
 * @return Local candidate with the original solver record or no value on failure.
 */
std::optional<PropertyMinimum> LocalCurveMinimum(
    const Curve&         curve,
    CurveProperty        property,
    double               seed,
    std::optional<Range> interval) noexcept {
    const auto domain = curve.Space().Range(), range = interval.value_or(domain);
    if (!(domain.x <= range.x && range.y <= domain.y) ||
        (property != CurveProperty::SPEED_SQUARED && property != CurveProperty::RADIUS)) {
        return {};
    }
    return Minimize(range, seed, [&](double t) -> std::optional<Sample> {
        const auto row = curve.Jet(t, property == CurveProperty::RADIUS ? 3 : 2);
        if (!row) {
            return {};
        }
        return Evaluate(t, property, (*row)[1], (*row)[2], (*row)[3]);
    });
}

/**
 * @brief Specializes the basis derivative rows for a clamped polynomial cubic on [0,1].
 * @param cubic Ordered polynomial controls.
 * @param property Speed squared or curvature radius.
 * @param seed Initial parameter.
 * @param interval Nonperiodic parameter bounds.
 * @return Local result with the original solver record or no value on failure.
 */
std::optional<PropertyMinimum> LocalCubicMinimum(
    const SpatialCubic& cubic,
    CurveProperty       property,
    double              seed,
    Range               interval) noexcept {
    if (!(interval.x >= 0. && interval.y <= 1.) ||
        (property != CurveProperty::SPEED_SQUARED && property != CurveProperty::RADIUS)) {
        return {};
    }
    return Minimize(interval, seed, [&](double t) {
        const double s = 1. - t, first = s * s, middle = t * s + s * t, last = t * t;
        const auto   v = (-first * 3.) * cubic[0] + ((first - middle) * 3.) * cubic[1] +
                       ((middle - last) * 3.) * cubic[2] + (last * 3.) * cubic[3];
        const auto a = (s * 6.) * cubic[0] + ((t - 2. * s) * 6.) * cubic[1] +
                       ((s - 2. * t) * 6.) * cubic[2] + (t * 6.) * cubic[3];
        const auto jerk = -6. * cubic[0] + 18. * cubic[1] - 18. * cubic[2] + 6. * cubic[3];
        return Evaluate(t, property, v, a, jerk);
    });
}

}
