/**
 * @file solid-carry-compare.cc
 * @brief Validates held bevel carry-on against fixed SolidCraft sections and external SMLib runs.
 */

#include "solid/held/carried-face.h"
#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Keeps assertions active in optimized builds.
 * @param value Condition being checked.
 * @param message Invariant name.
 */
void Require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks both shell incidence and the geometry of every trim.
 * @param body Checked candidate.
 */
void Closed(const Body& body) {
    Require(
        body && body.Shell().IsClosedManifold() && body.Check(CheckLevel::ALL) &&
            body.Volume() > 0.,
        "invalid carry shell");
}

/**
 * @brief Creates the swept plate from SolidCraft's walled_plate example.
 * @param degrees Included angle at the inside corner.
 * @return Six-sided profile extruded twenty units along Z.
 */
HeldBody Wall(double degrees) {
    const double angle = degrees * std::numbers::pi / 180.;
    const double x = 20. + 20. * std::cos(angle), y = 10. + 20. * std::sin(angle);
    Region       region;
    region.outer_ = {
        { 0.,  0.},
        {30.,  0.},
        {30., 10.},
        {20., 10.},
        {  x,   y},
        { 0.,   y}
    };
    return HeldKernel::Hold(Extrude(region, 20.)).value();
}

/**
 * @brief Applies one bevel to the same concave edge as the fixed upstream wall tests.
 * @param body Source plate.
 * @param mode Zero for equal sides, one for two distances and two for an angle.
 * @param first First setback.
 * @param second Other distance or angle in radians.
 * @param flip Reverse the first support.
 * @return Inspected result when the requested bevel is defined.
 */
std::optional<HeldBody>
Bevel(const HeldBody& body, int mode, double first, double second, bool flip) {
    constexpr std::array pick{Point(20., 10., 10.)};
    if (mode == 0) {
        return HeldKernel::ChamferCarryingFace(body, pick, first);
    }
    return HeldKernel::ChamferSidesCarryingFace(
        body, pick, first, mode == 1 ? BlendKind::DISTANCES : BlendKind::ANGLE, second, flip);
}

/**
 * @brief Checks the area of the retained triangle and the priority of the original wall.
 * @param degrees Included angle in degrees.
 * @param mode Section law.
 * @param first First setback.
 * @param second Other distance or angle in radians.
 * @param flip Reverse the two supports.
 */
void CheckWall(double degrees, int mode, double first, double second, bool flip) {
    const auto   stock = Wall(degrees);
    const double angle = degrees * std::numbers::pi / 180.;
    const double other = mode == 0   ? first
                         : mode == 1 ? second
                                     : first * std::sin(second) / std::sin(angle + second);
    const double wall = flip ? other : first, plate = flip ? first : other;
    const auto   source = stock.Native().Volume();
    const auto   result = Bevel(stock, mode, first, second, flip);
    Require(bool(result), "wall refusal");
    const auto& out = result->Native();
    Closed(out);
    const double tip    = std::max(plate - 10., 0.);
    const double height = tip * wall * std::sin(angle) / (plate - wall * std::cos(angle));
    const double added  = 10. * (wall * plate * std::sin(angle) - tip * height);
    Require(std::abs(out.Volume() - source - added) < 1.e-7, "wall section");
    Require(stock.Native().Volume() == source, "wall mutation");
    const auto& points = out.Shell().vertices_;
    for (double z : {0., 20.}) {
        for (const auto p :
             {Point(20. + wall * std::cos(angle), 10. + wall * std::sin(angle), z),
              Point(20. + std::min(10., plate), 10. + height, z)}) {
            Require(
                std::ranges::any_of(points, [&](auto q) { return glm::length(q - p) < 1.e-8; }),
                "wall endpoint");
        }
    }
}

/**
 * @brief Tests a blind circular pocket clipped at the flat outer surface, with a rotated seam.
 */
