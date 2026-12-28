/**
 * @file variable-caps.cc
 * @brief Replays native planar and tensor loops for variable fillet integrals.
 * @details The benchmark preincludes patch-mass.cc to access its private plane integrator.
 */

#include "variable-reader.h"
#include "solid/query/face-integrals.h"
#include "solid/topo/boundary.h"

#include <algorithm>

#include <iomanip>
#include <iostream>
#include <string_view>

namespace {

using namespace XOS::TS::Solid;

/**
 * @brief Isolates the contribution of curved UV trims without changing the surface.
 * @param support Original tensor, including the extensions beyond the terminal cuts.
 * @param loop Private boundary to replace by endpoint chords after the unmodified replay.
 * @param minimum Original lower ordinate.
 * @param estimate Original scale for the area error.
 * @param distance Distance from the origin to the bounding box.
 * @param reversed Whether to negate the volume contribution.
 * @return True after writing closure, curvature and chord measurements.
 */
bool CompareChords(
    const Surface&   support,
    std::span<Curve> loop,
    double           minimum,
    double           estimate,
    double           distance,
    bool             reversed) {
    const auto end      = [](const Curve& edge) { return edge.Point(edge.Space().Range().y); };
    auto       previous = end(loop.back());
    double     gap = 0., ratio = 0., shift = 0.;
    unsigned   curved = 0;
    for (auto& edge : loop) {
        const auto a = edge.Point(edge.Space().Range().x), b = end(edge);
        if (!previous || !a || !b) {
            return false;
        }
        for (int j = 0; j < 2; ++j) {
            const auto delta = std::abs((*a)[j] - (*previous)[j]);
            const auto limit =
                1.e-12 * (1. + std::max(std::abs((*a)[j]), std::abs((*previous)[j])));
            gap   = std::max(gap, delta);
            ratio = std::max(ratio, delta / limit);
        }
        previous = b;
        if (edge.Space().Degree() == 1) {
            continue;
        }
        ++curved;
        for (const auto& p : edge.Controls()) {
            shift = std::max(shift, std::abs(p.x / p.w - a->x));
        }
        auto chord = Curve::Line(*a, *b);
        if (!chord) {
            return false;
        }
        edge = std::move(*chord);
    }
    std::cout << ' ' << gap << ' ' << ratio << ' ' << curved << ' ' << shift;
    const auto value =
        FaceIntegrals::Compute(support, loop, minimum, estimate, {}, distance, reversed);
    if (value) {
        std::cout << ' ' << value->area_ << ' ' << value->volume_;
    } else {
        std::cout << " refused refused";
    }
    return true;
}

/**
 * @brief Maps the original UV poles to the plane without changing knots or weights.
 * @param plane Native support including its UV scales.
 * @param loop Oriented UV edges in native order.
 * @return Area and signed Z flux, absent on invalid curve or integration failure.
 */
std::optional<glm::dvec2> Spatial(const PlaneForm& plane, std::span<const Curve> loop) {
    const auto count = static_cast<unsigned>(loop.size());
    Boundary   shell;
    auto       geometry = std::make_shared<TrimGeometry>();
    shell.geometry_     = geometry;
    shell.faces_.push_back({
        {plane.origin_, glm::normalize(plane.du_), glm::normalize(plane.dv_)},
        0, 1
    });
    shell.loops_.push_back({0, 0, count});
    for (unsigned i = 0; i < count; ++i) {
        const auto&             curve    = loop[i];
        const auto              controls = curve.Controls();
        std::vector<glm::dvec4> points;
        points.reserve(controls.size());
        for (const auto& p : controls) {
            points.emplace_back(plane.origin_ * p.w + plane.du_ * p.x + plane.dv_ * p.y, p.w);
        }
        shell.vertices_.push_back(glm::dvec3(points.front()) / points.front().w);
        shell.edges_.emplace_back(i, i);
        shell.uses_.push_back({i, i, 0, (i + 1) % count, 0, {}});
        auto& edge = geometry->curves_.emplace_back();
        if (points.size() != 2) {
            edge = Curve::Create(curve.Space(), points);
            if (!edge) {
                return {};
            }
        }
    }
    Detail::Values result{};
    std::size_t    work = 8u << 20;
    if (!Detail::PlaneMass(shell, 0, {}, result, work)) {
        return {};
    }
    return glm::dvec2(result[0], result[1]);
}

}

/**
 * @brief Replays oriented trims with the original support and quadrature scales.
 * @param argc Number of command line arguments.
 * @param argv Optional --bands selects tensor supports.
 * @return Zero for a complete input stream, nonzero for malformed geometry.
 */
int main(int argc, char** argv) {
    const bool bands = argc == 2 && std::string_view(argv[1]) == "--bands";
    if (argc != 1 && !bands) {
        return 1;
    }
    std::cout << std::setprecision(17);
    double sign;
    while (std::cin >> sign) {
        PlaneForm plane;
        double    minimum, estimate, distance;
        unsigned  count;
        std::cin >> minimum >> estimate >> distance;
        Surface support;
        if (bands) {
            const auto u = VariableTests::ReadBasis();
            const auto v = VariableTests::ReadBasis();
            if (!u || !v) {
                return 1;
            }
            support = Surface::Nurbs(*u, *v, VariableTests::ReadPoles(u->Count() * v->Count()));
        } else {
            for (auto* p : {&plane.origin_, &plane.du_, &plane.dv_}) {
                std::cin >> p->x >> p->y >> p->z;
            }
            support = Surface::Plane(plane);
        }
        if (!support) {
            return 1;
        }
        if (!(std::cin >> count) || (bands ? count < 3 || count > 6 : count != 4 && count != 5) ||
            std::abs(sign) != 1.) {
            return 1;
        }
        std::vector<Curve> loop;
        loop.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            const auto basis = VariableTests::ReadBasis();
            if (!basis) {
                return 1;
            }
            auto curve = Curve::Create(*basis, VariableTests::ReadPoles(basis->Count()));
            if (!curve) {
                return 1;
            }
            loop.push_back(std::move(*curve));
        }
        const auto face =
            FaceIntegrals::Compute(support, loop, minimum, estimate, {}, distance, sign < 0.);
        if (face) {
            std::cout << face->area_ << ' ' << face->volume_;
        } else {
            std::cout << "refused refused";
        }
        if (bands) {
            if (!CompareChords(support, loop, minimum, estimate, distance, sign < 0.)) {
                return 1;
            }
            std::cout << '\n';
        } else if (const auto value = Spatial(plane, loop)) {
            std::cout << ' ' << value->x << ' ' << sign * value->y << '\n';
        } else {
            std::cout << " refused refused\n";
        }
    }
    return std::cin.eof() ? 0 : 1;
}
