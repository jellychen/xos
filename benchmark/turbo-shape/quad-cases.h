/**
 * @file quad-cases.h
 * @brief Deterministic triangle complexes with varying topology, shape and connectivity.
 */

#ifndef TS_TEST_QUAD_CASES_H
#define TS_TEST_QUAD_CASES_H

#include <tris/tris-builder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace XOS::TS::Test::QuadCases {

using Vec                  = glm::dvec3;
using Tri                  = std::array<unsigned, 3>;
constexpr double     kTurn = 2 * std::numbers::pi;
constexpr std::array kNames{"panel",  "skew",      "fold",      "wave",   "holes",     "frame",
                            "stairs", "slab",      "prism",     "twist",  "pipe",      "ribbed",
                            "torus",  "wavy-ring", "ellipsoid", "nested", "islands",   "noisy",
                            "skinny", "thin",      "tunnel",    "crease", "trapezoid", "dented"};

/**
 * @brief Constructs indexed fixtures independently of the kernel's primitive generators.
 */
struct Geometry {
    /**
     * @brief Unique case number, pseudorandom stream and family.
     */
    unsigned id_, state_, family_;

    /**
     * @brief Double-precision vertices and oriented input triangles.
     */
    std::vector<Vec> points_;
    std::vector<Tri> triangles_;

    /**
     * @brief Fixed-size deterministic stream, independent of worker scheduling.
     * @param id Global sample number.
     * @param seed Run seed, held constant for before and after comparisons.
     */
    Geometry(unsigned id, unsigned seed)
        : id_(id), state_(id * 2654435761u + seed + 1), family_(id % kNames.size()) {
    }

    /**
     * @brief Generates repeatable random parameters using integer scrambling.
     * @return Real value in [0, 1).
     */
    double Next() {
        unsigned x = (state_ += 0x9e3779b9u);
        x          = (x ^ (x >> 16)) * 0x7feb352du;
        x          = (x ^ (x >> 15)) * 0x846ca68bu;
        return double(x ^ (x >> 16)) / 4294967296.;
    }

    /**
     * @brief Adds a triangulated patch with both diagonal choices represented.
     * @param a First index.
     * @param b Second index.
     * @param c Third index.
     * @param d Fourth index.
     */
    void Cell(unsigned a, unsigned b, unsigned c, unsigned d) {
        if (Next() < .5) {
            triangles_.push_back({a, b, c});
            triangles_.push_back({a, c, d});
        } else {
            triangles_.push_back({b, c, d});
            triangles_.push_back({b, d, a});
        }
    }