void CheckCircular() {
    const double    c = std::sqrt(.5);
    const PlaneForm seat{
        {30., 30., 9.5},
        {  c,   c,  0.},
        { -c,   c,  0.}
    };
    const auto stock = Boolean(Box({60., 60., 10.}), Cylinder(20., 1.5, seat), BoolOp::CUT);
    Require(stock && stock->size() == 1, "circular stock");
    const auto           body = HeldKernel::Hold(stock->front()).value();
    constexpr std::array pick{Point(50., 30., 9.5)};
    const auto           out = HeldKernel::ChamferCarryingFace(body, pick, 1.);
    Require(bool(out), "circular refusal");
    Closed(out->Native());
    const double want = 2. * std::numbers::pi * (20. * .375 - (1. - .125) / 6.);
    Require(
        std::abs(out->Native().Volume() - body.Native().Volume() - want) < 1.e-7, "circular fill");
    Require(out->Native().Bounds()->second.z <= 10. + 1.e-9, "circular rim");
}

/**
 * @brief Verifies tilted end traces and exposes the generic fallback's remaining refusals.
 * @param report Print the separate slab-only result for the regression log.
 */
void CheckEnds(bool report) {
    const auto source = Wall(90.);
    for (double dx : {.01, .125, .25, .5, 1.}) {
        glm::dmat4 shear(1.);
        shear[0].z             = dx;
        const auto       stock = source.Transformed(shear).value();
        const std::array picks{Point(20., 10., 10. + dx * 20.)};
        const auto       out = HeldKernel::ChamferCarryingFace(stock, picks, 12.);
        Require(bool(out), "tilted wall refusal");
        const auto& b = out->Native();
        Closed(b);
        Require(std::abs(b.Volume() - 15400.) < 1.e-7, "tilted wall volume");
        for (const auto p : b.Shell().vertices_) {
            Require(
                std::min(std::abs(p.z - dx * p.x), std::abs(p.z - dx * p.x - 20.)) < 1.e-8,
                "tilted end");
        }
        if (report) {
            const auto edge =
                Detail::CarriedFace::Read(stock.Native(), picks[0], {0, BlendKind::CHAMFER, 12.});
            Require(bool(edge), "missing support");
            bool built = false;
            for (unsigned i = 0; i < 2; ++i) {
                if (const auto slab = edge->Extend(stock.Native(), i)) {
                    Closed(slab);
                    Require(std::abs(slab.Volume() - 15400.) < 1.e-7, "tilted slab volume");
                    built = true;
                    break;
                }
            }
            std::cout << "slope=" << dx << " slab_only=" << built << " public=1\n";
        }
    }
}

/**
 * @brief Integrates all fifteen nonempty subsets of four pocket walls, including disconnected
 * picks.
 */
void CheckPocket() {
    const auto cut =
        Boolean(Box({60., 30., 10.}), Box({20., 12., 1.5}, {20., 9., 9.5}), BoolOp::CUT);
    Require(cut && cut->size() == 1, "pocket stock");
    const auto           body = HeldKernel::Hold(cut->front()).value();
    constexpr std::array positions{
        Point(30., 9., 9.5), Point(40., 15., 9.5), Point(30., 21., 9.5), Point(20., 15., 9.5)};
    for (unsigned mask = 1; mask < 16; ++mask) {
        std::array<Point, 4> buffer;
        unsigned             count = 0;
        std::array<int, 2>   active{};
        for (unsigned i = 0; i < 4; ++i) {
            if (mask & (1U << i)) {
                buffer[count++] = positions[i];
                ++active[i % 2];
            }
        }
        const auto selected = std::span(buffer).first(count);
        for (int mode = 0; mode < 4; ++mode) {
            const double floor  = mode == 1 ? .8 : 1.;
            const double wall   = mode == 2 ? .8 : 1.;
            const auto   result = mode == 0 ? HeldKernel::ChamferCarryingFace(body, selected, 1.)
                                            : HeldKernel::ChamferSidesCarryingFace(
                                                body,
                                                selected,
                                                mode == 3 ? 1. : .8,
                                                mode == 3 ? BlendKind::ANGLE : BlendKind::DISTANCES,
                                                mode == 3 ? std::numbers::pi / 4. : 1.,
                                                mode == 2);
            Require(bool(result), "pocket refusal");
            const auto& b = result->Native();
            Closed(b);
            const double q      = 1. - .5 / wall;
            const double linear = .25 * floor * (1. + q);
            const double square = floor * floor * (1. + q + q * q) / 6.;
            const double want =
                linear * (20. * active[0] + 12. * active[1]) - square * (active[0] * active[1]);
            Require(std::abs(b.Volume() - body.Native().Volume() - want) < 1.e-7, "pocket fill");
            Require(b.Bounds()->second.z <= 10. + 1.e-9, "pocket rim");
        }
    }
}

