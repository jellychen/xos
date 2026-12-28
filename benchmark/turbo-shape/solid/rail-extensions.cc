/**
 * @file rail-extensions.cc
 * @brief Evaluates solved box contacts using the recorded extended parameter domains.
 * @details Independent box specialization of NVIDIA SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rail-stock.h"

#include <cmath>
#include <iomanip>

namespace {
using namespace RailStock;

/**
 * @brief Stores the original solved UVs and cached domain for one planar support.
 */
struct Contact {
    /**
     * @brief Start and end parameters after the original solver's cleanup and sorting.
     */
    std::array<Pair, 2> uv_;

    /**
     * @brief Cached U and V intervals, or the natural domain if no extension was allocated.
     */
    Pair u_, v_;
};

/**
 * @brief Reads only the parameters and domain of the selected support.
 * @return Two parameter pairs and two finite, increasing intervals.
 */
Contact ReadContact() {
    Contact c{};
    for (auto& uv : c.uv_) {
        Require(bool(std::cin >> uv[0] >> uv[1]));
        Require(std::isfinite(uv[0]) && std::isfinite(uv[1]));
    }
    Require(bool(std::cin >> c.u_[0] >> c.v_[0] >> c.u_[1] >> c.v_[1]));
    for (const auto& r : {c.u_, c.v_}) {
        Require(std::isfinite(r[0]) && std::isfinite(r[1]) && r[0] < r[1]);
    }
    return c;
}

/**
 * @brief Computes physical control coordinates of the extended degree-one tensor.
 * @param length Original parameter and physical extent.
 * @param domain Target domain of this coordinate.
 * @return Outer control values after each G1 extension and internal knot removal.
 */
Pair Controls(double length, Pair domain) {
    /*
     * N_SrfEvalPtDerivsUnbounded grows by at most 90 percent of the current span.
     * Each NL_G1R extension extrapolates the adjacent control vector. Removing the
     * interior linear knot leaves just two endpoint controls for the next step.
     */
    Require(domain[0] <= 0. && domain[1] >= length && (domain[0] == 0. || domain[1] == length));
    Pair           knots{0., length}, poles = knots;
    const unsigned side = domain[0] < 0. ? 0 : 1;
    while (knots[side] != domain[side]) {
        const double span  = knots[1] - knots[0];
        const double delta = domain[side] - knots[side];
        const double next =
            std::abs(delta) <= .9 * span ? domain[side] : knots[side] + (side ? .9 : -.9) * span;
        Require(std::isfinite(next) && next != knots[side]);
        poles[side] += ((next - knots[side]) / span) * (poles[1] - poles[0]);
        knots[side] = next;
    }
    return poles;
}

/**
 * @brief Evaluates a first-order offset jet or a zero-offset point on an extended planar tensor.
 * @param edge Box edge with its requested radius.
 * @param fixed Plane normal coordinate.
 * @param axes World axes of U and V in order.
 * @param size Original stock extents.
 * @param c Solved parameters and domain.
 * @param uv Selected start or end on this support.
 * @param center True when evaluating a point on the offset centerline.
 * @return World point using the original derivative or point evaluation order.
 */
