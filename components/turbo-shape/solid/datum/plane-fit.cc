/**
 * @file plane-fit.cc
 * @brief Classifies point sets with fixed-size Jacobi workspaces.
 * @details Adapted from NVIDIA SmGeomUtility.cpp and SmMatrix.cpp. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "plane-fit.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point  = glm::dvec3;
using Matrix = std::array<Point, 3>;

/**
 * @brief Numerical zero in the original Jacobi and normalization tests.
 */
constexpr double kZero = 1.e-12;

/**
 * @brief Extracts one sorted unit vector using SmMatrix's rotation and tie order.
 * @param a Upper triangle of a symmetric matrix, consumed in place.
 * @param column Zero for a plane normal or two for a line direction.
 * @return Selected eigenvector or no value if iteration or arithmetic fails.
 */
std::optional<Point> Principal(Matrix& a, int column) noexcept {
    /*
     * Keep vectors in columns and use the same separate diagonal and
     * accumulated correction as EigenSystemJacobiSolver.
     */
    Matrix vectors{Point(1., 0., 0.), Point(0., 1., 0.), Point(0., 0., 1.)};
    Point  base(a[0][0], a[1][1], a[2][2]);
    for (int sweep = 0; sweep < 50; ++sweep) {
        const double sum = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
        if (!std::isfinite(sum) || !Detail::Finite(base)) {
            return {};
        }
        if (sum < kZero) {
            /*
             * Use strict selection so ties keep the original column permutations.
             */
            for (int i = 0; i < 2; ++i) {
                int least = i;
                for (int j = i + 1; j < 3; ++j) {
                    if (base[j] < base[least]) {
                        least = j;
                    }
                }
                if (least != i) {
                    std::swap(base[i], base[least]);
                    std::swap(vectors[i], vectors[least]);
                }
            }
            Point        direction = vectors[column];
            const double square    = glm::dot(direction, direction);
            if (square < kZero * kZero) {
                return Point(0., 0., 1.);
            }
            if (std::abs(square - 1.) > kZero * kZero) {
                direction /= std::sqrt(square);
            }
            return Detail::Finite(direction) ? std::optional(direction) : std::nullopt;
        }

        const double threshold = sweep < 3 ? .2 * sum / 9. : 0.;
        Point        diagonal  = base, correction(0.);
        for (int i = 0; i < 2; ++i) {
            for (int j = i + 1; j < 3; ++j) {
                double&      cross      = a[i][j];
                const double weight     = 100. * std::abs(cross);
                const auto   negligible = [weight](double value) {
                    const double magnitude = std::abs(value);
                    return std::abs((magnitude + weight) - magnitude) <= kZero;
                };
                if (sweep >= 3 && negligible(diagonal[i]) && negligible(diagonal[j])) {
                    cross = 0.;
                    continue;
                }
                if (std::abs(cross) <= threshold) {
                    continue;
                }
                const double gap = diagonal[j] - diagonal[i];
                double       tangent;
                if (negligible(gap)) {
                    tangent = cross / gap;
                } else {
                    const double theta = gap / 2. / cross;
                    tangent            = 1. / (std::abs(theta) + std::sqrt(1. + theta * theta));
                    if (theta < 0.) {
                        tangent = -tangent;
                    }
                }
                const double cosine = 1. / std::sqrt(1. + tangent * tangent);
                const double sine = tangent * cosine, tau = sine / (1. + cosine);
                const double step = tangent * cross;
                correction[i] -= step;
                correction[j] += step;
                diagonal[i] -= step;
                diagonal[j] += step;
                cross = 0.;

                /*
                 * A 3x3 rotation touches exactly one other pair of upper entries.
                 */
                const auto rotate = [sine, tau](double& x, double& y) {
                    const double u = x, v = y;
                    x = u - sine * (v + u * tau);
                    y = v + sine * (u - v * tau);
                };
                const int k = 3 - i - j;
                rotate(a[std::min(i, k)][std::max(i, k)], a[std::min(j, k)][std::max(j, k)]);
                for (int row = 0; row < 3; ++row) {
                    rotate(vectors[i][row], vectors[j][row]);
                }
            }
        }
        base += correction;
    }
    return {};
}

}