/**
 * @brief Checks invalid dimensions, collapsed wedges, invalid picks and cancellation.
 */
void Refusals() {
    const auto body = Wall(90.);
    for (double d :
         {-1.,
          0.,
          1.e-6,
          1.e6,
          std::numeric_limits<double>::quiet_NaN(),
          std::numeric_limits<double>::infinity()}) {
        Require(!Bevel(body, 0, d, 0., false) && !Bevel(body, 1, 5., d, false), "invalid distance");
    }
    Require(!Bevel(body, 0, 21., 0., false) && !Bevel(body, 2, 5., .001, false), "invalid section");
    Require(!HeldKernel::ChamferCarryingFace(body, {}, 1.), "empty picks");
    const std::array bad{Point(500.)};
    Require(!HeldKernel::ChamferCarryingFace(body, bad, 1.), "far pick");
    Stop      stop;
    WorkScope work(stop);
    stop.Request();
    Require(!Bevel(body, 0, 12., 0., false), "cancelled bevel");
}

/**
 * @brief Exports counts, mass properties and all corners for an independent comparison.
 * @return Zero for a complete sequence or nonzero for truncated input.
 */
int Compare() {
    std::cout << std::setprecision(17);
    int    id, mode, flip;
    double wedge, a, b;
    while (std::cin >> id) {
        if (!(std::cin >> wedge >> mode >> a >> b >> flip)) {
            return 1;
        }
        const auto result = Bevel(Wall(wedge), mode, a, b, flip != 0);
        std::cout << id;
        if (!result) {
            std::cout << " refused\n";
            continue;
        }
        const auto& body = result->Native();
        Closed(body);
        const auto counts = body.Counts();
        std::cout << ' ' << counts.vertices_ << ' ' << counts.edges_ << ' ' << counts.faces_ << ' '
                  << body.Area() << ' ' << body.Volume();
        for (auto p : body.Shell().vertices_) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

}

/**
 * @brief Runs analytic smoke tests or prints the selected external comparison stream.
 * @param argc Number of command-line arguments.
 * @param argv Optional comparison switch.
 * @return Zero after all checks pass.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        return Compare();
    }
    for (double wedge : {90., 120.}) {
        for (double d : {9., 9.9, 10., 10.1, 12.}) {
            CheckWall(wedge, 0, d, 0., false);
        }
        CheckWall(wedge, 1, 5., 15., false);
        CheckWall(wedge, 1, 15., 5., true);
        CheckWall(wedge, 1, 5., 15., true);
    }
    for (double angle : {60., 80., 88.6, 88.7}) {
        CheckWall(90., 2, angle == 60. ? 8. : 5., angle * std::numbers::pi / 180., false);
    }
    CheckWall(120., 2, 8., std::numbers::pi / 4., false);
    CheckWall(90., 2, 8., std::numbers::pi / 3., true);
    CheckEnds(argc == 2 && std::string_view(argv[1]) == "--diagnose");
    CheckPocket();
    CheckCircular();
    Refusals();
    std::cout << "carry chamfers passed\n";
}
