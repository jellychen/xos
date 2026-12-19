/**
 * @file quad-frame.cc
 * @brief Fits a curvature-aligned tangent cross field and directional grid spacing.
 */

#include "quad-atlas.h"
#include "quad-equations.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

#include <Eigen/Eigenvalues>
#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Tensor              = Eigen::Matrix3d;
using Pair                = glm::dvec2;
constexpr double kQuarter = std::numbers::pi / 2;

/**
 * @brief Computes the direction angle in the tangent frame of an oriented face.
 * @param x Unit tangent of the local frame.
 * @param n Face normal.
 * @param v Direction to measure in radians.
 * @return Angle with respect to x about the face normal.
 */
double Angle(Vec x, Vec n, Vec v) {
    return std::atan2(glm::dot(glm::cross(n, x), v), glm::dot(x, v));
}

/**
 * @brief Sums a smoothed tensor field over the three corners.
 * @param m Oriented triangles.
 * @param tensors Vertex tensors.
 * @param f Triangle number.
 * @return Symmetric tensor guiding the face.
 */
Tensor Sum(const Field& m, const std::vector<Tensor>& tensors, Index f) {
    const auto* v = m.corners_.data() + 3 * f;
    return tensors[v[0]] + tensors[v[1]] + tensors[v[2]];
}

/**
 * @brief Fits transported fourth powers with exact boundary values on sharp ridges.
 * @param atlas Prepared triangle island.
 * @param tensors Signed edge-curvature tensors at its vertices.
 * @return Whether the transport solve succeeded.
 */
bool SolveFrames(Atlas& atlas, const std::vector<Tensor>& tensors) {
    auto&      m    = atlas.mesh_;
    const auto size = m.normals_.size();
    auto&      axis = m.directions_;
    axis.resize(size);
    std::vector<Pair>   guide(size);
    std::vector<double> confidence(size), pins(2 * size, std::numeric_limits<double>::quiet_NaN());
    Base::ParallelFor(size, 128, [&](size_t i) {
        const auto f = Index(i);
        const Vec  n = m.normals_[f];
        axis[f]      = glm::normalize(atlas.Edge(3 * f));

        /*
         * A sharp edge fixes the frame modulo a right angle. Elsewhere
         * separated principal curvatures give stronger guidance.
         */
        for (Index e = 3 * f; e < 3 * f + 3; ++e) {
            if (std::abs(atlas.angles_[e]) > atlas.sharp_) {
                const auto t    = 4 * Angle(axis[f], n, atlas.Edge(e));
                pins[2 * f]     = std::cos(t);
                pins[2 * f + 1] = std::sin(t);
            }
        }
        if (std::isfinite(pins[2 * f])) {
            return;
        }
        Tensor       a     = Sum(m, tensors, f);
        const double ridge = a.trace() == 0 ? 1.e-6 : a.trace() * 1.e-6;
        a.diagonal().array() += ridge;
        Eigen::SelfAdjointEigenSolver<Tensor> eigen(a);
        if (eigen.info() != Eigen::Success) {
            return;
        }
        const auto&        values = eigen.eigenvalues();
        std::array<int, 3> rank{0, 1, 2};
        std::sort(rank.begin(), rank.end(), [&](int x, int y) {
            return std::abs(values[x]) > std::abs(values[y]);
        });
        const auto   u = eigen.eigenvectors().col(rank[0]);
        const double t = 4 * Angle(axis[f], n, {u.x(), u.y(), u.z()});
        guide[f]       = {std::cos(t), std::sin(t)};
        confidence[f]  = std::abs(values[rank[0]] - values[rank[1]]);
    });
    GridEquations energy(5 * size, 11 * size);
    for (Index e = 0; e < m.corners_.size(); ++e) {
        const auto f = e / 3, g = m.twin_[e] / 3;
        if (g >= f) {
            continue;
        }
        const auto   edge = atlas.Edge(e);
        const double theta =
            4 * (Angle(axis[g], m.normals_[g], edge) - Angle(axis[f], m.normals_[f], edge));
        const auto   x = 2 * f, y = 2 * g;
        const double a = std::cos(theta), b = std::sin(theta);
        energy.Add(
            {
                {    x,   a},
                {x + 1,  -b},
                {    y, -1.}
        },
            0);
        energy.Add(
            {
                {    x,   b},
                {x + 1,   a},
                {y + 1, -1.}
        },
            0);
    }
    const double peak = *std::max_element(confidence.begin(), confidence.end());
    energy.BeginGuidance();
    for (Index f = 0; f < size; ++f) {
        if (confidence[f] > 0) {
            const double weight = confidence[f] / peak;
            for (Index j = 0; j < 2; ++j) {
                energy.Add(
                    {
                        {2 * f + j, 1.}
                },
                    guide[f][j],
                    weight * weight);
            }
        }
    }
    std::vector<double> solution;
    if (!energy.Solve(pins, solution, 5)) {
        return false;
    }
    for (Index f = 0; f < size; ++f) {
        const double a = .25 * std::atan2(solution[2 * f + 1], solution[2 * f]);

        /*
         * Evaluate both components before touching the vector buffers. This
         * keeps the paired trigonometric evaluation available to instrumented
         * builds. Even a last-bit change can redirect an integer contour.
         */
        const double cosine = std::cos(a), sine = std::sin(a);
        axis[f] = cosine * axis[f] + sine * glm::cross(m.normals_[f], axis[f]);
    }
    return true;
}

