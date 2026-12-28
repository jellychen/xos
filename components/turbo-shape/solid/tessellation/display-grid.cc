/**
 * @file display-grid.cc
 * @brief Zips sampled native boundaries to rectangular interior rows without welding in UV.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#include "display-rules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid {

namespace Detail {
namespace {

using UV    = glm::dvec2;
using Chain = std::vector<std::uint32_t>;
using Lines = std::vector<double>;

constexpr std::size_t kMaxGrid = 150000;

/**
 * @brief Joins two increasing parameter chains with the outer chain winning near ties.
 * @param face Input coordinates and output triangles.
 * @param outside Original boundary or lower chain.
 * @param inside Opposite or first interior chain.
 * @param axis Increasing parameter.
 * @param epsilon Tie tolerance relative to the active interval.
 * @param flip Reverse the strip's winding.
 */
void Zip(
    FacePlan&    face,
    const Chain& outside,
    const Chain& inside,
    int          axis,
    double       epsilon,
    bool         flip) {
    std::size_t i = 0, j = 0;
    while (i + 1 < outside.size() || j + 1 < inside.size()) {
        const auto a = outside[i], b = inside[j];
        const bool advance =
            i + 1 < outside.size() &&
            (j + 1 == inside.size() ||
             face.uv_[outside[i + 1]][axis] <= face.uv_[inside[j + 1]][axis] + epsilon);
        const auto next = advance ? outside[++i] : inside[++j];
        face.triangles_.emplace_back(a, flip ? b : next, flip ? next : b);
    }
}

/**
 * @brief Checks one interval at five stations on the transverse parameter.
 * @param s Native chart.
 * @param rules Chord and angle tolerances.
 * @param side Maximum side.
 * @param axis Parameter under refinement.
 * @param span Transverse interval.
 * @param a First parameter.
 * @param b Last parameter.
 * @return True if this interval satisfies the iso-line rules.
 */
