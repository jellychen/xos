/**
 * @file query-scale.cc
 * @brief Times varying rays on analytically known caps and alternating radial walls.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <glm/geometric.hpp>

namespace {

using namespace XOS::TS::Solid;
using Clock = std::chrono::steady_clock;

/**
 * @brief Builds a star-shaped polygon whose every radial line crosses its rim once.
 * @param sides Even number of side walls.
 * @return Closed prism over the alternating radii.
 * @throws std::runtime_error On any failed manifold or topology check.
 */
Body RadialPrism(unsigned sides) {
    Region region;
    region.outer_.reserve(sides);
    for (unsigned i = 0; i < sides; ++i) {
        const auto angle = 2. * std::numbers::pi * i / sides;
        region.outer_.push_back((i % 2 ? 10. : 12.) * glm::dvec2(std::cos(angle), std::sin(angle)));
    }
    const auto body = Extrude(region, 4.);
    if (!body || !body.Shell().IsClosedManifold() || body.Shell().faces_.size() != sides + 2) {
        throw std::runtime_error("Radial prism rejected");
    }
    return body;
}

/**
 * @brief Varies the ray origin and checks either both crossings or the first selected entity.
 * @param body Valid radial prism.
 * @param query Prepared index of the prism.
 * @param cap Selects vertical rays through the caps or radial rays crossing the rim.
 * @param count Number of changing rays.
 * @param pick Request topology and normal information for the first hit.
 * @return Largest Cartesian hit error.
 * @throws std::runtime_error On a missing intersection or wrong face.
 */
double Sweep(const Body& body, const BodyQuery& query, bool cap, unsigned count, bool pick) {
    const auto& shell = body.Shell();
    const auto  sides = unsigned(shell.faces_.size() - 2);
    double      error = 0.;
    for (unsigned i = 0; i < count; ++i) {
        const auto       j   = (i * 1229u) % sides;
        const auto&      a   = shell.vertices_[j];
        const auto&      b   = shell.vertices_[(j + 1) % sides];
        const double     t   = .125 + .75 * ((i * 491u) % 65521u) / 65521.;
        const auto       rim = (1. - t) * a + t * b;
        const glm::dvec3 h{0., 0., .5 + 3. * t}, z{0., 0., 1.};
        const auto       first  = cap ? t * rim + 4. * z : rim + h;
        const auto       last   = cap ? t * rim : h - rim;
        const auto       origin = cap ? first + z : 2. * rim + h;
        if (pick) {
            const PickRay ray{origin, last - first};
            const auto    result = query.FireRays(std::span(&ray, 1));
            const auto&   item   = result.at(0);
            if (item.status_ != PickStatus::HIT || item.hit_.face_ != (cap ? 1 : j + 2) ||
                item.edge_ || item.vertex_ || glm::dot(item.normal_, last - first) >= 0.) {
                throw std::runtime_error("Unexpected selected entity");
            }
            error = std::max(error, glm::distance(first, item.hit_.point_));
            continue;
        }
        const auto hits = query.Ray(origin, last - first, 1.e-8);
        if (!hits || hits->size() != 2 || (*hits)[0].face_ != (cap ? 1 : j + 2) ||
            (*hits)[1].face_ != (cap ? 0 : (j + sides / 2) % sides + 2)) {
            throw std::runtime_error("Unexpected face crossing");
        }
        error = std::max(
            {error,
             glm::distance(first, (*hits)[0].point_),
             glm::distance(last, (*hits)[1].point_)});
    }
    return error;
}

}

/**
 * @brief Reports the median cost including ray generation and validation.
 * @param argc Argument count.
 * @param argv Optional --pick enables selection with entity checks.
 * @return Zero for all four sizes within the world-space error limit.
 */
int main(int argc, char** argv) {
    const bool pick = argc == 2 && std::string_view(argv[1]) == "--pick";
    std::cout << std::setprecision(16) << "faces,group,rays,setup_ns,median_ns,max_error\n";
    for (unsigned n : {64u, 256u, 1024u, 4096u}) {
        const auto      body  = RadialPrism(n);
        const auto      start = Clock::now();
        const BodyQuery query(body);
        const auto      setup =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        for (bool cap : {false, true}) {
            constexpr unsigned    kRays = 10000;
            std::array<double, 5> times{};
            double                error = Sweep(body, query, cap, 100, pick);
            for (auto& value : times) {
                const auto begin = Clock::now();
                error            = std::max(error, Sweep(body, query, cap, kRays, pick));
                value =
                    std::chrono::duration<double, std::nano>(Clock::now() - begin).count() / kRays;
            }
            std::sort(times.begin(), times.end());
            std::cout << n + 2 << ',' << (cap ? "cap" : "wall") << ',' << kRays << ',' << setup
                      << ',' << times[2] << ',' << error << std::endl;
            if (!(error < 1.e-8)) {
                return 1;
            }
        }
    }
    return 0;
}