    /**
     * @brief Builds closed perforated, folded and thin extrusions.
     * @param family Surface variant.
     */
    void Sheet(unsigned family) {
        const unsigned n = 5 + unsigned(Next() * 5), m = 5 + unsigned(Next() * 4);
        const double   pitch = .8 + .4 * Next(),
                     height  = family == 19 ? .003 + .04 * Next()
                                            : (family == 20 ? 2.5 + 1.5 * Next() : .7 + .6 * Next());
        const double slope = .4 + Next(), phase = Next() * kTurn;
        const auto   live = [&](int i, int j) {
            if (i < 0 || j < 0 || i >= int(n) || j >= int(m)) {
                return false;
            }
            if (family == 20) {
                return !(i % 3 == 1 && i + 1 < int(n) && j && j + 1 < int(m));
            }
            if (family == 4) {
                return !(i % 3 == 1 && j % 3 == 1 && i + 1 < int(n) && j + 1 < int(m));
            }
            if (family == 5) {
                return i == 0 || j == 0 || i + 1 == int(n) || j + 1 == int(m);
            }
            return family != 6 || i + j < int((m + n) / 2);
        };
        std::vector<Vec>      base((n + 1) * (m + 1));
        std::vector<unsigned> slots((n + 1) * (m + 1) * 2, UINT32_MAX);
        const auto            vertex = [&](unsigned i, unsigned j, unsigned layer) {
            auto& index = slots[((n + 1) * j + i) * 2 + layer];
            if (index != UINT32_MAX) {
                return index;
            }
            if (layer) {
                index = unsigned(points_.size());
                points_.push_back(
                    base[j * (n + 1) + i] + Vec(family == 7 ? .35 * slope : 0, 0, height));
                return index;
            }
            double x = i * pitch, y = j, z = 0;
            if (family == 1) {
                x += j * .35 * slope;
            } else if (family == 2) {
                z += std::abs(double(i) - n / 2) * slope;
            } else if (family == 3) {
                z += .6 * std::sin(x + phase) * std::cos(y * .8);
            } else if (family == 17 && i && j && i < n && j < m) {
                x += (Next() - .5) * .48;
                y += (Next() - .5) * .48;
                z = .18 * (Next() - .5);
            } else if (family == 18) {
                x = std::pow(double(i) / n, 2.2) * pitch * n;
            } else if (family == 21) {
                z = (i % 2) * (.8 + .45 * slope);
            } else if (family == 22) {
                x *= 1. + .6 * slope * j / m;
            } else if (family == 23) {
                const double u = x - n * pitch * .5, v = y - m * .5;
                z = -slope * std::exp(-.75 * (u * u + v * v));
            }
            index                 = unsigned(points_.size());
            base[j * (n + 1) + i] = Vec(x, y, z);
            points_.emplace_back(x, y, z);
            return index;
        };
        for (int j = 0; j < int(m); ++j) {
            for (int i = 0; i < int(n); ++i) {
                if (!live(i, j)) {
                    continue;
                }
                const auto a = vertex(i, j, 0), b = vertex(i + 1, j, 0);
                const auto c = vertex(i + 1, j + 1, 0), d = vertex(i, j + 1, 0);
                const auto e = vertex(i, j, 1), f = vertex(i + 1, j, 1);
                const auto g = vertex(i + 1, j + 1, 1), h = vertex(i, j + 1, 1);
                Cell(d, c, b, a);
                Cell(e, f, g, h);
                if (!live(i, j - 1)) {
                    Cell(a, b, f, e);
                }
                if (!live(i + 1, j)) {
                    Cell(b, c, g, f);
                }
                if (!live(i, j + 1)) {
                    Cell(c, d, h, g);
                }
                if (!live(i - 1, j)) {
                    Cell(d, a, e, h);
                }
            }
        }
    }

    /**
     * @brief Builds pipes, polygon caps, star-shaped lofts and periodic knots of genus one.
     * @param family Cross section and closure variant.
     */
    void Sweep(unsigned family) {
        const unsigned n    = 8 + 2 * unsigned(Next() * 6);
        const bool     loop = family == 12 || family == 13, bore = family == 10;
        const unsigned rows = loop ? 14 + unsigned(Next() * 8) : 3 + unsigned(Next() * 5);
        const double radius = .82 + Next() * .35, twist = .35 + Next() * .65, length = 2.1 + Next();
        const auto   id = [=](unsigned i, unsigned j, unsigned layer) {
            return n * (layer * rows + (i % rows)) + j % n;
        };
        for (unsigned k = 0; k <= unsigned(bore); ++k) {
            for (unsigned i = 0; i < rows; ++i) {
                const double t = double(i) / (rows - !loop), angle = kTurn * t;
                for (unsigned j = 0; j < n; ++j) {
                    const double a = kTurn * j / n + (family == 9 ? twist * t : 0);
                    const double r = (k ? .64 : 1) * radius * (family == 11 && j % 2 ? .75 : 1.);
                    if (loop) {
                        const double d = 3 + r * std::cos(a);
                        points_.emplace_back(
                            d * std::cos(angle),
                            d * std::sin(angle),
                            r * std::sin(a) + (family == 13 ? .42 * std::cos(3 * angle) : 0));
                    } else {
                        points_.emplace_back(r * std::cos(a), r * std::sin(a), t * length);
                    }
                }
            }
            for (unsigned i = 0; i < rows - !loop; ++i) {
                for (unsigned j = 0; j < n; ++j) {
                    const auto a = id(i, j, k), b = id(i, j + 1, k), c = id(i + 1, j + 1, k),
                               d = id(i + 1, j, k);
                    if (k || loop) {
                        Cell(d, c, b, a);
                    } else {
                        Cell(a, b, c, d);
                    }
                }
            }
        }
        if (!loop) {
            for (unsigned end = 0; end < 2; ++end) {
                const unsigned row = end ? rows - 1 : 0, pole = points_.size();
                if (!bore) {
                    points_.emplace_back(0, 0, end * length);
                }
                for (unsigned j = 0; j < n; ++j) {
                    const unsigned u = end ? j : j + 1, v = end ? j + 1 : j;
                    if (bore) {
                        Cell(id(row, u, 0), id(row, v, 0), id(row, v, 1), id(row, u, 1));
                    } else {
                        triangles_.push_back({id(row, u, 0), id(row, v, 0), pole});
                    }
                }
            }
        }
    }

