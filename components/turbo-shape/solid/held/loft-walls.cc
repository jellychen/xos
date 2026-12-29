/**
 * @file loft-walls.cc
 * @brief Joins corresponding profiles and extracts regular walls from a common skin.
 * @details Adapted from SMLib CreateByJoining and CreateSkinFromFaces. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "loft-walls.h"
#include "solid/curve/joints.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point   = glm::dvec3;
using Control = glm::dvec4;
using Index   = std::size_t;

/**
 * @brief Dehomogenizes a positive pole.
 * @param p Projective control.
 * @return Cartesian coordinates.
 */
Point Position(Control p) {
    return Point(p) / p.w;
}

/**
 * @brief Places and joins the spans in the traversal order of the planar face or open wire.
 * @param input One sketch in its own frame.
 * @param closed Receives the closure flag.
 * @return A single clamped profile on consecutive native intervals.
 */
std::optional<Curve> Composite(const LoftProfile& input, bool& closed) {
    if (input.chain_.empty() || input.chain_.size() > 1024) {
        return {};
    }
    unsigned           degree = 0;
    std::vector<Curve> parts;
    parts.reserve(input.chain_.size());
    for (const auto& segment : input.chain_) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        auto placed = SegCurve(segment, input.plane_);
        if (!placed) {
            return {};
        }
        // The reference constructs line segments from their start and displacement.
        const auto* line = std::get_if<SpatialLine>(&*placed);
        auto        next = line ? Curve::LineFromVector(line->front(), line->back() - line->front())
                                : SegmentSpline(std::move(*placed));
        if (!next) {
            return {};
        }
        if (!parts.empty() && !(glm::distance(
                                    Position(parts.back().Controls().back()),
                                    Position(next->Controls().front())) <= 1.e-6)) {
            return {};
        }
        degree = std::max(degree, next->Space().Degree());
        parts.push_back(std::move(*next));
    }
    closed = glm::distance(
                 Position(parts.front().Controls().front()),
                 Position(parts.back().Controls().back())) <= 1.e-6;
    if (parts.size() == 1 &&
        std::ranges::all_of(parts.front().Controls(), [](auto p) { return p.w == 1.; })) {
        return std::move(parts.front());
    }
    if (closed) {
        std::rotate(parts.begin(), parts.end() - 1, parts.end());
    }
    std::vector<double>  knots;
    std::vector<Control> poles;
    poles.reserve(parts.size() * degree + 1);
    knots.reserve(parts.size() * degree + degree + 2);
    for (auto& part : parts) {
        if (part.Space().Degree() != degree) {
            auto elevated = ElevateDegree(part, degree);
            if (!elevated) {
                return {};
            }
            part = std::move(*elevated);
        }
        const auto local  = part.Space().Knots();
        const auto offset = knots.empty() ? 0. : knots.back() - local.front();
        if (knots.empty()) {
            knots.assign(degree + 1, local.front());
        }
        for (auto t : local.subspan(degree + 1, local.size() - degree - 2)) {
            knots.push_back(t + offset);
        }
        const auto row   = part.Controls();
        const auto scale = poles.empty() ? 1. : poles.back().w / row.front().w;
        for (auto h : row.subspan(poles.empty() ? 0 : 1)) {
            poles.emplace_back(Point(h) * (1. / h.w), h.w * scale);
        }
    }
    const double end = knots.back();
    knots.push_back(end);
    auto basis = Basis::Adopt(degree, std::move(knots));
    if (!basis) {
        return {};
    }
    return Curve::FromEuclidean(std::move(*basis), std::move(poles));
}

/**
 * @brief Applies the C1 and G2 thresholds used to decide a split at G1.
 * @param iso Cross-curve sampled on the opposite axis.
 * @param t Internal knot.
 * @return True when the joint has at most first-order geometric continuity.
 */