/**
 * @brief Derives local density and stretching from normal variation and smoothed curvature.
 * @param atlas Island with solved and simplified directions.
 * @param tensors Vertex tensors reused as smoothing scratch.
 * @param length Mean edge length in model units.
 */
void SetPitch(Atlas& atlas, std::vector<Tensor>& tensors, double length) {
    const auto&         m = atlas.mesh_;
    const auto          n = tensors.size();
    std::vector<Vec>    normals(n);
    std::vector<double> curvature(n);
    for (Index v = 0; v < n; ++v) {
        for (auto e : atlas.fans_[v]) {
            normals[v] += m.normals_[e / 3];
        }
        const auto size = glm::length(normals[v]);
        if (size > 0) {
            normals[v] /= size;
        }
    }
    for (Index e = 0; e < m.corners_.size(); ++e) {
        const auto   a = m.corners_[e], b = m.corners_[Next(e)];
        const double theta = std::acos(std::clamp(glm::dot(normals[a], normals[b]), -1., 1.));
        curvature[a]       = std::max(curvature[a], theta / glm::length(atlas.Edge(e)));
    }

    /*
     * Smooth the tensor before sampling along the two axes. A nearly
     * umbilical patch should not acquire a noisy preferred stretch.
     */
    std::vector<Tensor> next(n);
    for (int pass = 0; pass < 12; ++pass) {
        for (Index v = 0; v < n; ++v) {
            Tensor sum = Tensor::Zero();
            for (auto e : atlas.fans_[v]) {
                sum += tensors[m.corners_[Next(e)]];
            }
            next[v] = .5 * (tensors[v] + sum / double(atlas.fans_[v].size()));
        }
        tensors.swap(next);
    }
    const auto mean  = std::accumulate(curvature.begin(), curvature.end(), 0.) / n;
    double     total = 0;
    auto&      pitch = atlas.pitch_;
    pitch.resize(m.normals_.size());
    for (Index f = 0; f < pitch.size(); ++f) {
        const auto   u = m.directions_[f], v = glm::cross(m.normals_[f], u);
        const Tensor a         = Sum(m, tensors, f);
        const auto   magnitude = [&](Vec direction) {
            const Eigen::Vector3d w(direction.x, direction.y, direction.z);
            return std::abs(w.dot(a * w));
        };
        pitch[f] = {magnitude(v), magnitude(u)};
        total += pitch[f].x + pitch[f].y;
    }
    const double floor = total * .0005 / pitch.size(), limit = std::sqrt(2.3);
    for (Index f = 0; f < pitch.size(); ++f) {
        const auto* q     = m.corners_.data() + 3 * f;
        const auto  local = (curvature[q[0]] + curvature[q[1]] + curvature[q[2]]) / 3.;
        const auto  scale = mean > 0 ? std::clamp(mean / std::max(local, .001 * mean), .3, 3.) : 1.;
        const auto  ratio =
            total > 0 ? std::clamp(
                            std::sqrt(std::sqrt((pitch[f].y + floor) / (pitch[f].x + floor))),
                            1. / limit,
                            limit)
                       : 1.;
        pitch[f] = length * scale * Pair(ratio, 1. / ratio);
    }
}

/**
 * @brief Chooses consistent representatives on the dual spanning tree and records the residual
 * turns.
 * @param atlas Island with simplified frame representatives and directional scales.
 */