    /**
     * @brief Builds a shell with polar singularities and independently chosen axis lengths.
     * @param offset Translation along X.
     * @param scale Signed radius, negative for a cavity.
     */
    void Shell(double offset, double scale) {
        const unsigned n = 8 + 2 * unsigned(Next() * 5), m = n / 2;
        const double r = std::abs(scale), ry = r * (.8 + .4 * Next()), rz = r * (.8 + .4 * Next());
        const unsigned pole = points_.size(), start = triangles_.size();
        points_.emplace_back(offset, 0, -rz);
        for (unsigned i = 1; i < m; ++i) {
            const double v = kTurn * (double(i) / m - .5) * .5;
            for (unsigned j = 0; j < n; ++j) {
                const double a = kTurn * j / n;
                points_.emplace_back(
                    offset + r * std::cos(v) * std::cos(a),
                    ry * std::cos(v) * std::sin(a),
                    rz * std::sin(v));
            }
        }
        const unsigned top = points_.size();
        points_.emplace_back(offset, 0, rz);
        for (unsigned j = 0; j < n; ++j) {
            const unsigned a = pole + 1 + j, b = pole + 1 + (j + 1) % n;
            triangles_.push_back({pole, b, a});
            for (unsigned i = 0; i < m - 2; ++i) {
                Cell(a + i * n, b + i * n, b + (i + 1) * n, a + (i + 1) * n);
            }
            triangles_.push_back({top, a + (m - 2) * n, b + (m - 2) * n});
        }
        if (scale < 0) {
            for (size_t i = start; i < triangles_.size(); ++i) {
                std::swap(triangles_[i][0], triangles_[i][1]);
            }
        }
    }

    /**
     * @brief Generates both structured and irregular input without sharing the remesher's code.
     * @return Unique indexed triangle mesh in floating-point model coordinates.
     */
    std::shared_ptr<Tris> Build() {
        if (family_ >= 8 && family_ < 14) {
            Sweep(family_);
        } else if (family_ >= 14 && family_ <= 16) {
            Shell(0, 1);
            if (family_ == 15) {
                Shell(0, -.5);
            } else if (family_ == 16) {
                Shell(3, .55);
            }
        } else {
            Sheet(family_);
        }

        /*
         * Inject off-center interior stars on a random subset of input triangles.
         * They preserve the geometry exactly and break the original diagonal pattern.
         */
        if ((id_ / kNames.size()) % 3 == 1) {
            const size_t count = triangles_.size();
            for (size_t i = 0; i < count; ++i) {
                if (Next() > .28) {
                    continue;
                }
                const auto [a, b, c] = triangles_[i];
                const auto   v       = unsigned(points_.size());
                const double u = .15 + .35 * Next(), w = .15 + .15 * Next();
                points_.push_back(points_[a] * u + points_[b] * w + points_[c] * (1 - u - w));
                triangles_[i] = {a, b, v};
                triangles_.push_back({b, c, v});
                triangles_.push_back({c, a, v});
            }
        }
        const double scale = std::exp2(12 * Next() - 6);
        const double angle = kTurn * Next();
        const Vec    shift(Next(), Next(), Next());
        TrisBuilder  builder;
        builder.PreallocVerticesMem(points_.size());
        builder.PreallocIndicesMem(3 * triangles_.size());
        for (auto p : points_) {
            const double c = std::cos(angle), s = std::sin(angle);
            builder.AddVertex(
                glm::vec3(scale * (Vec(c * p.x - s * p.y, s * p.x + c * p.y, p.z) + shift)));
        }
        for (auto [a, b, c] : triangles_) {
            builder.AddFace(a, b, c);
        }
        return builder.Commit();
    }

    /**
     * @brief Varies the budget relative to the number of input triangles.
     * @return Maximum number of output quads.
     */
    unsigned Budget() const {
        const auto band = (id_ / kNames.size()) % 5;
        return unsigned(std::max<size_t>(24, triangles_.size() * (4 + band * 3) / 8));
    }
};

}

#endif