bool Crease(const Curve& iso, double t) {
    const auto left = iso.Jet(t, 2, true), right = iso.Jet(t, 2, false);
    if (!left || !right) {
        return true;
    }
    const auto largest = [](Point v) {
        return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    };
    const auto& a = (*left)[1];
    const auto& b = (*right)[1];
    if (glm::distance((*left)[0], (*right)[0]) >
            1.e-12 * (1. + std::max(largest((*left)[0]), largest((*right)[0]))) ||
        glm::length(a) < 1.e-12 * (1. + largest(a)) ||
        glm::length(b) < 1.e-12 * (1. + largest(b))) {
        return true;
    }
    const auto x = glm::normalize(a), y = glm::normalize(b);
    if (std::atan2(glm::length(glm::cross(x, y)), glm::dot(x, y)) > std::numbers::pi / 360.) {
        return true;
    }
    if (glm::distance(a, b) < 1.e-6 * (1. + std::max(largest(a), largest(b)))) {
        return false;
    }
    return std::abs(glm::length((*left)[2]) - glm::length((*right)[2])) > 1.e-7;
}

/**
 * @brief Collects full-multiplicity joins using the reference's isocurve sample locations.
 * @param surface Untrimmed common support.
 * @param axis Axis whose knots are being classified.
 * @param cuts Receives the first control at each hard joint.
 * @return False on unavailable limits or cancellation.
 */
bool Cuts(const Surface& surface, unsigned axis, std::vector<Index>& cuts) {
    const auto& basis = surface.ControlNet()->basis_;
    const auto  step  = basis[axis].Degree();
    const auto  m     = basis[axis].Count();
    if (m <= step + 1 || (!axis && step > 1)) {
        return true;
    }
    const auto          knots = basis[axis].Knots();
    std::vector<double> samples;
    std::ranges::unique_copy(basis[1 - axis].Knots(), std::back_inserter(samples));
    const auto a = samples.front(), b = samples.back();
    if (samples.size() == 2) {
        samples.push_back(.5 * (a + b));
    } else if (samples.size() > 5) {
        samples = {a, a + .345 * (b - a), .5 * (a + b), a + .845 * (b - a), b};
    }
    std::vector<unsigned char> split(m);
    Index                      remaining = (m - 1) / step - 1;
    for (const auto t : samples) {
        if (!remaining) {
            break;
        }
        auto iso = surface.IsoCurve(1 - axis, t);
        if (!iso || WorkScope::Cancelled()) {
            return false;
        }
        for (Index j = step; j + 1 < m; j += step) {
            if (!split[j] && Crease(*iso, knots[j + step])) {
                split[j] = 1;
                --remaining;
            }
        }
    }
    for (Index j = step; j + 1 < m; j += step) {
        if (split[j]) {
            cuts.push_back(j);
        }
    }
    return true;
}

/**
 * @brief Certifies an ordered family of planar cross sections over the whole parameter range.
 * @details Common V weights keep each U station planar. Positive axial differences make
 * different stations disjoint. A common direction per Bezier span proves injectivity.
 * Separating the projected hulls at every U control station also separates their convex
 * combinations. Adjacent spans may share their endpoint alone.
 * @param net Common, untrimmed tensor.
 * @param normal Direction from the first plane to the last.
 * @param closed Whether the outer rails must coincide.
 * @param tolerance Receives the coordinate error allowance for joining identical rails.
 * @return False for a fold, a crossing or an inconclusive bound.
 */
