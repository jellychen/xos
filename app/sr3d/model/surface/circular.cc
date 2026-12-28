#include "circular.h"
#include "exact.h"
#include "solid/sketch/arc.h"
#include <numbers>

namespace XOS::Sr3d::Detail {
namespace {
using P                    = glm::dvec3;
using T                    = SurfaceTool;
constexpr double turn      = 2. * std::numbers::pi;
constexpr double minLength = 1.e-5;

// Resolve three spatial picks in an orthonormal chord frame. Orient it consistently
// with the support so crossing the chord reverses the sign of the sweep.
std::optional<SketchPlane> ChordPlane(P first, P last, P cursor, bool fallback) {
    auto chord = last - first;
    if (!(glm::length(chord) >= minLength)) {
        return {};
    }
    auto u = glm::normalize(chord);
    auto n = glm::cross(u, cursor - first);
    if (glm::length(n) < 1.e-9 && fallback) {
        auto ref = std::abs(u.z) < .9999 ? P(0, 0, 1) : P(0, 1, 0);
        n        = ref - glm::dot(ref, u) * u;
    }
    if (!(glm::length(n) > 1.e-10)) {
        return {};
    }
    n = glm::normalize(n);
    if (n.z < 0.) {
        n = -n;
    }
    return FreePlane({first, u, glm::cross(n, u)});
}
}

std::optional<P> ConstrainCircular(
    P                     first,
    P                     last,
    P                     cursor,
    std::optional<double> radius,
    std::optional<double> angle) {
    auto frame = ChordPlane(first, last, cursor, true);
    if (!frame) {
        return {};
    }
    auto p = CAD::ArcThirdPoint({}, frame->Local(last), frame->Local(cursor), radius, angle);
    return p ? std::optional{frame->Point(*p)} : std::nullopt;
}

std::optional<CircularPath> SolveCircular(T tool, std::span<const P> points, bool flip, bool tilt) {
    if (!CircularTool(tool) || points.size() != CircularClicks(tool) ||
        (flip && !CanFlipArc(tool)) || (tilt && !CanTiltCircle(tool))) {
        return {};
    }
    for (auto p : points) {
        if (!(glm::length(p) <= 1.e6)) {
            return {};
        }
    }
    const auto a = points[0], b = points[1];
    if (!(glm::distance(a, b) >= minLength)) {
        return {};
    }
    CircularPath result{
        a, b - a, {0, 0, 1},
            turn
    };
    if (CanTiltCircle(tool)) {
        if (tool == T::DIAMETER_CIRCLE) {
            result.center_ = .5 * (a + b);
            result.radial_ = a - result.center_;
        }
        // A spatial diameter defines the least tilted plane containing it.
        // V rotates this plane by a quarter turn around the same diameter.
        auto u = glm::normalize(result.radial_);
        auto v = glm::cross(P(0, 0, 1), u);
        if (glm::length(v) < 1.e-10) {
            v = glm::cross(P(0, 1, 0), u);
        }
        v              = glm::normalize(v);
        result.normal_ = tilt ? v : glm::normalize(glm::cross(u, v));
    } else if (tool == T::THREE_ARC || tool == T::THREE_CIRCLE) {
        const auto c = points[2];
        if (glm::distance(c, a) < minLength || glm::distance(c, b) < minLength) {
            return {};
        }
        auto frame = ChordPlane(a, b, c, false);
        if (!frame) {
            return {};
        }
        auto arc = CAD::ThreePointCircle({}, frame->Local(b), frame->Local(c));
        if (!arc) {
            return {};
        }
        result.center_ = frame->Point(arc->center_);
        result.radial_ = a - result.center_;
        result.normal_ = frame->normal_;
        if (tool == T::THREE_ARC) {
            // atan2 preserves the exact end direction near a semicircle, where
            // recovering the turn by asin(chord / diameter) is ill-conditioned.
            auto   v     = b - result.center_;
            double theta = std::atan2(
                glm::dot(glm::cross(result.radial_, v), result.normal_),
                glm::dot(result.radial_, v));
            if (theta * arc->sweep_ < 0.) {
                theta += std::copysign(turn, arc->sweep_);
            }
            result.sweep_ = theta;
        }
    } else {
        auto finish = points.back();
        if (tool == T::TANGENT_ARC) {
            if (glm::length(a) > 1.e-8 || std::abs(b.z) > 1.e-8) {
                return {};
            }
            auto circle = CAD::TangentArcCenter({}, glm::dvec2(b), {1., 0.});
            if (!circle) {
                return {};
            }
            result.center_ = {circle->center_, 0.};
            result.radial_ = a - result.center_;
        } else if (std::abs(b.z - a.z) > 1.e-8 || std::abs(finish.z - a.z) > 1.e-8) {
            return {};
        }
        auto v = finish - result.center_;
        if (!(glm::length(v) >= minLength)) {
            return {};
        }
        result.sweep_ = std::atan2(glm::cross(result.radial_, v).z, glm::dot(result.radial_, v));
        if (std::abs(result.sweep_) < 1.e-10) {
            return {};
        }
        if (flip) {
            result.sweep_ -= std::copysign(turn, result.sweep_);
        }
    }
    const double radius = glm::length(result.radial_);
    if (!(radius >= minLength && radius <= 1.e6 && glm::length(result.center_) <= 2.e6 &&
          std::abs(result.sweep_) * radius >= minLength && std::abs(result.sweep_) <= turn) ||
        (!FullCircle(tool) && glm::distance(result.At(0), result.At(1)) < minLength)) {
        return {};
    }
    return result;
}

std::optional<PlaneFrame> TangentSupport(const SurfaceModel& model, uint32_t id, double parameter) {
    if (!model.exact_ || id >= model.exact_->curves_.size() || id >= model.sections_.size() ||
        !(parameter >= 0. && parameter <= 1.)) {
        return {};
    }
    const auto& curve = model.exact_->curves_[id];
    auto        range = curve.Space().Range();
    auto        jet   = curve.Jet(std::lerp(range.x, range.y, parameter), 1, parameter == 1.);
    if (!jet || !(glm::length((*jet)[1]) > 1.e-10)) {
        return {};
    }
    const auto tangent = glm::normalize((*jet)[1]);
    auto       side    = glm::cross(model.sections_[id].plane_.normal_, tangent);
    if (!(glm::length(side) > 1.e-8)) {
        return {};
    }
    PlaneFrame frame{(*jet)[0], tangent, glm::normalize(side)};
    return frame.Valid() ? std::optional{frame} : std::nullopt;
}
}
