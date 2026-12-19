/**
 * @file quad-large.h
 * @brief Shares the exact pressure fixtures with external remeshing comparisons.
 */

#ifndef TS_TEST_QUAD_LARGE_H
#define TS_TEST_QUAD_LARGE_H

#include "quad-cases.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Test::QuadCases {

inline constexpr std::array
    kFamilies{"twisted", "nested", "perforated", "irregular", "assembly", "mixed"};

/**
 * @brief Adds a tube with a periodic centerline, variable sampling and a configurable inner shell.
 * @param g Output triangle fixture and random stream.
 * @param rows Longitudinal intervals.
 * @param columns Cross-section intervals.
 * @param center Assembly translation.
 * @param radius Negative values reverse the orientation for a cavity.
 * @param phase Phase shared by nested walls.
 */
inline void
Tube(Geometry& g, unsigned rows, unsigned columns, Vec center, double radius, double phase) {
    const auto first = unsigned(g.points_.size());
    for (unsigned i = 0; i < rows; ++i) {
        const double u = kTurn * (i + .2 * g.Next()) / rows;
        for (unsigned j = 0; j < columns; ++j) {
            const double v = kTurn * (j + .12 * g.Next()) / columns + .2 * std::sin(2 * u);
            const double r = std::abs(radius) * (1. + .055 * std::cos(4 * v + phase));
            const double x = 3. + r * std::cos(v);
            g.points_.push_back(
                center + Vec(x * std::cos(u),
                             x * std::sin(u),
                             r * std::sin(v) + .38 * std::cos(3 * u + phase)));
        }
    }
    for (unsigned i = 0; i < rows; ++i) {
        for (unsigned j = 0; j < columns; ++j) {
            const auto a = first + i * columns, b = first + ((i + 1) % rows) * columns;
            const auto next = (j + 1) % columns;
            if (radius < 0) {
                g.Cell(a + j, a + next, b + next, b + j);
            } else {
                g.Cell(a + j, b + j, b + next, a + next);
            }
        }
    }
}

/**
 * @brief Adds a thin rippled solid with complete walls around every through-hole.
 * @param g Output triangle fixture.
 * @param n Number of intervals along each side.
 * @return Expected Euler characteristic computed from the number of holes.
 */
inline int Plate(Geometry& g, unsigned n) {
    const int  stride = 5 + int(g.Next() * 6);
    const auto hole   = [&](int i, int j) {
        return i > 0 && j > 0 && i + 1 < int(n) && j + 1 < int(n) && i % stride == 2 &&
               j % stride == 2;
    };
    const auto missing = [&](int i, int j) {
        return i < 0 || j < 0 || i >= int(n) || j >= int(n) || hole(i, j);
    };
    const double phase = g.Next() * kTurn, thickness = .045 + .9 * g.Next();
    const auto   first = unsigned(g.points_.size());
    for (unsigned j = 0; j <= n; ++j) {
        for (unsigned i = 0; i <= n; ++i) {
            const double z = .65 * std::cos(.12 * i + phase) * std::sin(.16 * j);
            g.points_.emplace_back(i, j, z);
            g.points_.emplace_back(i, j, z + thickness);
        }
    }
    int chi = 2;
    for (int j = 0; j < int(n); ++j) {
        for (int i = 0; i < int(n); ++i) {
            if (hole(i, j)) {
                chi -= 2;
                continue;
            }
            const auto a = first + 2 * (j * (n + 1) + i), b = a + 2, c = b + 2 * (n + 1), d = c - 2;
            g.Cell(d, c, b, a);
            g.Cell(a + 1, b + 1, c + 1, d + 1);
            if (missing(i, j - 1)) {
                g.Cell(a, b, b + 1, a + 1);
            }
            if (missing(i + 1, j)) {
                g.Cell(b, c, c + 1, b + 1);
            }
            if (missing(i, j + 1)) {
                g.Cell(c, d, d + 1, c + 1);
            }
            if (missing(i - 1, j)) {
                g.Cell(d, a, a + 1, d + 1);
            }
        }
    }
    return chi;
}