bool Ordered(const Tensor& net, Point normal, bool closed, double& tolerance) {
    const auto  n = net.basis_[0].Count(), m = net.basis_[1].Count();
    const Index degree = net.basis_[1].Degree();
    const auto  spans  = (m - 1) / degree;
    if (!spans || spans * degree + 1 != m || (closed && spans < 3) ||
        spans * spans * n * degree > 16000000) {
        return false;
    }
    const auto knots = net.basis_[1].Knots();
    for (Index j = degree; j + 1 < m; j += degree) {
        if (knots[j + 1] != knots[j + degree]) {
            return false;
        }
    }
    double magnitude = 1.;
    for (const auto h : net.controls_) {
        const auto p = Position(h);
        if (!Finite(p)) {
            return false;
        }
        magnitude = std::max({magnitude, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    }
    tolerance          = 512. * std::numeric_limits<double>::epsilon() * magnitude;
    const auto at      = [&](Index i, Index j) { return Position(net.controls_[j * n + i]); };
    const auto planar  = [&](Point v) { return v - glm::dot(v, normal) * normal; };
    double     minimum = std::numeric_limits<double>::max(), speed = 0.;
    for (Index i = 0; i < n; ++i) {
        const auto origin = at(i, 0);
        if (closed && glm::distance(origin, at(i, m - 1)) > tolerance) {
            return false;
        }
        for (Index j = 0; j < m; ++j) {
            const auto w = net.controls_[j * n].w;
            if (std::abs(net.controls_[j * n + i].w - w) >
                    512. * std::numeric_limits<double>::epsilon() * w ||
                std::abs(glm::dot(at(i, j) - origin, normal)) > tolerance) {
                return false;
            }
            if (i) {
                const auto d = at(i, j) - at(i - 1, j);
                minimum      = std::min(minimum, glm::dot(d, normal));
                speed        = std::max(speed, glm::length(d));
            }
        }
    }
    if (!(minimum > 16. * tolerance)) {
        return false;
    }
    const auto         margin = 16. * tolerance * (1. + speed / minimum);
    std::vector<Point> directions(spans);
    for (Index s = 0; s < spans; ++s) {
        const auto first = s * degree;
        const auto delta = planar(at(0, first + degree) - at(0, first));
        if (!(glm::length(delta) > margin)) {
            return false;
        }
        directions[s] = glm::normalize(delta);
        for (Index i = 0; i < n; ++i) {
            for (Index j = first; j < first + degree; ++j) {
                if (!(glm::dot(at(i, j + 1) - at(i, j), directions[s]) > margin)) {
                    return false;
                }
            }
        }
    }
    for (Index a = 0; a < spans; ++a) {
        if (WorkScope::Cancelled()) {
            return false;
        }
        for (Index b = a + 1; b < spans; ++b) {
            const bool wrap = closed && !a && b + 1 == spans;
            const auto left = (wrap ? b : a) * degree, right = (wrap ? a : b) * degree;
            const bool shared    = wrap || b == a + 1;
            const auto separated = [&](Point direction) {
                const auto length = glm::length(direction);
                if (!(length > 0.)) {
                    return false;
                }
                direction /= length;
                for (Index i = 0; i < n; ++i) {
                    const auto base = at(i, left + degree);
                    double     hi = shared ? -margin : 0., lo = std::numeric_limits<double>::max();
                    for (Index k = 0; k < degree; ++k) {
                        hi = std::max(hi, glm::dot(at(i, left + k) - base, direction));
                        lo = std::min(lo, glm::dot(at(i, right + degree - k) - base, direction));
                    }
                    if (shared) {
                        if (hi > -margin || lo < margin) {
                            return false;
                        }
                    } else if (!(std::min(lo, glm::dot(at(i, right) - base, direction)) - hi >
                                 margin)) {
                        return false;
                    }
                }
                return true;
            };
            if (shared) {
                if (!separated(directions[a] + directions[b])) {
                    return false;
                }
                continue;
            }
            const auto delta =
                planar(at(0, right) + at(0, right + degree) - at(0, left) - at(0, left + degree));
            if (!separated(delta)) {
                const auto x = glm::cross(normal, directions[a]),
                           y = glm::cross(normal, directions[b]);
                if (!separated(x) && !separated(-x) && !separated(y) && !separated(-y)) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Clamps the end knots of a subspace bounded by original C0 joins.
 * @param source Original spline space.
 * @param first First control, inclusive.
 * @param last Last control, inclusive.
 * @return Original native interval with two clamped boundaries.
 */
std::optional<Basis> Restrict(const Basis& source, Index first, Index last) {
    const auto          degree = source.Degree();
    const auto          knots  = source.Knots();
    std::vector<double> local(knots.begin() + first, knots.begin() + last + degree + 2);
    local.front() = knots[first + degree];
    local.back()  = knots[last + 1];
    return Basis::Adopt(degree, std::move(local));
}
}

/**
 * @brief Fits one shared tensor, certifies its sections and extracts the wall rectangles.
 * @param sections Ordered sketch profiles.
 * @param degree Requested degree along U.
 * @return True if the entire support can be published.
 */
bool LoftWalls::Build(std::span<const LoftProfile> sections, unsigned degree) {
    if (sections.size() < 2 || sections.size() > 50 || !degree || degree > 3) {
        return false;
    }
    std::vector<Curve> profiles;
    profiles.reserve(sections.size());
    const auto& plane  = sections.front().plane_;
    auto        normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
    if (glm::dot(normal, sections.back().plane_.origin_ - plane.origin_) < 0.) {
        normal = -normal;
    }
    const auto width = sections.front().chain_.size();
    for (const auto& input : sections) {
        bool closed = false;
        if (input.chain_.size() != width || WorkScope::Cancelled()) {
            return false;
        }
        auto profile = Composite(input, closed);
        if (!profile || (!profiles.empty() && closed_ != closed)) {
            return false;
        }
        closed_ = closed;
        profiles.push_back(std::move(*profile));
    }
    auto        skin = Surface::SkinNurbs(profiles, degree);
    const auto* net  = skin.ControlNet();
    if (!net || !Ordered(*net, normal, closed_, tolerance_)) {
        return false;
    }
    const auto         n = net->basis_[0].Count(), m = net->basis_[1].Count();
    const auto         step = net->basis_[1].Degree();
    std::vector<Index> u{0}, v{0};
    if (!Cuts(skin, 0, u) || !Cuts(skin, 1, v)) {
        return false;
    }
    u.push_back(n - 1);
    // A smooth periodic wall cannot be sewn to itself. Retain real span boundaries.
    if (closed_ && v.size() < 3) {
        v.resize(1);
        for (Index j = step; j + 1 < m; j += step) {
            v.push_back(j);
        }
    }
    v.push_back(m - 1);
    const auto knots = net->basis_[1].Knots();
    for (Index j = 0; j + 1 < v.size(); ++j) {
        const auto source = std::min(width - 1, Index(std::floor(knots[v[j] + step])));
        sources_.push_back(unsigned(closed_ ? (source + width - 1) % width : source));
    }
    if (u.size() == 2 && v.size() == 2) {
        faces_.push_back(std::move(skin));
        return true;
    }
    faces_.reserve((u.size() - 1) * (v.size() - 1));
    for (Index i = 1; i < u.size(); ++i) {
        const auto along = Restrict(net->basis_[0], u[i - 1], u[i]);
        if (!along) {
            return false;
        }
        for (Index j = 1; j < v.size(); ++j) {
            if (WorkScope::Cancelled()) {
                return false;
            }
            auto across = Restrict(net->basis_[1], v[j - 1], v[j]);
            if (!across) {
                return false;
            }
            std::vector<Control> block;
            block.reserve(along->Count() * across->Count());
            for (auto row = v[j - 1]; row <= v[j]; ++row) {
                const auto begin = net->controls_.begin() + n * row + u[i - 1];
                block.insert(block.end(), begin, begin + along->Count());
            }
            auto wall = Surface::Nurbs(Tensor{
                {*along, std::move(*across)},
                std::move(block)
            });
            if (!wall) {
                return false;
            }
            faces_.push_back(std::move(wall));
        }
    }
    return true;
}
}
