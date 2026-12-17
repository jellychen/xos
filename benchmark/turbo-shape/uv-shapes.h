/**
 * @file uv-shapes.h
 * @brief Creates deterministic triangulated test surfaces without a modeling kernel dependency.
 */

#ifndef TS_TEST_UV_SHAPES_H
#define TS_TEST_UV_SHAPES_H

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <vector>

namespace XOS::TS::Test {

/**
 * @brief Families.
 */
inline constexpr std::array kFamilies = {"plane",  "saddle",    "wave",      "dome",    "cylinder",
                                         "cone",   "sphere",    "ellipsoid", "torus",   "helicoid",
                                         "spiral", "extrusion", "ripple",    "terrain", "crease",
                                         "seam",   "annulus",   "puncture",  "islands", "box"};

/**
 * @brief Stores positions, triangle indices and explicit cuts separately from UV destinations.
 */
struct Shape {
    /**
     * @brief Point coordinates in model space.
     */
    std::vector<std::array<float, 3>> points_;

    /**
     * @brief Triangle data in traversal order.
     */
    std::vector<std::array<unsigned, 3>> triangles_;

    /**
     * @brief Seams in storage order.
     */
    std::vector<std::array<unsigned, 2>> seams_;
};

/**
 * @brief Emits a square with an optional opposite diagonal.
 * @param shape Destination triangle buffer.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @param d Fourth vertex in circular order.
 * @param reverse Selects the diagonal through the second vertex.
 */
inline void Quad(Shape& shape, unsigned a, unsigned b, unsigned c, unsigned d, bool reverse) {
    if (reverse) {
        shape.triangles_.push_back({a, b, d});
        shape.triangles_.push_back({b, c, d});
    } else {
        shape.triangles_.push_back({a, b, c});
        shape.triangles_.push_back({a, c, d});
    }
}

/**
 * @brief Generates a reproducible surface from a family index and a sample number.
 * @param kind Index into kFamilies.
 * @param sample Sequence number within the family.
 * @param resolution Multiplier of each parametric grid dimension.
 * @return Owned mesh with boundary seams, holes or disjoint pieces as requested by its family.
 */
inline Shape Generate(size_t kind, unsigned sample, unsigned resolution) {
    /*
     * Pi.
     */
    constexpr double kPi = std::numbers::pi;
    std::mt19937     rng(0x59e23u + sample * 1777u + static_cast<unsigned>(kind));
    auto             random = [&]() { return static_cast<double>(rng()) / 4294967296.0; };
    const double     a = .85 + random(), b = .72 + random(), c = .24 + .58 * random(),
                 phase   = 6 * random();
    const unsigned width = (5 + rng() % 15) * resolution, height = (5 + rng() % 13) * resolution;
    Shape          shape;
    if (kind == 19) {
        for (unsigned i = 0; i < 8; ++i) {
            shape.points_.push_back(
                {float((i & 1) * a), float(((i >> 1) & 1) * b), float(((i >> 2) & 1) * c)});
        }

        for (unsigned axis = 0; axis < 3; ++axis) {
            const unsigned x = 1u << axis, y = 1u << ((axis + 1) % 3), z = 1u << ((axis + 2) % 3);
            Quad(shape, 0, y, x + y, x, false);
            Quad(shape, z, x + z, x + y + z, y + z, false);
            for (unsigned i = 0; i < 8; ++i) {
                if (!(i & x)) {
                    shape.seams_.push_back({i, i + x});
                }
            }
        }

        return shape;
    }
    const bool     loop   = kind == 16;
    const unsigned stride = width + !loop;
    for (unsigned piece = 0; piece < 1u + (kind == 18); ++piece) {
        const unsigned offset = static_cast<unsigned>(shape.points_.size());
        for (unsigned j = 0; j <= height; ++j) {
            for (unsigned i = 0; i < stride; ++i) {
                const double u = double(i) / width, v = double(j) / height;
                const double t = (u - .5) * 2 * kPi, h = (v - .5) * 2, x = (u - .5) * 2;
                const double r  = std::hypot(x, h);
                double       px = x, py = h, pz = 0;
                switch (kind) {
                case 0: break;
                case 1: pz = x * h; break;
                case 2: pz = .35 * std::sin(t + phase) * std::cos(3 * h); break;
                case 3: pz = std::exp(-r * r * 2); break;
                case 4:
                    px = std::cos(t);
                    py = std::sin(t);
                    pz = h;
                    break;
                case 5:
                    px = (1 - .7 * v) * std::cos(t);
                    py = (1 - .7 * v) * std::sin(t);
                    pz = h;
                    break;
                case 6:
                case 7: {
                    const double lat = h * 1.39;
                    px               = std::cos(lat) * std::cos(t);
                    py               = std::cos(lat) * std::sin(t);
                    pz               = std::sin(lat);
                    if (kind == 6) {
                        py *= a / b;
                        pz *= a / c;
                    }
                    break;
                }
                case 8:
                    px = (1 + .28 * std::cos(h * kPi)) * std::cos(t);
                    py = (1 + .28 * std::cos(h * kPi)) * std::sin(t);
                    pz = std::sin(h * kPi);
                    break;
                case 9:
                    px = (.3 + v) * std::cos(t);
                    py = (.3 + v) * std::sin(t);
                    pz = t;
                    break;
                case 10:
                    px = (.2 + u) * std::cos(2 * t);
                    py = (.2 + u) * std::sin(2 * t);
                    pz = h;
                    break;
                case 11: pz = .35 * std::sin(1.5 * t + phase); break;
                case 12: pz = .25 * std::cos(r * 7); break;
                case 13: pz = .12 * (random() - .5); break;
                case 14: pz = std::abs(x); break;
                case 15: pz = .13 * std::cos(3 * x + h); break;
                case 16:
                    px = (.45 + v) * std::cos(-t);
                    py = (.45 + v) * std::sin(-t);
                    pz = .15 * std::sin(3 * t);
                    break;
                case 17: pz = .2 * x * h; break;
                case 18:
                    px *= 1 + piece * .35;
                    pz = .2 * std::sin(h + phase + piece);
                    break;
                }
                shape.points_.push_back({float(a * px + 5 * piece), float(b * py), float(c * pz)});
            }
        }

        for (unsigned j = 0; j < height; ++j) {
            for (unsigned i = 0; i < width; ++i) {
                if (kind == 17 && i >= width / 3 && i < width * 2 / 3 && j >= height / 3 &&
                    j < height * 2 / 3) {
                    continue;
                }
                const unsigned left  = offset + j * stride + i,
                               right = offset + j * stride + (i + 1) % stride;
                Quad(shape, left, right, right + stride, left + stride, (rng() & 1) != 0);
                if (kind == 15 && i == width / 2) {
                    shape.seams_.push_back({left, left + stride});
                }
            }
        }
    }

    return shape;
}
}

#endif
