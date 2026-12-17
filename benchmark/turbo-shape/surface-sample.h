/**
 * @file surface-sample.h
 * @brief Creates indexed test surfaces with closed fans and optional open contours.
 */

#ifndef TS_TEST_SURFACE_SAMPLE_H
#define TS_TEST_SURFACE_SAMPLE_H

#include <surface/mesh.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <stdexcept>

namespace XOS::TS::Test {

/**
 * @brief Selects the topology of a reproducible sample without relying on an import pipeline.
 */
enum class SampleKind {
    /**
     * @brief A rectangular sheet with one outer boundary.
     */
    SHEET,

    /**
     * @brief A periodic tube with two open boundary rings.
     */
    TUBE,

    /**
     * @brief A genus-one closed surface with periodic rows and columns.
     */
    TORUS,

    /**
     * @brief A genus-zero closed solid with polygonal end caps.
     */
    PRISM
};

/**
 * @brief Fails a test in release builds without relying on compiler assertion flags.
 * @param condition Required condition.
 * @param message Description of the failed invariant.
 * @throws std::runtime_error If the condition is false.
 */
inline void RequireSurface(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Builds an oriented grid whose seams reuse vertex handles instead of duplicate points.
 * @param kind Topology and boundary policy.
 * @param columns Number of cells in the first direction, at least three.
 * @param rows Number of cells in the second direction, at least three.
 * @param triangular Whether to split grid quads along alternating diagonals.
 * @param seed Determines the radii, dimensions and winding-preserving shear.
 * @param mixed Split every third quad when the fully triangular mode is off.
 * @return Mesh owned by the caller.
 * @throws std::runtime_error If the sample dimensions or connectivity are invalid.
 */
inline std::shared_ptr<Surface::Mesh> MakeSample(
    SampleKind kind,
    unsigned   columns,
    unsigned   rows,
    bool       triangular,
    unsigned   seed,
    bool       mixed = false) {
    using namespace Surface;
    RequireSurface(columns >= 3 && rows >= 3, "Invalid sample dimensions");
    const bool     wrapX = kind != SampleKind::SHEET;
    const bool     wrapY = kind == SampleKind::TORUS;
    const unsigned width = columns + !wrapX, height = rows + !wrapY;
    auto           mesh = std::make_shared<Mesh>();

    /*
     * The seed changes the geometry while preserving topology. Exact input order is
     * shared with the original implementation for coordinate and handle comparison.
     */
    const double scale = 1. + (seed % 127) / 256.;
    const double shear = ((seed / 127) % 127) / 512.;
    for (unsigned y = 0; y < height; ++y) {
        const double v = double(y) / rows;
        const double b = 2 * std::numbers::pi * v;
        for (unsigned x = 0; x < width; ++x) {
            const double u      = double(x) / columns;
            const double a      = 2 * std::numbers::pi * u;
            const double radius = wrapY ? 3. + std::cos(b) : 1.;
            const double p      = wrapX ? radius * std::cos(a) : u;
            const double q      = wrapX ? radius * std::sin(a) : v;
            const double r      = wrapY ? std::sin(b) : wrapX ? 2 * v - 1 : 0.;
            mesh->AddVertex(scale * p + shear * q, q + shear * r, r);
        }
    }

    const auto vertex = [=](unsigned x, unsigned y) {
        return Vertex((y % height) * width + x % width);
    };
    for (unsigned y = 0; y < rows; ++y) {
        for (unsigned x = 0; x < columns; ++x) {
            const auto a = vertex(x, y), b = vertex(x + 1, y), c = vertex(x + 1, y + 1),
                       d = vertex(x, y + 1);
            if (!triangular && (!mixed || (x + y + seed) % 3 != 0)) {
                RequireSurface(mesh->AddQuad(a, b, c, d).IsValid(), "Grid quad rejected");
            } else if ((x + y + seed) % 2 == 0) {
                RequireSurface(
                    mesh->AddTriangle(a, b, c).IsValid() && mesh->AddTriangle(a, c, d).IsValid(),
                    "Forward grid diagonal rejected");
            } else {
                RequireSurface(
                    mesh->AddTriangle(b, c, d).IsValid() && mesh->AddTriangle(b, d, a).IsValid(),
                    "Reverse grid diagonal rejected");
            }
        }
    }

    if (kind == SampleKind::PRISM) {
        std::vector<Vertex> bottom, top;
        for (unsigned x = 0; x < columns; ++x) {
            bottom.push_back(vertex(columns - 1 - x, 0));
            top.push_back(vertex(x, rows));
        }
        RequireSurface(
            mesh->AddFace(bottom).IsValid() && mesh->AddFace(top).IsValid(), "Cap rejected");
    }
    return mesh;
}

}

#endif
