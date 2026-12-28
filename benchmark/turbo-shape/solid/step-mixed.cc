/**
 * @file step-mixed.cc
 * @brief SOLID-008 checks independent STEP geometry alongside manifold bodies.
 */

#include "solid/solid.h"

#include <algorithm>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Checks every owned model and the independent parametric data.
 * @param source Original document.
 * @param read Complete result of a memory or file round trip.
 */
void Compare(const Geometry& source, const Geometry& read) {
    if (!read || source.bodies_.size() != read.bodies_.size() ||
        source.curves_.size() != read.curves_.size() ||
        source.surfaces_.size() != read.surfaces_.size() ||
        source.circular_sheets_.size() != read.circular_sheets_.size()) {
        std::cerr << "read status " << int(read.status_) << '\n';
        throw std::runtime_error("lost or duplicated STEP geometry");
    }
    for (std::size_t i = 0; i < source.bodies_.size(); ++i) {
        const auto& a = source.bodies_[i];
        const auto& b = read.bodies_[i];
        if (!a.Check() || !b.Check() || std::abs(a.Volume() - b.Volume()) > 1.e-8 ||
            std::abs(a.Area() - b.Area()) > 1.e-8 ||
            glm::distance(a.Centroid(), b.Centroid()) > 1.e-9) {
            throw std::runtime_error("changed solid");
        }
    }
    for (std::size_t i = 0; i < source.circular_sheets_.size(); ++i) {
        if (std::abs(source.circular_sheets_[i].Area() - read.circular_sheets_[i].Area()) >
            1.e-10) {
            throw std::runtime_error("changed sheet");
        }
    }
    for (std::size_t i = 0; i < source.curves_.size(); ++i) {
        const auto& a = source.curves_[i];
        const auto& b = read.curves_[i];
        if (!std::ranges::equal(a.Space().Knots(), b.Space().Knots()) ||
            a.Controls().size() != b.Controls().size() ||
            a.Space().Degree() != b.Space().Degree()) {
            throw std::runtime_error("changed rational sketch");
        }
        for (std::size_t j = 0; j < a.Controls().size(); ++j) {
            const auto x = a.Controls()[j], y = b.Controls()[j];
            if (x.w != y.w || x / x.w != y / y.w) {
                throw std::runtime_error("changed Cartesian poles");
            }
        }
        for (unsigned j = 0; j <= 256; ++j) {
            const auto   range = a.Space().Range();
            const double t     = std::lerp(range.x, range.y, j / 256.);
            if (glm::distance(a.Point(t).value(), b.Point(t).value()) > 1.e-13) {
                throw std::runtime_error("changed circle");
            }
        }
    }
    for (std::size_t i = 0; i < source.surfaces_.size(); ++i) {
        const auto* net   = std::get_if<Tensor>(source.surfaces_[i].Form());
        const auto* other = std::get_if<Tensor>(read.surfaces_[i].Form());
        if (net && (!other || net->controls_ != other->controls_)) {
            throw std::runtime_error("changed tensor");
        }
        for (unsigned j = 0; j <= 16; ++j) {
            for (unsigned k = 0; k <= 16; ++k) {
                const auto a = source.surfaces_[i].Point(j / 16., k / 16.);
                const auto b = read.surfaces_[i].Point(j / 16., k / 16.);
                if (!a || !b || glm::distance(*a, *b) > 1.e-12) {
                    throw std::runtime_error("changed surface");
                }
            }
        }
    }
}

/**
 * @brief Requires failures to leave no partial import or modified output buffer.
 * @param source Mixed STEP input.
 * @param bytes Valid serialization.
 */
void CheckFailures(Geometry source, std::string bytes) {
    std::string output = "retain";
    source.surfaces_.push_back(Surface::Plane());
    if (SaveGeometry(source, GeometryFormat::STEP, output) || output != "retain") {
        throw std::runtime_error("dropped unsupported surface");
    }
    const auto pos = bytes.find("GEOMETRIC_SET('',(");
    if (pos == bytes.npos) {
        throw std::runtime_error("missing independent set");
    }
    const auto first = bytes.find('#', pos);
    const auto end   = bytes.find_first_of(",)", first);
    for (const std::string replacement :
         {std::string("#9999999"),
          std::string("#14"),
          bytes.substr(first, end - first) + "," + bytes.substr(first, end - first)}) {
        auto broken = bytes;
        broken.replace(first, end - first, replacement);
        const auto read = LoadGeometry(broken);
        if (read || !read.bodies_.empty() || !read.curves_.empty() || !read.surfaces_.empty()) {
            throw std::runtime_error("partial STEP import");
        }
    }
}
}

/**
 * @brief Exercises the reported tube, tapered plug and shelled plug.
 * @param argc Includes an optional temporary STEP file.
 * @param argv Test output path owned by the caller.
 * @return Zero for successful memory and file round trips.
 */
int main(int argc, char** argv) {
    const double slope = std::tan(std::numbers::pi / 18.);
    const auto   plug  = Frustum(
        5. + 4. * slope,
        5. - 12. * slope,
        16.,
        {
            {0., 0., -4.},
            {1., 0.,  0.},
            {0., 1.,  0.}
    });
    const std::size_t ends[] = {0, 1};
    const auto        circle =
        Curve::Arc({0., 0., 0.}, {5., 0., 0.}, {0., 0., 1.}, 2. * std::numbers::pi, 4).value();
    const auto       line  = Basis::Uniform(1).value();
    const glm::dvec4 net[] = {
        {0, 0, 1, 1},
        {2, 0, 4, 2},
        {0, 2, 3, 1},
        {1, 2, 4, 1}
    };
    const auto patch = Surface::Nurbs(line, line, net);
    unsigned   cases = 0;
    for (const auto& solid : {Tube(5., 4., 16.), plug, Shell(plug, ends, -1.)}) {
        for (unsigned mask = 0; mask < 8; ++mask) {
            Geometry source;
            source.bodies_ = {Box({40., 40., 40.}), solid};
            if (mask & 1) {
                source.curves_.push_back(circle);
                if (mask & 2) {
                    source.curves_.push_back(Curve::Line({-1., 2., 3.}, {4., 5., 6.}).value());
                }
            }
            if (mask & 2) {
                source.surfaces_ = {
                    patch,
                    Surface::Axial({AxialKind::SPHERE, 4.}
                    ),
                    Surface::Axial(
                        {AxialKind::TORUS, 8., 1., 1., {4., 5., 6.}, {0., 1., 0.}, {1., 0., 0.}}
                    )
                };
            }
            if (mask & 4) {
                source.circular_sheets_.push_back({{}, 5., 3.});
            }
            std::string bytes;
            if (!SaveGeometry(source, GeometryFormat::STEP, bytes)) {
                throw std::runtime_error("mixed STEP write");
            }
            const auto read = LoadGeometry(bytes);
            Compare(source, read);
            if (mask & 1) {
                CheckFailures(source, bytes);
            }
            if (!SaveGeometry(read, GeometryFormat::AUTO, bytes)) {
                throw std::runtime_error("mixed STEP rewrite");
            }
            Compare(source, LoadGeometry(bytes));
            if (argc == 2) {
                if (!SaveGeometryFile(source, argv[1])) {
                    throw std::runtime_error("mixed STEP file write");
                }
                Compare(source, LoadGeometryFile(argv[1]));
            }
            ++cases;
        }
    }
    std::cout << "SOLID-008 " << cases << " documents passed\n";
}