void Align(Atlas& atlas) {
    auto&      m    = atlas.mesh_;
    auto&      axis = m.directions_;
    const auto turn = [&](Index e) {
        const auto   f = e / 3, g = m.twin_[e] / 3;
        const Vec    x     = glm::normalize(atlas.Edge(e));
        const double delta = Angle(x, m.normals_[f], axis[f]) - Angle(x, m.normals_[g], axis[g]);
        return (int(std::round(delta / kQuarter)) + 4) % 4;
    };
    std::vector<unsigned char> seen(axis.size());
    std::vector<Index>         queue{0};
    seen[0] = 1;
    for (size_t i = 0; i < queue.size(); ++i) {
        const auto f = queue[i];
        for (Index e = 3 * f; e < 3 * f + 3; ++e) {
            const auto g = m.twin_[e] / 3;
            if (seen[g]) {
                continue;
            }
            seen[g] = 1;
            queue.push_back(g);
            const int r = turn(e);
            if (r % 2) {
                std::swap(atlas.pitch_[g].x, atlas.pitch_[g].y);
            }
            for (int j = 0; j < r; ++j) {
                axis[g] = glm::cross(m.normals_[g], axis[g]);
            }
            axis[g] = glm::normalize(axis[g]);
        }
    }
    atlas.rotation_.resize(m.corners_.size());
    atlas.lock_.assign(m.corners_.size(), -1);
    for (Index e = 0; e < m.corners_.size(); ++e) {
        const auto t = m.twin_[e], f = e / 3;
        if (e < t) {
            atlas.rotation_[e] = turn(e);
            atlas.rotation_[t] = (4 - atlas.rotation_[e]) % 4;
        }
        if (std::abs(atlas.angles_[e]) >= atlas.sharp_) {
            const auto       x              = glm::normalize(atlas.Edge(e));
            constexpr double kCosTenDegrees = .984807753012208;
            if (std::abs(glm::dot(x, axis[f])) > kCosTenDegrees) {
                atlas.lock_[e] = 1;
            }
            if (std::abs(glm::dot(x, glm::cross(m.normals_[f], axis[f]))) > kCosTenDegrees) {
                atlas.lock_[e] = 0;
            }
        }
    }
    atlas.cones_.clear();
    for (Index v = 0; v < m.points_.size(); ++v) {
        int charge = 0;
        for (auto e : atlas.fans_[v]) {
            charge = (charge + atlas.rotation_[e]) % 4;
        }
        if (charge) {
            atlas.cones_.push_back(v);
        }
    }
}
}

/**
 * @brief Builds signed normal-cycle tensors and solves for the two grid directions per triangle.
 * @return False if a closed triangle fan or a finite solve cannot be obtained.
 */
bool Atlas::Orient() {
    const auto& m = mesh_;
    if (m.normals_.empty() || m.corners_.size() != m.twin_.size() ||
        m.corners_.size() >= UINT32_MAX / 4) {
        return false;
    }
    angles_.resize(m.corners_.size());
    fans_.assign(m.points_.size(), {});
    std::vector<Tensor> tensors(m.points_.size(), Tensor::Zero());
    double              sum = 0;
    for (Index e = 0; e < m.corners_.size(); ++e) {
        const auto t = m.twin_[e], a = m.corners_[e], b = m.corners_[Next(e)];
        if (t == e) {
            return false;
        }
        fans_[a].push_back(e);
        if (e > t) {
            continue;
        }
        const auto   d = Edge(e), n = m.normals_[e / 3], other = m.normals_[t / 3];
        const double length = glm::length(d);
        const double theta  = std::acos(std::clamp(glm::dot(n, other), -1., 1.));
        angles_[e] = angles_[t] = glm::dot(glm::cross(n, other), d) > 0 ? -theta : theta;
        const Eigen::Vector3d v(d.x / length, d.y / length, d.z / length);
        const Tensor          contribution = (length * angles_[e]) * v * v.transpose();
        tensors[a] += contribution;
        tensors[b] += contribution;
        sum += length;
    }
    if (std::any_of(fans_.begin(), fans_.end(), [](const auto& fan) { return fan.empty(); }) ||
        !SolveFrames(*this, tensors)) {
        return false;
    }
    CancelPairs();
    SetPitch(*this, tensors, 2. * sum / m.corners_.size());
    Align(*this);
    return true;
}
}