/**
 * @brief Fits a center, line and plane in the same order as smgu_BestFitPlaneToPoints.
 * @param points Samples in native accumulation order.
 * @param tolerance Nonnegative classification threshold.
 * @return Full diagnostics or no value for invalid input or arithmetic failure.
 */
std::optional<PlaneFit> FitPointSet(std::span<const Point> points, double tolerance) noexcept {
    if (!(tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }
    PlaneFit fit;
    if (points.empty()) {
        return fit;
    }
    for (const auto& p : points) {
        if (!Detail::Finite(p)) {
            return {};
        }
        fit.point_ += p;
    }
    if (!Detail::Finite(fit.point_)) {
        return {};
    }
    fit.type_ = PointSetType::POINT;
    if (points.size() == 1) {
        fit.point_ = points.front();
        return fit;
    }

    /*
     * SmVector3d division leaves all components unchanged when its
     * denominator is negligible compared with each of them.
     */
    const double count  = double(points.size());
    const auto   center = glm::abs(fit.point_);
    if (count > kZero * std::min({center.x, center.y, center.z})) {
        fit.point_ /= count;
    }

    /*
     * Fuse the radius and moment scans without regrouping any sums.
     * Both covariance matrices use only the upper triangle.
     */
    Matrix moment{};
    double radiusSquared = 0., trace = 0.;
    for (const auto& p : points) {
        const Point  d       = p - fit.point_;
        const double squared = glm::dot(d, d);
        radiusSquared        = std::max(radiusSquared, squared);
        trace += squared;
        for (int i = 0; i < 3; ++i) {
            for (int j = i; j < 3; ++j) {
                moment[i][j] += d[i] * d[j];
            }
        }
    }
    fit.radius_ = std::sqrt(radiusSquared);
    if (!std::isfinite(fit.radius_)) {
        return {};
    }
    if (fit.radius_ <= tolerance) {
        return fit;
    }

    /*
     * Preserve the reference line matrix's off-diagonal signs.
     */
    Matrix line = moment;
    for (int i = 0; i < 3; ++i) {
        line[i][i] = trace - moment[i][i];
    }
    const auto direction = Principal(line, 2);
    if (!direction) {
        return {};
    }
    fit.normal_                = *direction;
    const double lengthSquared = glm::dot(*direction, *direction);
    for (const auto& p : points) {
        const double t = glm::dot(p - fit.point_, *direction) / lengthSquared;
        fit.gap_       = std::max(fit.gap_, glm::distance(fit.point_ + t * (*direction), p));
    }
    if (fit.gap_ <= tolerance) {
        fit.type_ = PointSetType::LINEAR;
        return fit;
    }
    const auto normal = Principal(moment, 0);
    if (!normal) {
        return {};
    }
    fit.normal_ = *normal;
    fit.gap_    = 0.;
    for (const auto& p : points) {
        fit.gap_ = std::max(fit.gap_, glm::dot(*normal, p - fit.point_));
    }
    fit.type_ = fit.gap_ <= tolerance ? PointSetType::PLANAR : PointSetType::SCATTERED;
    return fit;
}

/**
 * @brief Extracts a fitted plane when the reference classification supplies one.
 * @param points Finite model positions.
 * @param tolerance Nonnegative distance tolerance.
 * @return Plane fit or no value for invalid and lower-dimensional results.
 */
std::optional<PlaneFit> BestFitPlane(std::span<const Point> points, double tolerance) noexcept {
    const auto fit = FitPointSet(points, tolerance);
    return fit && fit->HasPlane() ? fit : std::nullopt;
}

}
