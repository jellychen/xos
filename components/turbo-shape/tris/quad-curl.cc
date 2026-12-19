/**
 * @file quad-curl.cc
 * @brief Reconciles the grid increments on opposite sides of each triangle edge.
 */

#include "quad-atlas.h"
#include "quad-equations.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Corrects frame angles and logarithmic intervals in one linearized least squares step.
 * @return True when the corrected intervals and their total density are finite.
 */
bool Atlas::CorrectCurl() {
    const auto&         m     = mesh_;
    const auto          count = m.normals_.size();
    auto&               axis  = mesh_.directions_;
    std::vector<double> pins(3 * count, std::numeric_limits<double>::quiet_NaN());
    GridEquations       system(6 * count, 15 * count);
    for (Index e = 0; e < m.corners_.size(); ++e) {
        const auto f = e / 3, t = m.twin_[e], g = t / 3;
        if (lock_[e] >= 0) {
            pins[3 * f] = 0.;
        }
        if (e > t) {
            continue;
        }

        /*
         * Each row differentiates one edge coordinate with respect to
         * rotation and log pitch. Transport the opposite side into this frame.
         */
        const auto derivative = [&](Index side, Index j) {
            const auto   h    = side / 3;
            const auto   edge = Edge(side);
            const auto   u = axis[h], v = glm::cross(m.normals_[h], u);
            const double scale = pitch_[h][j];
            return glm::dvec2(
                glm::dot(edge, j ? v : u) / scale, glm::dot(edge, j ? -u : v) / scale);
        };
        for (Index j = 0; j < 2; ++j) {
            const Index r = (rotation_[e] + j) % 4, k = r % 2;
            const auto  a = derivative(e, j), b = derivative(t, k) * (r < 2 ? 1. : -1.);
            system.Add(
                {
                    {        3 * f,  a.y},
                    {3 * f + 1 + j, -a.x},
                    {        3 * g,  b.y},
                    {3 * g + 1 + k, -b.x}
            },
                -a.x - b.x);
        }
    }
    for (Index i = 0; i < pins.size(); ++i) {
        if (std::isnan(pins[i])) {
            system.Add(
                {
                    {i, 1.}
            },
                0.,
                1.e-4);
        }
    }
    std::vector<double> delta;
    if (!system.Solve(pins, delta)) {
        return false;
    }

    /*
     * Keep the integrated cell count unchanged after limiting the local
     * rotation to 0.3 radians and either stretch to a factor of 1.5.
     */
    double       before = 0, after = 0;
    const double limit = std::log(1.5);
    for (Index f = 0; f < count; ++f) {
        const double area  = glm::length(glm::cross(Edge(3 * f), Edge(3 * f + 2)));
        auto&        pitch = pitch_[f];
        before += area / (pitch.x * pitch.y);
        const double turn   = std::clamp(delta[3 * f], -.3, .3);
        const auto   second = glm::cross(m.normals_[f], axis[f]);
        axis[f]             = glm::normalize(axis[f] * std::cos(turn) + second * std::sin(turn));
        for (Index j = 0; j < 2; ++j) {
            pitch[j] *= std::exp(std::clamp(delta[3 * f + 1 + j], -limit, limit));
        }
        after += area / (pitch.x * pitch.y);
    }
    if (!(before > 0 && after > 0 && std::isfinite(after / before))) {
        return false;
    }
    const double scale = std::sqrt(after / before);
    for (auto& pitch : pitch_) {
        pitch *= scale;
    }
    return true;
}
}