bool Fine(
    const Surface&      s,
    const DisplayRules& rules,
    double              side,
    int                 axis,
    UV                  span,
    double              a,
    double              b) {
    for (int i = 0; i <= 4; ++i) {
        const double y    = span.x + (span.y - span.x) * i / 4.;
        const auto   jet  = [&](double x) { return axis == 0 ? s.Jet(x, y, 1) : s.Jet(y, x, 1); };
        const auto   left = jet(a), right = jet(b);
        if (!left || !right) {
            return false;
        }
        const auto p = left->point_, q = right->point_, segment = q - p;
        const auto square = glm::dot(segment, segment);
        if (glm::length(segment) > side * (1. + 1.e-9)) {
            return false;
        }
        double sag = 0.;
        for (const double fraction : {.5, .25, .75}) {
            const double x   = a + (b - a) * fraction;
            const auto   mid = axis == 0 ? s.Point(x, y) : s.Point(y, x);
            if (!mid) {
                return false;
            }
            const auto t =
                square > 0. ? std::clamp(glm::dot(*mid - p, segment) / square, 0., 1.) : 0.;
            sag = std::max(sag, glm::distance(*mid, p + segment * t));
            if (sag > rules.chord_) {
                return false;
            }
            if (fraction == .5) {
                const auto l = glm::distance(*mid, p), r = glm::distance(*mid, q);
                if (std::max(l, r) > 1.e-6 * rules.chord_ && l * r > 0. &&
                    2. * std::acos(std::clamp(glm::dot(*mid - p, q - *mid) / (l * r), -1., 1.)) >
                        std::numbers::pi * .5 * (1. + 1.e-9)) {
                    return false;
                }
            }
        }
        if (std::isfinite(rules.angle_) && sag > rules.chord_ * 1.e-3) {
            auto n = left->Normal(), m = right->Normal();
            if (!n) {
                if (const auto near = jet(a + 1.e-4 * (b - a))) {
                    n = near->Normal();
                }
            }
            if (!m) {
                if (const auto near = jet(b - 1.e-4 * (b - a))) {
                    m = near->Normal();
                }
            }
            if (!n || !m || rules.Exceeds(std::acos(std::clamp(glm::dot(*n, *m), -1., 1.)), sag)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Refines aligned boundary lines where the interior turns faster.
 * @param s Surface being sampled.
 * @param rules Display tolerances.
 * @param side Maximum side length.
 * @param axis Direction of subdivision.
 * @param across Interval in the other parameter.
 * @param starts Increasing edge stations including both ends.
 * @return Refined line sequence or an empty sequence on budget exhaustion.
 */
Lines Divide(
    const Surface&      s,
    const DisplayRules& rules,
    double              side,
    int                 axis,
    UV                  across,
    const Lines&        starts) {
    Lines lines;
    lines.push_back(starts.front());
    const auto split = [&](auto&& self, double a, double b, int depth) -> bool {
        if (lines.size() >= 8192) {
            return false;
        }
        if (Fine(s, rules, side, axis, across, a, b)) {
            lines.push_back(b);
            return true;
        }
        const double mid = .5 * (a + b);
        return depth < 20 && self(self, a, mid, depth + 1) && self(self, mid, b, depth + 1);
    };
    for (std::size_t i = 1; i < starts.size(); ++i) {
        if (!split(split, starts[i - 1], starts[i], 0)) {
            return {};
        }
    }
    return lines;
}

/**
 * @brief Appends a regular grid in row order and joins each boundary to its closest grid line.
 * @param face Input boundary and destination mesh.
 * @param sides Native sides sorted by increasing coordinate.
 * @param x Interior U positions.
 * @param y Interior V positions.
 * @param eps Relative tie thresholds.
 * @return True when the grid fits its budget.
 */
bool Interior(FacePlan& face, const std::array<Chain, 4>& sides, Lines& x, Lines& y, UV eps) {
    if (x.empty() && !y.empty() && sides[0].size() == 2 && sides[2].size() == 2) {
        Zip(face, sides[3], sides[1], 1, eps.y, true);
        return true;
    }
    if (y.empty() && !x.empty() && sides[1].size() == 2 && sides[3].size() == 2) {
        Zip(face, sides[0], sides[2], 0, eps.x, false);
        return true;
    }
    const auto& bottom = sides[0];
    const auto& right  = sides[1];
    if (x.empty()) {
        x.push_back(.5 * (face.uv_[bottom.front()].x + face.uv_[bottom.back()].x));
    }
    if (y.empty()) {
        y.push_back(.5 * (face.uv_[right.front()].y + face.uv_[right.back()].y));
    }
    const auto nx = x.size(), ny = y.size();
    if (nx * ny > kMaxGrid) {
        return false;
    }
    const auto base  = face.uv_.size();
    const auto index = [=](std::size_t i, std::size_t j) {
        return std::uint32_t(base + j * nx + i);
    };
    face.uv_.reserve(base + nx * ny);
    face.triangles_.reserve(base + 2 * nx * ny - 2);
    for (std::size_t j = 0; j < ny; ++j) {
        for (std::size_t i = 0; i < nx; ++i) {
            face.uv_.emplace_back(x[i], y[j]);
            if (i && j) {
                const auto a = index(i - 1, j - 1), c = index(i, j);
                face.triangles_.emplace_back(a, index(i, j - 1), c);
                face.triangles_.emplace_back(a, c, index(i - 1, j));
            }
        }
    }
    Chain row;
    row.reserve(std::max(nx, ny));
    for (int k = 0; k < 4; ++k) {
        const int d = k % 2;
        row.clear();
        for (std::size_t i = 0; i < (d ? ny : nx); ++i) {
            row.push_back(d ? index(k == 1 ? nx - 1 : 0, i) : index(i, k == 2 ? ny - 1 : 0));
        }
        Zip(face, sides[k], row, d, eps[d], k >= 2);
    }
    return true;
}
}

/**
 * @brief Classifies the four parameter sides and retains their original boundary nodes.
 * @param support Native chart.
 * @param rules Body settings.
 * @param side Maximum spacing.
 * @param face Ordered boundary and destination facets.
 * @return True for a regular parameter box with four monotone sides.
 */
bool DisplayGrid(const Surface& support, const DisplayRules& rules, double side, FacePlan& face) {
    if (face.uv_.size() < 4) {
        return false;
    }
    UV lo = face.uv_.front(), hi = lo;
    for (const auto uv : face.uv_) {
        lo = glm::min(lo, uv);
        hi = glm::max(hi, uv);
    }
    if (!(hi.x > lo.x && hi.y > lo.y)) {
        return false;
    }
    std::array<Chain, 4> sides;
    const auto           eps = (hi - lo) * 1.e-9;
    for (std::uint32_t i = 0; i < face.uv_.size(); ++i) {
        bool on = false;
        for (int k = 0; k < 4; ++k) {
            const int    d     = 1 - k % 2;
            const double bound = (k == 0 || k == 3) ? lo[d] : hi[d];
            if (std::abs(face.uv_[i][d] - bound) <= (hi[d] - lo[d]) * 1.e-7) {
                sides[k].push_back(i);
                on = true;
            }
        }
        if (!on) {
            return false;
        }
    }
    for (int k = 0; k < 4; ++k) {
        auto& chain = sides[k];
        if (chain.size() < 2) {
            return false;
        }
        const auto value = [&](auto i) { return face.uv_[i][k % 2]; };
        std::sort(chain.begin(), chain.end(), [&](auto i, auto j) { return value(i) < value(j); });
        if (value(chain.front()) != lo[k % 2] || value(chain.back()) != hi[k % 2]) {
            return false;
        }
    }
    std::array<Lines, 2> inside;
    for (int d = 0; d < 2; ++d) {
        const auto& a = sides[d];
        const auto& b = sides[d + 2];
        Lines       starts{lo[d]};
        if (a.size() == b.size() && a.size() >= 3 &&
            std::equal(a.begin(), a.end(), b.begin(), [&](auto i, auto j) {
                return std::abs(face.uv_[i][d] - face.uv_[j][d]) <= eps[d];
            })) {
            for (std::size_t i = 1; i + 1 < a.size(); ++i) {
                starts.push_back(face.uv_[a[i]][d]);
            }
        }
        starts.push_back(hi[d]);
        const auto lines = Divide(support, rules, side, d, {lo[1 - d], hi[1 - d]}, starts);
        if (lines.size() < 2) {
            return false;
        }
        inside[d].assign(lines.begin() + 1, lines.end() - 1);
    }
    return Interior(face, sides, inside[0], inside[1], eps);
}

/**
 * @brief Spans the rational sphere chart from its paired seam to the two singular endpoints.
 * @param support Sphere or placed sphere tensor.
 * @param rules Display tolerances.
 * @param side Maximum side length.
 * @param face Parameterized meridian and destination facets.
 * @return True if the strip closes through two distinct pole fans.
 */
bool DisplayBall(const Surface& support, const DisplayRules& rules, double side, FacePlan& face) {
    const auto n = face.uv_.size() / 2;
    if (n < 2 || face.uv_.size() != 2 * n) {
        return false;
    }
    Chain left(n + 1), right(n + 1);
    for (std::size_t k = 0; k <= n; ++k) {
        const auto i = std::uint32_t((n + k) % (2 * n)), j = std::uint32_t(n - k);
        const bool same = face.fixed_[i] == face.fixed_[j];
        if (!same) {
            return false;
        }
        const bool forward = face.uv_[i].x == 0.;
        left[k]            = forward ? i : j;
        right[k]           = forward ? j : i;
    }
    const auto u = Divide(support, rules, side, 0, {0., 1.}, {0., 1.});
    if (u.size() < 5 || (u.size() - 2) * (n - 1) > kMaxGrid) {
        return false;
    }
    Chain previous(u.size(), left.front()), row(u.size());
    face.uv_.reserve(face.uv_.size() + (u.size() - 2) * (n - 1));
    face.triangles_.reserve(2 * (u.size() - 1) * (n - 1));
    for (std::size_t j = 1; j <= n; ++j) {
        if (j == n) {
            std::fill(row.begin(), row.end(), left.back());
        } else {
            row[0]     = left[j];
            row.back() = right[j];
            for (std::size_t i = 1; i + 1 < u.size(); ++i) {
                row[i] = std::uint32_t(face.uv_.size());
                face.uv_.emplace_back(u[i], face.uv_[left[j]].y);
            }
        }
        for (std::size_t i = 1; i < u.size(); ++i) {
            if (j > 1) {
                face.triangles_.emplace_back(previous[i - 1], previous[i], row[i]);
            }
            if (j < n) {
                face.triangles_.emplace_back(previous[i - 1], row[i], row[i - 1]);
            }
        }
        row.swap(previous);
    }
    return true;
}

}

}
