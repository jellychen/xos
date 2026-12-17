/**
 * @file atlas.cc
 * @brief Minimum-area chart rotation, directional correction and surface density balancing.
 */

#include "chart.h"
#include "angle.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Computes the oriented cross product.
 * @param a First operand.
 * @param b Second operand.
 * @return Vector perpendicular to both inputs.
 */
float Cross(const Texel& a, const Texel& b) {
    return a.x() * b.y() - a.y() * b.x();
}

/**
 * @brief Traces the outer convex boundary of the projected points.
 * @param chart UV island in solver-local coordinates.
 * @return Convex boundary.
 */
std::vector<Texel> ConvexBoundary(const Chart& chart) {
    std::vector<Texel> points;
    for (int i : chart.outer_) {
        points.push_back(chart.coordinates_[i]);
    }
    std::sort(points.begin(), points.end(), [](const Texel& a, const Texel& b) {
        return a.x() != b.x() ? a.x() < b.x() : a.y() < b.y();
    });
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3) {
        return points;
    }
    std::vector<Texel> hull, lower;
    for (const auto& p : points) {
        auto extend = [&](std::vector<Texel>& chain, bool upper) {
            while (chain.size() >= 2) {
                const auto& a    = chain[chain.size() - 2];
                const float turn = Cross(p - a, chain.back() - a);
                if (upper ? turn > 0 : turn < 0) {
                    break;
                }
                chain.pop_back();
            }
            chain.push_back(p);
        };
        extend(hull, true);
        extend(lower, false);
    }

    for (size_t i = lower.size() - 1; i > 1; --i) {
        hull.push_back(lower[i - 1]);
    }

    return hull;
}

/**
 * @brief Performs the orient step for UV parameterization.
 * @param chart UV island in solver-local coordinates.
 */
void Orient(Chart& chart) {
    auto hull = ConvexBoundary(chart);
    if (hull.size() < 3) {
        return;
    }
    const auto count = hull.size();

    /*
     * Pi.
     */
    constexpr float       kPi = std::numbers::pi_v<float>;
    std::array<size_t, 4> tips{};
    std::vector<float>    turns(count);
    for (size_t i = 0; i < count; ++i) {
        if (hull[i].y() > hull[tips[1]].y()) {
            tips[1] = i;
        }
        if (hull[i].x() > hull[tips[2]].x()) {
            tips[2] = i;
        }
        if (hull[i].y() < hull[tips[3]].y()) {
            tips[3] = i;
        }
        turns[i] = kPi - CornerAngle<2>(
                             (hull[(i + count - 1) % count] - hull[i]).cast<float>(),
                             (hull[(i + 1) % count] - hull[i]).cast<float>());
    }
    std::array<float, 4>                 remaining{};
    const std::array<Eigen::Vector2f, 4> axes{
        {{0, 1}, {1, 0}, {0, -1}, {-1, 0}}
    };
    for (int k = 0; k < 4; ++k) {
        const auto  i     = tips[k];
        const Texel trial = hull[i] + axes[k];
        remaining[k]      = CornerAngle<2>(hull[(i + 1) % count] - hull[i], trial - hull[i]);
    }
    float rotated = 0, angle = 0;
    float best = 1e10;
    for (size_t step = 0; step <= 4 * count && rotated <= kPi * .5f; ++step) {
        const int k = static_cast<int>(
            std::min_element(remaining.begin(), remaining.end()) - remaining.begin());
        const auto  i = tips[k], next = (i + 1) % count;
        const float delta = remaining[k];
        rotated += delta;
        for (float& rest : remaining) {
            rest -= delta;
        }
        remaining[k]     = turns[next];
        const Texel edge = hull[next] - hull[i];
        if (edge.squaredNorm() > 0) {
            /*
             * Project along the clockwise normal onto each opposing support line.
             * The order of these projections affects the chosen edge on a near tie.
             */
            const Texel axis = edge * (1.f / std::sqrt(ScalarProduct(edge, edge)));
            const Texel side(axis.y(), -axis.x());
            auto        project = [&](int a, int b) -> Texel {
                const Texel& origin   = hull[tips[(k + a) % 4]];
                const Texel  distance = origin - hull[tips[(k + b) % 4]];
                const float  t        = Cross(axis, distance) / Cross(side, axis);
                return {std::fma(t, side.x(), origin.x()), std::fma(t, side.y(), origin.y())};
            };
            const Texel pivot = project(0, 3);
            const Texel h = project(0, 1) - pivot, w = pivot - project(2, 3);
            const float area = std::sqrt(ScalarProduct(h, h)) * std::sqrt(ScalarProduct(w, w));
            if (area < best) {
                best  = area;
                angle = rotated;
            }
        }
        tips[k] = next;
    }
    if (angle > kPi * .25f) {
        angle -= kPi * .5f;
    }
    const float cosine = std::cos(angle), sine = std::sin(angle);
    for (auto& point : chart.coordinates_) {
        const auto u = point.x(), v = point.y();
        point = {cosine * u - sine * v, sine * u + cosine * v};
    }
}

