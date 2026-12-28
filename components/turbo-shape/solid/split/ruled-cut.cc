/**
 * @file ruled-cut.cc
 * @brief Retains rational section curves when recutting a ruled prism after STEP exchange.
 */

#include "ruled-cut.h"
#include "solid/curve/joints.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;

constexpr unsigned ClearanceDegree = 8;

/**
 * @brief Tightens the convex hull of both conics without changing their locus.
 * @param net Quadratic wall with two rows in the ruling direction.
 * @return A common elevated basis and both rows, or no certified representation.
 */
std::optional<Tensor> ElevateWall(const Tensor& net) {
    if (net.basis_[0].Degree() != 2 || net.basis_[0].Count() != 3) {
        return {};
    }
    const auto row = [&](std::size_t offset) -> std::optional<Curve> {
        const auto curve =
            Curve::Create(net.basis_[0], std::span(net.controls_).subspan(offset, 3));
        return curve ? ElevateDegree(*curve, ClearanceDegree) : std::nullopt;
    };
    const auto first = row(0), last = row(3);
    if (!first || !last) {
        return {};
    }
    Tensor wall{
        {first->Space(), net.basis_[1]},
        {}
    };
    wall.controls_.reserve(2 * first->Controls().size());
    for (const auto* curve : {&*first, &*last}) {
        const auto poles = curve->Controls();
        wall.controls_.insert(wall.controls_.end(), poles.begin(), poles.end());
    }
    return wall;
}

/**
 * @brief Projects the lower rim onto the tool along the common ruling.
 * @param net Two rows of homogeneous poles with matching weights.
 * @param plane Transverse tool.
 * @param normal Tool normal.
 * @param axis Unit vector pointing from the first row towards the second.
 * @param outside Set only for valid generators whose control hull fails clearance.
 * @return Section curve with the original basis and weights.
 */
std::optional<Curve>
SectionRim(const Tensor& net, const PlaneForm& plane, Point normal, Point axis, bool& outside) {
    outside            = false;
    bool         clear = true;
    const double slope = glm::dot(normal, axis);
    if (!(std::abs(slope) > 1.e-12)) {
        return {};
    }
    const auto              n = net.basis_[0].Count();
    std::vector<glm::dvec4> poles;
    poles.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto a = net.controls_[i], b = net.controls_[i + n];
        const auto span = Point(b) - Point(a);
        if (!(a.w > 0.) || a.w != b.w || glm::length(glm::cross(span, axis)) > 1.e-10 * a.w) {
            return {};
        }
        /*
         * A positive weight and strict interior travel at every pole bound
         * the complete cut between the two trims, including between knots.
         */
        const auto distance = glm::dot(normal, plane.origin_ * a.w - Point(a)) / slope;
        clear &= distance > 0. && distance < glm::dot(axis, span);
        poles.emplace_back(Point(a) + distance * axis, a.w);
    }
    outside = !clear;
    return clear ? Curve::Create(net.basis_[0], poles) : std::nullopt;
}

}

/**
 * @brief Preserves incidence by shortening every generator to the common section.
 * @param shell Immutable, fully bound input.
 * @param plane Tool with unit perpendicular axes.
 * @return Both candidates after independent patch validation.
 */
