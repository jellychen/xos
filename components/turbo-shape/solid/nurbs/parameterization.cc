/**
 * @file parameterization.cc
 * @brief Computes sample parameters for global curve and surface interpolation.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "interpolate.h"

#include "homogeneous.h"

#include <limits>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Validates the spacing mode and all borrowed sample coordinates.
 * @param points Sample sequence or flattened grid.
 * @param method Requested spacing rule.
 * @return True for a known rule and finite input.
 */
template <class Point>
bool ValidSamples(std::span<const Point> points, Parameterization method) noexcept {
    return (method == Parameterization::UNIFORM || method == Parameterization::CHORD_LENGTH ||
            method == Parameterization::CENTRIPETAL) &&
           std::ranges::all_of(points, [](const Point& point) {
               if constexpr (Point::length() == 4) {
                   return Detail::Finite(glm::dvec3(point)) && std::isfinite(point.w);
               } else {
                   return Detail::Finite(point);
               }
           });
}

/**
 * @brief Initializes the exact ends and the optional uniformly spaced interior.
 * @param values Zero-initialized unit-domain parameters.
 * @param method Requested spacing rule.
 */
void Initialize(std::span<double> values, Parameterization method) noexcept {
    values.back() = 1.;
    if (method == Parameterization::UNIFORM) {
        const double step = 1. / double(values.size() - 1);
        for (std::size_t i = 1; i + 1 < values.size(); ++i) {
            values[i] = double(i) * step;
        }
    }
}

/**
 * @brief Stores the distances starting at index one and accumulates their sum.
 * @param first Start of one sample line.
 * @param stride Sample spacing in the input array.
 * @param distances Scratch row with one entry per sample.
 * @param method Chord length or centripetal spacing.
 * @return Total length in the requested metric.
 */
template <class Point>
double Chords(
    const Point*      first,
    std::size_t       stride,
    std::span<double> distances,
    Parameterization  method) noexcept {
    double total = 0.;
    for (std::size_t i = 1; i < distances.size(); ++i) {
        const Point& a = first[(i - 1) * stride];
        const Point& b = first[i * stride];
        double       chord;
        if constexpr (Point::length() == 4) {
            // N_DistCptCptHomo omits missing Z and weight components in the reference format.
            constexpr double missing = std::numeric_limits<double>::max();
            const double     x = a.x - b.x, y = a.y - b.y;
            double           squared = x * x + y * y;
            if (a.z != missing && b.z != missing) {
                const double z = a.z - b.z;
                squared += z * z;
            }
            if (a.w != -missing && b.w != -missing) {
                const double w = a.w - b.w;
                squared += w * w;
            }
            chord = std::sqrt(squared);
        } else {
            chord = glm::distance(a, b);
        }
        distances[i] = method == Parameterization::CENTRIPETAL ? std::sqrt(chord) : chord;
        total += distances[i];
    }
    return total;
}

/**
 * @brief Computes curve parameters by adding each normalized chord separately.
 * @param points Ordered spatial samples.
 * @param method Distribution rule.
 * @return Unit-domain parameters or no value if the distances do not determine them.
 */
template <class Point>
std::optional<std::vector<double>> SpaceCurve(
    std::span<const Point> points,
    Parameterization       method) {
    if (points.size() < 2 || !ValidSamples(points, method)) {
        return {};
    }
    std::vector<double> values(points.size());
    Initialize(values, method);
    if (method != Parameterization::UNIFORM && values.size() > 2) {
        const double total = Chords(points.data(), 1, values, method);
        if (!(total > 1.e-12 && std::isfinite(total))) {
            return {};
        }
        for (std::size_t i = 1; i + 1 < values.size(); ++i) {
            values[i] = values[i - 1] + values[i] / total;
        }
        values.back() = 1.;
    }
    return values;
}

/**
 * @brief Averages cumulative chord fractions in the reference grid traversal order.
 * @param points U-fast spatial grid.
 * @param width U sample count.
 * @param height V sample count.
 * @param method Distribution rule.
 * @return One parameter sequence per axis or no value when an axis collapses.
 */
template <class Point>
std::optional<std::array<std::vector<double>, 2>> SpaceGrid(
    std::span<const Point> points,
    std::size_t            width,
    std::size_t            height,
    Parameterization       method) {
    if (width < 2 || height < 2 || points.size() / width != height || points.size() % width ||
        !ValidSamples(points, method)) {
        return {};
    }
    std::array          result{std::vector<double>(width), std::vector<double>(height)};
    std::vector<double> distances;
    if (method != Parameterization::UNIFORM) {
        distances.resize(std::max(width, height));
    }
    for (unsigned axis = 0; axis < 2; ++axis) {
        auto& values = result[axis];
        Initialize(values, method);
        if (method == Parameterization::UNIFORM) {
            continue;
        }
        const auto  lines = axis ? width : height;
        std::size_t used  = 0;
        for (std::size_t line = 0; line < lines; ++line) {
            const auto*  start = points.data() + (axis ? line : line * width);
            const double total =
                Chords(start, axis ? width : 1, std::span(distances).first(values.size()), method);
            if (!std::isfinite(total)) {
                return {};
            }
            if (total <= 1.e-7) {
                continue;
            }
            double length = 0.;
            for (std::size_t i = 1; i + 1 < values.size(); ++i) {
                length += distances[i];
                values[i] += length / total;
            }
            ++used;
        }
        if (!used) {
            return {};
        }
        for (std::size_t i = 1; i + 1 < values.size(); ++i) {
            values[i] /= double(used);
        }
    }
    return result;
}

}

/**
 * @brief Generates parameters for an ordered Cartesian polygon.
 * @param points Input sequence.
 * @param method Spacing rule.
 * @return Normalized stations when the rule determines every interior value.
 */
std::optional<std::vector<double>> CurveParameters(
    std::span<const glm::dvec3> points,
    Parameterization            method) {
    return SpaceCurve(points, method);
}

/**
 * @brief Generates parameters for a Cartesian grid.
 * @param points Input grid in U-fast order.
 * @param width U sample count.
 * @param height V sample count.
 * @param method Spacing rule.
 * @return Normalized stations along both directions when resolved.
 */
std::optional<std::array<std::vector<double>, 2>> SurfaceParameters(
    std::span<const glm::dvec3> points,
    std::size_t                 width,
    std::size_t                 height,
    Parameterization            method) {
    return SpaceGrid(points, width, height, method);
}

/**
 * @brief Generates parameters for an ordered homogeneous polygon.
 * @param points Input sequence.
 * @param method Spacing rule.
 * @return Normalized stations when the rule determines every interior value.
 */
std::optional<std::vector<double>> CurveParameters(
    std::span<const glm::dvec4> points,
    Parameterization            method) {
    return SpaceCurve(points, method);
}

/**
 * @brief Generates parameters for a homogeneous grid.
 * @param points Input grid in U-fast order.
 * @param width U sample count.
 * @param height V sample count.
 * @param method Spacing rule.
 * @return Normalized stations along both directions when resolved.
 */
std::optional<std::array<std::vector<double>, 2>> SurfaceParameters(
    std::span<const glm::dvec4> points,
    std::size_t                 width,
    std::size_t                 height,
    Parameterization            method) {
    return SpaceGrid(points, width, height, method);
}

}
