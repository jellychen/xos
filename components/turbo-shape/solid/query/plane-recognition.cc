/**
 * @file plane-recognition.cc
 * @brief Tests the SMLib analytic plane criteria on the original tensor net.
 * @details Adapted from SmPlane, SmAxis2Placement and SmSurface. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "plane-recognition.h"
#include "vector-angle.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/surface/tensor-evaluator.h"

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Computes the coordinate magnitude used for spatial tolerances.
 * @param p Point in model units.
 * @return Maximum absolute component.
 */
double Magnitude(glm::dvec3 p) noexcept {
    return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
}

/**
 * @brief Tests the two first derivatives before constructing an axis placement.
 * @param jet Derivatives at a domain corner.
 * @param tolerance Strict angular threshold in radians.
 * @return True for nonzero perpendicular tangents within the threshold.
 */
bool Orthogonal(const SurfaceJet& jet, double tolerance) noexcept {
    return glm::dot(jet.du_, jet.du_) > 1.e-24 && glm::dot(jet.dv_, jet.dv_) > 1.e-24 &&
           std::abs(Detail::VectorAngle(jet.du_, jet.dv_) - std::numbers::pi / 2.) < tolerance;
}

/**
 * @brief Folds opposite normals into the same angular test.
 * @param a Normal at the lower corner.
 * @param b Normal at another parameter.
 * @param tolerance Strict angular threshold in radians.
 * @return True for nonzero parallel or antiparallel normals.
 */
bool Parallel(glm::dvec3 a, glm::dvec3 b, double tolerance) noexcept {
    if (!(glm::dot(a, a) > 1.e-24 && glm::dot(b, b) > 1.e-24)) {
        return false;
    }
    const auto angle = Detail::VectorAngle(a, b);
    return (angle > std::numbers::pi / 2. ? std::numbers::pi - angle : angle) < tolerance;
}

/**
 * @brief Computes the regular and rescaled normal branches of EvaluateNormal.
 * @param jet Point and first derivatives at the interior test site.
 * @return Unit normal or no value when a singular neighbourhood would be needed.
 */
std::optional<glm::dvec3> InteriorNormal(const SurfaceJet& jet) noexcept {
    auto   normal = glm::cross(jet.du_, jet.dv_);
    double length = glm::length(normal);
    if (length <= 1.e-8) {
        /*
         * A small raw product can come from the parameter scales alone.
         * Retry with each reliable derivative normalized separately.
         */
        const double limit = 10. * 1.e-12 * (1. + Magnitude(jet.point_));
        const double u = glm::length(jet.du_), v = glm::length(jet.dv_);
        if (!(u > limit && v > limit && 1. > limit)) {
            return {};
        }
        normal = glm::cross(jet.du_ / u, jet.dv_ / v);
        length = glm::length(normal);
    }
    if (!(length > 1.e-8 && std::isfinite(length))) {
        return {};
    }
    return normal / length;
}

}

/**
 * @brief Reconstructs the analytic placement and verifies its native parameterization.
 * @param surface Original weighted tensor patch.
 * @param angleScale Multiplier of the angular threshold only.
 * @return Sampled plane match with separate unit axes and parameter scales.
 */
std::optional<ParametricPlane> RecognizePlane(const Surface& surface, double angleScale) noexcept {
    const auto* net = surface.ControlNet();
    if (!net || !(angleScale >= 0. && std::isfinite(angleScale))) {
        return {};
    }

    /*
     * Use the natural domain directly, even at a closed seam. Keep one evaluator
     * for all derivative calls so a shared knot span only unpacks its poles once.
     */
    const auto              u = net->basis_[0].Range(), v = net->basis_[1].Range();
    const glm::dvec2        span{u.y - u.x, v.y - v.x};
    const auto              tolerance = angleScale * .0001 * (std::numbers::pi / 180.);
    Detail::TensorEvaluator evaluator(*net);
    const auto              upper = evaluator.Evaluate(u.y, v.y, false);
    if (!upper || !Orthogonal(*upper, tolerance)) {
        return {};
    }
    const double distance = 1.e-6 * (1. + Magnitude(upper->point_));
    const auto   lower    = evaluator.Evaluate(u.x, v.x, false);
    if (!lower || !Orthogonal(*lower, tolerance)) {
        return {};
    }
    const auto normal = glm::cross(lower->du_, lower->dv_);
    if (!Parallel(normal, glm::cross(upper->du_, upper->dv_), tolerance)) {
        return {};
    }

    const auto middle   = evaluator.Evaluate(u.x + .45 * span.x, v.x + .56 * span.y, false);
    const auto interior = middle ? InteriorNormal(*middle) : std::nullopt;
    if (!interior || !Parallel(normal, *interior, tolerance)) {
        return {};
    }

    /*
     * Translate to UV zero before the orthogonality correction. Reordering these
     * products changes the returned origin for shifted parameter intervals.
     */
    const glm::dvec2 scale{glm::length(lower->du_), glm::length(lower->dv_)};
    const auto       x      = lower->du_ / scale.x;
    auto             y      = lower->dv_ / scale.y;
    const auto       origin = lower->point_ - u.x * x * scale.x - v.x * y * scale.y;
    if (std::abs(glm::dot(x, y)) > 1.e-12) {
        y = glm::cross(glm::cross(x, y), x);
        y /= glm::length(y);
    }
    if (!Detail::Finite(origin) || !Detail::Finite(x) || !Detail::Finite(y)) {
        return {};
    }

    /*
     * These are the ten normalized verification sites of IsNurbSurfacePlane.
     * The last site must use the exact upper knot, including for shifted domains.
     */
    constexpr std::array<glm::dvec2, 10> kSites{
        {{.3, .4},
         {.2, .1},
         {.6, .4},
         {.7, .7},
         {.8, .9},
         {.4, .6},
         {.9, .2},
         {.6, .1},
         {.1, .8},
         {1., 0.}}
    };
    for (const auto site : kSites) {
        const glm::dvec2 uv{
            site.x == 1. ? u.y : u.x + site.x * span.x, site.y == 0. ? v.x : v.x + site.y * span.y};
        glm::dvec3 point;
        if (!evaluator.Position(uv, point)) {
            return {};
        }
        const auto delta = point - (origin + uv.x * scale.x * x + uv.y * scale.y * y);
        if (!(glm::dot(delta, delta) <= distance * distance)) {
            return {};
        }
    }

    /*
     * Reparameterize multiplies by the old interval then divides by the new
     * interval, even when the two domains coincide.
     */
    const auto speed = scale * span / span;
    if (!(speed.x > 0. && speed.y > 0. && std::isfinite(speed.x) && std::isfinite(speed.y))) {
        return {};
    }
    return ParametricPlane{
        {origin, x, y},
        speed
    };
}

}