/**
 * @brief Computes unsigned area with the same edge order used by texel density fitting.
 * @param p Chart positions.
 * @param a First triangle vertex.
 * @param b Middle triangle vertex.
 * @param c Last triangle vertex.
 * @return Three-dimensional area in square model units.
 */
float Area(const std::vector<Position>& p, int a, int b, int c) {
    const Eigen::Vector3f ab = (p[a] - p[b]).cast<float>();
    const Eigen::Vector3f bc = (p[b] - p[c]).cast<float>();
    Eigen::Vector3f       n;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        n[i] = std::fma(ab[j], bc[k], -ab[k] * bc[j]);
    }

    return std::sqrt(ScalarProduct(n, n)) * .5f;
}

/**
 * @brief Balances surface derivatives along U and V without changing the UV area.
 * @param chart An unpinned island in aspect-adjusted texture space.
 * @param scaleUv Enables nonuniform scaling in addition to shear correction.
 */
void Correct(Chart& chart, bool scaleUv) {
    for (int iteration = 0; iteration < 10; ++iteration) {
        double du = 0, dv = 0, cross = 0, sum = 0;
        for (auto [a, b, c] : chart.triangles_) {
            const Texel u   = chart.coordinates_[a] - chart.coordinates_[c],
                        v   = chart.coordinates_[b] - chart.coordinates_[c];
            const float det = Cross(u, v);
            if (det == 0) {
                continue;
            }
            using Vec   = Eigen::Vector3f;
            const Vec x = (chart.positions_[a] - chart.positions_[c]).cast<float>();
            const Vec y = (chart.positions_[b] - chart.positions_[c]).cast<float>();
            Vec       dx, dy;
            for (int i = 0; i < 3; ++i) {
                dx[i] = std::fma(v.y() / det, x[i], (-u.y() / det) * y[i]);
                dy[i] = std::fma(-v.x() / det, x[i], (u.x() / det) * y[i]);
            }
            const float weight = Area(chart.positions_, a, b, c);
            const float sx     = std::sqrt(ScalarProduct(dx, dx)),
                        sy     = std::sqrt(ScalarProduct(dy, dy));
            du += sx * weight;
            dv += sy * weight;
            if (sx * sy > 0) {
                dx *= 1.f / sx;
                dy *= 1.f / sy;
                cross += ScalarProduct(dx, dy) * weight;
            }
            sum += weight;
        }
        if (du * dv < 1e-10 || !sum) {
            break;
        }
        const float scale = scaleUv ? std::sqrt(float(du / dv)) : 1.f;
        const float shear = std::clamp(float(cross / sum), -0.5f, 0.5f);
        for (auto& uv : chart.coordinates_) {
            uv.x() = scale * uv.x() + shear * uv.y();
            uv.y() *= 1.f / scale;
        }
        if (std::abs(scale - 1) + std::abs(1 / scale - 1) + std::abs(shear) < 1e-6) {
            break;
        }
    }
}
}

/**
 * @brief Returns the spatial limits of the indexed geometry.
 * @param chart UV island in solver-local coordinates.
 * @return Extents.
 */
std::pair<Texel, Texel> Extents(const Chart& chart) {
    Texel low = chart.coordinates_.front(), high = low;
    for (const auto& p : chart.coordinates_) {
        low  = low.cwiseMin(p);
        high = high.cwiseMax(p);
    }

    return {low, high};
}

/**
 * @brief Restores the height balance of the affected branch.
 * @param charts Charts.
 * @param average Flag controlling average.
 * @param scaleUv Whether to apply directional scale correction.
 */
void Balance(std::vector<Chart>& charts, bool average, bool scaleUv) {
    std::vector<Texel> centers(charts.size());
    std::vector<float> density(charts.size());
    float              area3d = 0, area2d = 0;
    for (size_t i = 0; i < charts.size(); ++i) {
        auto& chart = charts[i];
        if (chart.fixed_) {
            continue;
        }
        Orient(chart);
        if (!average) {
            continue;
        }
        const auto [low, high] = Extents(chart);
        centers[i]             = (low + high) * 0.5;
        Correct(chart, scaleUv);
        float surface = 0, texture = 0;
        for (auto [a, b, c] : chart.triangles_) {
            const auto& p  = chart.positions_;
            const auto& uv = chart.coordinates_;
            surface += Area(p, a, b, c);
            texture += .5f * std::abs(Cross(uv[b] - uv[a], uv[c] - uv[a]));
        }
        if (surface > 0 && texture > 0) {
            area3d += surface;
            area2d += texture;
            density[i] = surface / texture;
        }
    }

    for (size_t i = 0; i < charts.size(); ++i) {
        if (!density[i]) {
            continue;
        }
        const float scale = std::sqrt(density[i] / (area3d / area2d));
        for (auto& uv : charts[i].coordinates_) {
            uv *= scale;
        }
        const auto [low, high] = Extents(charts[i]);
        const Texel delta      = centers[i] - (low + high) * .5f;
        for (auto& uv : charts[i].coordinates_) {
            uv += delta;
        }
    }
}
}