std::optional<BodyParts> SplitRuled(const Boundary& shell, const PlaneForm& plane) {
    const auto* geometry = shell.geometry_.get();
    const auto  count    = shell.faces_.size();
    if (!geometry || count < 5 || shell.loops_.size() != count ||
        shell.vertices_.size() != 2 * (count - 2) || shell.edges_.size() != 3 * (count - 2)) {
        return {};
    }
    const auto          normal = glm::cross(plane.du_, plane.dv_);
    std::vector<double> distances;
    distances.reserve(shell.vertices_.size());
    for (const auto p : shell.vertices_) {
        const double d = glm::dot(p - plane.origin_, normal);
        if (!std::isfinite(d) || d == 0.) {
            return {};
        }
        distances.push_back(d);
    }

    std::array<std::size_t, 2> caps{count, count};
    std::size_t                wall = count;
    std::vector<TrimmedFace>   faces(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& source = shell.faces_[i];
        if (source.size_ != 1 || geometry->Band(i)) {
            return {};
        }
        const auto& loop = shell.loops_[source.first_];
        auto&       face = faces[i];
        face.surface_    = geometry->surfaces_[i];
        face.reversed_   = geometry->reversed_[i];
        face.outer_.reserve(loop.size_);
        unsigned sides = 0;
        for (unsigned j = 0; j < loop.size_; ++j) {
            const auto vertex = shell.uses_[loop.first_ + j].vertex_;
            sides |= distances[vertex] > 0. ? 2u : 1u;
            face.outer_.push_back(vertex);
        }
        if (sides != 3) {
            const auto side = sides == 2;
            if (caps[side] != count || loop.size_ != count - 2) {
                return {};
            }
            caps[side] = i;
        } else if (loop.size_ != 4) {
            return {};
        }
        if (!std::get_if<PlaneForm>(face.surface_.Form())) {
            if (wall != count || sides != 3) {
                return {};
            }
            wall = i;
        }
    }
    if (wall == count || caps[0] == count || caps[1] == count) {
        return {};
    }
    const auto* net = geometry->surfaces_[wall].ControlNet();
    if (!net || net->basis_[1].Degree() != 1 || net->basis_[1].Count() != 2) {
        return {};
    }
    auto       width     = net->basis_[0].Count();
    const auto direction = Point(net->controls_[width]) - Point(net->controls_[0]);
    if (!(glm::length(direction) > 0.)) {
        return {};
    }
    const auto            axis    = glm::normalize(direction);
    bool                  outside = false;
    auto                  rim     = SectionRim(*net, plane, normal, axis, outside);
    std::optional<Tensor> elevated;
    if (outside) {
        elevated = ElevateWall(*net);
        if (!elevated) {
            return {};
        }
        net   = &*elevated;
        width = net->basis_[0].Count();
        rim   = SectionRim(*net, plane, normal, axis, outside);
    }
    if (!rim) {
        return {};
    }

    /* Each original vertex must be paired by exactly one straight crossing. */
    auto                       back = shell.vertices_, front = shell.vertices_;
    std::vector<unsigned char> paired(back.size());
    std::vector<CurveEdge>     curves;
    curves.reserve(2);
    for (unsigned i = 0; i < shell.edges_.size(); ++i) {
        const auto  edge = shell.edges_[i];
        auto        a = shell.uses_[edge.x].vertex_, b = shell.uses_[edge.y].vertex_;
        const auto& curve = geometry->curves_[i];
        if (curve && curve->Controls().size() == 2 &&
            (curve->Space().Degree() != 1 ||
             !(curve->Controls()[0].w > 0. && curve->Controls()[1].w > 0.))) {
            return {};
        }
        if (curve && curve->Controls().size() != 2) {
            if ((distances[a] > 0.) != (distances[b] > 0.) ||
                std::min(geometry->sides_[edge.x], geometry->sides_[edge.y]) > 1) {
                return {};
            }
            if (elevated) {
                auto trim = ElevateDegree(*curve, ClearanceDegree);
                if (!trim) {
                    return {};
                }
                curves.push_back({
                    {a, b},
                    std::move(*trim)
                });
            } else {
                curves.push_back({
                    {a, b},
                    *curve
                });
            }
        } else if ((distances[a] > 0.) != (distances[b] > 0.)) {
            if (paired[a] || paired[b]) {
                return {};
            }
            paired[a] = paired[b] = 1;
            if (distances[a] > 0.) {
                std::swap(a, b);
            }
            const auto span = shell.vertices_[b] - shell.vertices_[a];
            if (glm::length(glm::cross(span, axis)) > 1.e-10) {
                return {};
            }
            const double fraction = distances[a] / (distances[a] - distances[b]);
            back[b] = front[a] = shell.vertices_[a] + fraction * span;
        }
    }
    if (curves.size() != 2 || std::ranges::find(paired, 0) != paired.end() ||
        (distances[curves[0].vertices_.x] > 0.) == (distances[curves[1].vertices_.x] > 0.)) {
        return {};
    }

    const auto half = [&](bool positive) -> Body {
        const auto& points       = positive ? front : back;
        const auto  removed      = caps[!positive];
        faces[removed].surface_  = Surface::Plane(plane);
        faces[removed].reversed_ = positive;
        const bool replaceFirst  = positive == (glm::dot(normal, axis) > 0.);
        auto       controls      = net->controls_;
        std::ranges::copy(rim->Controls(), controls.begin() + (replaceFirst ? 0 : width));
        faces[wall].surface_ = Surface::Nurbs(Tensor{net->basis_, std::move(controls)});
        if (!faces[wall].surface_) {
            return {};
        }
        auto edges = curves;
        for (auto& edge : edges) {
            auto& ends = edge.vertices_;
            if ((distances[ends.x] > 0.) == positive) {
                continue;
            }
            edge.curve_      = *rim;
            const auto start = Point(rim->Controls().front()) / rim->Controls().front().w;
            if (glm::distance(start, points[ends.x]) > glm::distance(start, points[ends.y])) {
                std::swap(ends.x, ends.y);
            }
        }
        return Body::FromPatches(points, faces, edges);
    };
    auto negative = half(false);
    if (!negative) {
        return {};
    }
    faces[caps[1]].surface_  = geometry->surfaces_[caps[1]];
    faces[caps[1]].reversed_ = geometry->reversed_[caps[1]];
    auto positive            = half(true);
    if (!positive) {
        return {};
    }
    return BodyParts{{negative}, {positive}};
}

}