Point Extended(
    const Pick&             edge,
    unsigned                fixed,
    std::array<unsigned, 2> axes,
    Point                   size,
    const Contact&          c,
    Pair                    uv,
    bool                    center) {
    const auto [a, b] = axes;
    const auto u = Controls(size[a], c.u_), v = Controls(size[b], c.v_);
    Require(uv[0] >= c.u_[0] && uv[0] <= c.u_[1] && uv[1] >= c.v_[0] && uv[1] <= c.v_[1]);
    const double left = uv[0] - c.u_[0], right = c.u_[1] - uv[0];
    const double bottom = uv[1] - c.v_[0], top = c.v_[1] - uv[1];

    /*
     * Direct point evaluation divides each basis term by its support span.
     * The derivative path computes a shared reciprocal before scaling the terms.
     */
    const double ru = 1. / (left + right), rv = 1. / (bottom + top);
    const Pair   wu =
        center ? Pair{right * ru, left * ru} : Pair{right / (left + right), left / (left + right)};
    const Pair wv =
        center ? Pair{top * rv, bottom * rv} : Pair{top / (bottom + top), bottom / (bottom + top)};
    const Pair du{-ru, ru}, dv{-rv, rv};
    Point      point{}, tangentU{}, tangentV{};
    for (unsigned i = 0; i < 2; ++i) {
        Point column{};
        for (unsigned j = 0; j < 2; ++j) {
            Point p{};
            p[fixed] = edge.midpoint_[fixed];
            p[a]     = u[i];
            p[b]     = v[j];
            for (unsigned k = 0; k < 3; ++k) {
                if (center) {
                    point[k] += (wu[i] * wv[j]) * p[k];
                    tangentU[k] += (du[i] * wv[j]) * p[k];
                    tangentV[k] += (wu[i] * dv[j]) * p[k];
                } else {
                    column[k] += wv[j] * p[k];
                }
            }
        }
        if (!center) {
            for (unsigned k = 0; k < 3; ++k) {
                point[k] += wu[i] * column[k];
            }
        }
    }
    if (!center) {
        return point;
    }

    /*
     * SmOffsetSurface::EvaluatePoint offsets the normalized cross product of
     * the computed derivatives, retaining the small transverse components.
     */
    Point  normal{};
    double squared = 0.;
    for (unsigned k = 0; k < 3; ++k) {
        const unsigned i = (k + 1) % 3, j = (k + 2) % 3;
        normal[k] = tangentU[i] * tangentV[j] - tangentU[j] * tangentV[i];
        squared += normal[k] * normal[k];
    }
    Require(squared > 0. && std::isfinite(squared));
    const double length = std::sqrt(squared);
    for (unsigned k = 0; k < 3; ++k) {
        point[k] -= edge.radius_ * (normal[k] / length);
    }
    return point;
}

/**
 * @brief Selects the natural plane first, even when a cached extension is available.
 * @param size Cartesian box dimensions.
 * @param edge Selected generator.
 * @param fixed Plane normal coordinate.
 * @param c Original corner parameters and domain.
 * @param uv One cleaned UV pair.
 * @param center True for the centerline on the first support.
 * @return Evaluated endpoint in Cartesian order.
 */
Point Evaluate(
    Point          size,
    const Pick&    edge,
    unsigned       fixed,
    const Contact& c,
    Pair           uv,
    bool           center) {
    std::array<unsigned, 2> axes{fixed == 0 ? 1u : 0u, fixed == 2 ? 1u : 2u};
    if (Swapped(edge, fixed)) {
        std::swap(axes[0], axes[1]);
    }
    const auto [u, v] = axes;
    if (uv[0] < 0. || uv[0] > size[u] || uv[1] < 0. || uv[1] > size[v]) {
        return Extended(edge, fixed, axes, size, c, uv, center);
    }
    auto point = edge.midpoint_;
    point[u]   = uv[0];
    point[v]   = uv[1];
    if (center) {
        point[fixed] += point[fixed] == 0. ? edge.radius_ : -edge.radius_;
    }
    return point;
}
}

/**
 * @brief Reads a stock edge and two solved contacts, with no reference endpoints in the input.
 * @return Zero when all requested centerline and rail endpoint pairs were emitted.
 */
int main() {
    std::cout << std::setprecision(17);
    unsigned id;
    while (std::cin >> id) {
        Point size;
        Require(bool(std::cin >> size[0] >> size[1] >> size[2]));
        Require(std::ranges::all_of(size, [](double x) { return x > 0. && std::isfinite(x); }));
        const auto edge   = Read(size);
        const auto [a, b] = Axes(edge);
        const auto first = ReadContact(), second = ReadContact();
        std::cout << id << ' ' << edge.radius_;
        for (unsigned i = 0; i < 3; ++i) {
            const auto& c = i == 2 ? second : first;
            for (const auto& uv : c.uv_) {
                const auto p = Evaluate(size, edge, i == 2 ? a : b, c, uv, i == 0);
                for (double x : p) {
                    std::cout << ' ' << x;
                }
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