/**
 * @brief Splits a closed octahedron at random edge fractions and deforms its radial surface.
 * @param g Output triangle fixture. No underlying quadrilateral grid is used.
 */
inline void Irregular(Geometry& g) {
    g.points_ = {
        { 1,  0,  0},
        { 0,  1,  0},
        {-1,  0,  0},
        { 0, -1,  0},
        { 0,  0,  1},
        { 0,  0, -1}
    };
    for (unsigned j = 0; j < 4; ++j) {
        g.triangles_.push_back({4, j, (j + 1) % 4});
        g.triangles_.push_back({5, (j + 1) % 4, j});
    }
    for (unsigned pass = 0; pass < 7; ++pass) {
        std::unordered_map<uint64_t, unsigned> edges;
        const auto                             split = [&](unsigned a, unsigned b) {
            const auto key = (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
            const auto [it, first] = edges.emplace(key, g.points_.size());
            if (first) {
                g.points_.push_back(
                    glm::normalize(glm::mix(g.points_[a], g.points_[b], .44 + .12 * g.Next())));
            }
            return it->second;
        };
        const auto size = g.triangles_.size();
        g.triangles_.reserve(4 * size);
        for (size_t f = 0; f < size; ++f) {
            const auto [a, b, c] = g.triangles_[f];
            const auto u = split(a, b), v = split(b, c), w = split(c, a);
            g.triangles_[f] = {a, u, w};
            g.triangles_.push_back({b, v, u});
            g.triangles_.push_back({c, w, v});
            g.triangles_.push_back({u, v, w});
        }
    }
    const double phase = g.Next() * kTurn;
    for (auto& p : g.points_) {
        p *= 1. + .042 * std::cos(5 * p.x + phase) * std::sin(4 * p.y) * std::cos(2 * p.z);
    }
}

/**
 * @brief Builds one pressure case with scrambled triangle order and variable coordinate scale.
 * @param g Initialized case, also used to retain source counts.
 * @param expected Euler characteristic inferred directly from the construction.
 * @return Independent floating-point mesh for the converter.
 */
inline std::shared_ptr<Tris> Generate(Geometry& g, int& expected) {
    expected              = 0;
    const auto     family = g.id_ % kFamilies.size();
    const bool     large  = g.id_ % 32 == 31;
    const unsigned factor = large ? 4 : 1;
    const double   phase  = g.Next() * kTurn;
    if (family == 0) {
        Tube(g, 384 * factor, 144 * factor, Vec(0), 1, phase);
    } else if (family == 3) {
        Irregular(g);
        expected = 2;
    } else if (family == 4) {
        for (unsigned i = 0; i < 64; ++i) {
            Tube(
                g,
                48 * factor,
                20 * factor,
                Vec(12 * (i % 8), 12 * (i / 8), 0),
                .75 + .45 * g.Next(),
                g.Next() * kTurn);
        }
    } else {
        if (family != 1) {
            expected = Plate(g, (family == 2 ? 164 : 116) * factor);
        }
        if (family != 2) {
            const unsigned n = family == 1 ? 216 : 160;
            for (double radius : {1., -.71, .32}) {
                Tube(g, n * factor, 80 * factor, Vec(-7, -7, 0), radius, phase);
            }
        }
    }
    for (size_t i = g.triangles_.size(); i > 1; --i) {
        std::swap(g.triangles_[i - 1], g.triangles_[size_t(i * g.Next())]);
    }
    const double scale = std::exp2(12 * g.Next() - 6);
    TrisBuilder  builder;
    builder.PreallocVerticesMem(g.points_.size());
    builder.PreallocIndicesMem(g.triangles_.size() * 3);
    for (const auto& p : g.points_) {
        builder.AddVertex(glm::vec3(p * scale));
    }
    for (const auto& [a, b, c] : g.triangles_) {
        builder.AddFace(a, b, c);
    }
    return builder.Commit();
}

}
#endif
