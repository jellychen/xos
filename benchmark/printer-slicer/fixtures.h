/**
 * @file
 * @brief Generates analytic closed meshes for slicer verification and measurement.
 */

#ifndef BENCHMARK_PRINTER_SLICER_FIXTURES_H
#define BENCHMARK_PRINTER_SLICER_FIXTURES_H

#include "components/printer-slicer/printer-slicer.h"

#include <cmath>
#include <numbers>

namespace XOS::PrinterSlicer::Tests {

/**
 * @brief Owns indexed model arrays and provides their borrowed view.
 */
struct Fixture {
    /**
     * @brief Owned positions in millimeters.
     */
    std::vector<glm::dvec3> vertices_;
    /**
     * @brief Owned face indices.
     */
    std::vector<std::array<std::uint32_t, 3>> triangles_;

    /**
     * @brief Borrows the fixture's arrays.
     * @return Mesh view valid while the arrays remain alive and unmodified.
     */
    MeshView View() const noexcept {
        return {vertices_, triangles_};
    }
};

/**
 * @brief Adds two triangles joining opposing vertices of one quadrilateral.
 * @param mesh Destination of appended face indices.
 * @param a First vertex.
 * @param b Second vertex.
 * @param c Third vertex.
 * @param d Fourth vertex.
 */
inline void
Quad(Fixture& mesh, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    mesh.triangles_.push_back({a, b, c});
    mesh.triangles_.push_back({a, c, d});
}

/**
 * @brief Builds a welded prism from a polygon and its triangulated cap.
 * @param shape Polygon points in local XY.
 * @param cap Triangles covering the polygon.
 * @param height Extrusion depth in millimeters.
 * @return Indexed prism mesh.
 */
inline Fixture Prism(
    std::span<const glm::dvec2>                   shape,
    std::span<const std::array<std::uint32_t, 3>> cap,
    double                                        height) {
    Fixture    mesh;
    const auto count = static_cast<std::uint32_t>(shape.size());
    for (const double z : {0.0, height}) {
        for (const auto point : shape) {
            mesh.vertices_.emplace_back(point, z);
        }
    }
    for (const auto& face : cap) {
        mesh.triangles_.push_back({face[2], face[1], face[0]});
        mesh.triangles_.push_back({face[0] + count, face[1] + count, face[2] + count});
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto next = (i + 1) % count;
        Quad(mesh, i, next, next + count, i + count);
    }
    return mesh;
}

/**
 * @brief Generates a rectangular prism for dimensional and G-code tests.
 * @param width X extent.
 * @param depth Y extent.
 * @param height Z extent.
 * @return Closed prism.
 */
inline Fixture Box(double width, double depth, double height) {
    const std::array<glm::dvec2, 4> points{
        {{0, 0}, {width, 0}, {width, depth}, {0, depth}}
    };
    const std::array<std::array<std::uint32_t, 3>, 2> caps{
        {{0, 1, 2}, {0, 2, 3}}
    };
    return Prism(points, caps, height);
}

/**
 * @brief Generates a hollow cylindrical mesh with configurable tessellation.
 * @param sides Angular samples per ring.
 * @param bands Subdivisions over the height.
 * @param height Overall height in millimeters.
 * @return Solid cylindrical shell with an open bore.
 */
inline Fixture Tube(std::uint32_t sides, std::uint32_t bands, double height) {
    Fixture mesh;
    for (std::uint32_t band = 0; band <= bands; ++band) {
        for (const double radius : {12.0, 5.0}) {
            for (std::uint32_t slice = 0; slice < sides; ++slice) {
                const double angle = 2.0 * std::numbers::pi * slice / sides;
                mesh.vertices_.emplace_back(
                    13.0 + radius * std::cos(angle),
                    13.0 + radius * std::sin(angle),
                    height * band / bands);
            }
        }
    }
    for (std::uint32_t i = 0; i < sides; ++i) {
        const auto next = (i + 1) % sides;
        const auto top  = 2 * bands * sides;
        Quad(mesh, i, i + sides, next + sides, next);
        Quad(mesh, top + i, top + next, top + next + sides, top + i + sides);
        for (std::uint32_t band = 0; band < bands; ++band) {
            const auto start = 2 * band * sides;
            Quad(mesh, start + i, start + next, start + next + 2 * sides, start + i + 2 * sides);
            Quad(
                mesh,
                start + i + sides,
                start + i + 3 * sides,
                start + next + 3 * sides,
                start + next + sides);
        }
    }
    return mesh;
}

/**
 * @brief Appends a disjoint component to a fixture without aliasing indices.
 * @param mesh Destination fixture.
 * @param component Source fixture in its final position.
 */
inline void Join(Fixture& mesh, const Fixture& component) {
    const auto base = static_cast<std::uint32_t>(mesh.vertices_.size());
    mesh.vertices_.insert(
        mesh.vertices_.end(), component.vertices_.begin(), component.vertices_.end());
    for (const auto& t : component.triangles_) {
        mesh.triangles_.push_back({base + t[0], base + t[1], base + t[2]});
    }
}

/**
 * @brief Creates a curved wall with 0.27–0.37 mm nominal thickness.
 * @param height Model height in millimeters.
 * @param eccentricity Hole offset along X in millimeters.
 * @return Closed shell with a single through-hole.
 */
inline Fixture ThinAnnulus(double height = 2.0, double eccentricity = 0.05) {
    constexpr std::uint32_t kSides = 128;
    auto                    model  = Tube(kSides, 1, height);
    for (std::size_t i = 0; i < model.vertices_.size(); ++i) {
        auto& point = model.vertices_[i];
        if (i % (2 * kSides) < kSides) {
            point.x = 13.0 + (point.x - 13.0) * (5.32 / 12.0);
            point.y = 13.0 + (point.y - 13.0) * (5.32 / 12.0);
        } else {
            point.x += eccentricity;
        }
    }
    return model;
}

/**
 * @brief Combines an ordinary solid with a thin annulus on the same layers.
 * @param nested Whether to move the solid into the annulus's hole.
 * @return Two independent solid islands sharing the same deposition heights.
 */
inline Fixture MixedThinIslands(bool nested) {
    auto             model = ThinAnnulus();
    auto             box   = nested ? Box(4.0, 4.0, 2.0) : Box(10.0, 10.0, 2.0);
    const glm::dvec3 shift = nested ? glm::dvec3(11.0, 11.0, 0.0) : glm::dvec3(29.0, 8.0, 0.0);
    for (auto& point : box.vertices_) {
        point += shift;
    }
    Join(model, box);
    return model;
}

}

#endif
