/**
 * @file tube-test.cc
 * @brief Verifies tube topology, embeddedness, section controls and independent volume formulas.
 */

#include "doctor-fixtures.h"
#include "surface-topology.h"

#include <convert/soup.h>
#include <lathe/tube.h>
#include <surface/doctor/doctor.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <numbers>
#include <string_view>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Lathe;
using namespace XOS::TS::Test;
using Point            = glm::vec3;
constexpr double kTurn = 2 * std::numbers::pi;
const std::array kAxis{Point(0), Point(0, 0, 4)};

/**
 * @brief Verifies the emitted mesh using an independent halfedge representation.
 * @param soup Tube under test.
 * @param boundaries Expected number of open rings.
 * @param euler Expected Euler characteristic.
 * @return Oriented volume for closed examples.
 */
double Check(const std::shared_ptr<Soup>& soup, int boundaries, int euler) {
    RequireSurface(soup && soup->IsManifoldSurface(!boundaries), "Missing or invalid tube");
    const auto mesh = Convert::SoupConversion::ToMesh(soup.get());
    RequireSurface(
        mesh && mesh->VerticesCount() == soup->VerticesCount() &&
            mesh->FacesCount() == soup->FacesCount(),
        "Conversion changed the tube");
    CheckTopology(*mesh, boundaries, euler);
    if (!boundaries) {
        RequireSurface(Surface::Doctor::Inspect(*mesh).IsClean(), "Doctor rejected the tube");
    }
    const auto uv = soup->FacesVerticesUv().View();
    RequireSurface(
        uv.empty() || uv.size() == soup->FacesIndices().View().size(), "Incomplete UV layer");
    for (auto p : uv) {
        RequireSurface(p.x >= 0 && p.x <= 1 && p.y >= 0 && p.y <= 1, "UV outside unit square");
    }
    return boundaries ? 0 : Solids::Volume(*mesh);
}

/**
 * @brief Compares swept volumes with analytic regular polygon prisms and frusta.
 */
void CheckVolumes() {
    for (unsigned i = 0; i < 128; ++i) {
        const size_t sides  = 3 + i % 23;
        const float  radius = .1f + .025f * float(i % 41);
        TubeOptions  options{.sides_ = sides, .divisions_ = 3 + i % 9, .uv_ = bool(i & 1)};
        options.inner_ratio_ = i & 2 ? .65f : 0.f;
        options.end_scale_   = i & 4 ? .5f : 1.f;
        const auto   tube    = Tube::Build(kAxis, radius, options);
        const double volume  = Check(tube, 0, options.inner_ratio_ ? 0 : 2);
        const double area    = .5 * sides * std::sin(kTurn / sides) * radius * radius;
        const double factor  = options.end_scale_;
        const double target  = 4 * area * (1 + factor + factor * factor) / 3 *
                              (1 - double(options.inner_ratio_) * options.inner_ratio_);
        RequireSurface(std::abs(volume - target) < 2.e-6 * target, "Incorrect cylinder volume");
        RequireSurface(tube->FacesVerticesUv().View().empty() == !options.uv_, "UV toggle ignored");
    }
    for (unsigned mask = 0; mask < 4; ++mask) {
        const bool  start = mask & 1, end = mask & 2;
        const int   holes = start + end;
        TubeOptions options{
            .sides_       = 8,
            .divisions_   = 8,
            .inner_ratio_ = .5,
            .hole_start_  = start,
            .hole_end_    = end};
        const double volume = Check(Tube::Build(kAxis, 1, options), 0, 4 - 2 * holes);
        const double target = std::sqrt(8.) * (4 - .25 * (3 + .5 * holes));
        RequireSurface(std::abs(volume - target) < 1.e-5, "Incorrect bore floor");
        options = {.sides_ = 8, .cap_start_ = start, .cap_end_ = end};
        Check(Tube::Build(kAxis, .5, options), 2 - holes, holes);
    }
}

/**
 * @brief Verifies the section shape and texture seam at both open and welded boundaries.
 */
void CheckSections() {
    const auto tube = Tube::Build(kAxis, .125f);
    Check(tube, 0, 2);
    const auto points = tube->Vertices().View();
    const auto uv     = tube->FacesVerticesUv().View();
    const auto aspect = glm::distance(points[0], points[16]) / glm::distance(points[0], points[1]);
    RequireSurface(std::abs(aspect - 1) < .01f, "Density did not target square quads");
    RequireSurface(uv[0].x == 0 && uv[61].x == 1, "Missing angular UV seam");

    const std::array square{glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(1, 1), glm::vec2(-1, 1)};
    const std::array rectangle{
        glm::vec2(-2, -1), glm::vec2(2, -1), glm::vec2(2, 1), glm::vec2(-2, 1)};
    TubeOptions options{.divisions_ = 8, .profile_ = square, .end_profile_ = rectangle};
    const auto  shape = Tube::Build(kAxis, 1, options);
    RequireSurface(std::abs(Check(shape, 0, 2) - 24.) < 1.e-6, "Wrong loft volume");
    RequireSurface(shape->Vertices().View()[16] == Point(-1.5, -1, 2), "Wrong middle section");
    const std::array path{
        TubePoint{Point(0), 1, 0, {}, {}, square},
        TubePoint{Point(0, 0, 4), .5f, float(kTurn / 4), {}, {}, rectangle}
    };
    const auto twisted = Tube::Build(path, {.sides_ = 4, .divisions_ = 16});
    Check(twisted, 0, 2);
    RequireSurface(
        glm::distance(twisted->Vertices().View()[64], Point(.5, -1, 4)) < 1.e-5,
        "Twisted control section lost its angle or radius");
}

/**
 * @brief Integrates the piecewise linear cap meridian as a stack of regular frusta.
 * @param amount Fraction of the available radial space to roll.
 * @param bore Inner radius of a unit tube, or zero for a solid.
 * @param steps Number of chords per quarter arc.
 * @return Volume divided by the area of the unit section.
 */
double CapVolume(double amount, double bore, size_t steps) {
    const double fillet = amount * (bore ? .5 * (1 - bore) : 1.);
    double       result = 0, previous = 0, outer = 1, inner = bore;
    for (size_t k = 1; k <= steps; ++k) {
        const double height = fillet * std::sin(.25 * kTurn * k / steps);
        const double width  = std::sqrt(std::max(0., fillet * fillet - height * height));
        const double a      = 1 - fillet + width;
        const double b      = bore ? bore + fillet - width : 0;
        result += (height - previous) *
                  (a * a + a * outer + outer * outer - b * b - b * inner - inner * inner) / 3;
        outer    = a;
        inner    = b;
        previous = height;
    }
    return result;
}

/**
 * @brief Checks single-pole domes, partial fillets and continuous inner and outer lips.
 */
void CheckRoundovers() {
    for (size_t steps : {1, 2, 6, 12}) {
        for (float bore : {0.f, .5f, .9f}) {
            for (auto amount :
                 {glm::vec2(0, .5), glm::vec2(1, 0), glm::vec2(.3, .7), glm::vec2(1)}) {
                TubeOptions options{
                    .sides_          = 16,
                    .divisions_      = 8,
                    .rounding_       = amount,
                    .round_segments_ = steps,
                    .inner_ratio_    = bore};
                const auto   tube   = Tube::Build(kAxis, 1, options);
                const double volume = Check(tube, 0, bore ? 0 : 2);
                const double area   = 8 * std::sin(kTurn / 16);
                const double expected =
                    area * (4 * (1 - double(bore) * bore) + CapVolume(amount.x, bore, steps) +
                            CapVolume(amount.y, bore, steps));
                RequireSurface(
                    std::abs(volume - expected) < 3.e-6 * expected, "Fillet volume mismatch");
                const float radius = bore ? .5f * (1 - bore) : 1.f;
                const auto  points = tube->Vertices().View();
                const auto  bounds = std::minmax_element(
                    points.begin(), points.end(), [](Point a, Point b) { return a.z < b.z; });
                RequireSurface(
                    std::abs(bounds.first->z + radius * amount.x) < 1.e-6f &&
                        std::abs(bounds.second->z - 4 - radius * amount.y) < 1.e-6f,
                    "Rounded cap moved the wall");
            }
        }
    }
    Check(
        Tube::Build(
            kAxis,
            1,
            {
                .cap_start_ = false, .rounding_ = {1, 1}
    }),
        1,
        1);
    RequireSurface(
        !Tube::Build(
            kAxis,
            1,
            {
                .rounding_ = {-1, 0}
    }) &&
            !Tube::Build(kAxis, 1, {.rounding_ = {1, 1}, .round_segments_ = 0}) &&
            !Tube::Build(kAxis, 1, {.rounding_ = {1, 1}, .round_segments_ = SIZE_MAX}),
        "Invalid roundover accepted");
}

/**
 * @brief Exercises nonplanar closed curves, cubic handles and spiral displacement.
 */
void CheckCurves() {
    std::array<Point, 12> loop;
    for (size_t i = 0; i < loop.size(); ++i) {
        const double angle = kTurn * i / loop.size();
        loop[i] = Point(3 * std::cos(angle), 3 * std::sin(angle), .6 * std::sin(3 * angle));
    }
    for (auto family :
         {TubeSpline::LINEAR, TubeSpline::CATMULL_ROM, TubeSpline::B_SPLINE, TubeSpline::BEZIER}) {
        TubeOptions options{.spline_ = family, .sides_ = 12, .divisions_ = 96, .closed_ = true};
        const auto  torus = Tube::Build(loop, .12f, options);
        RequireSurface(Check(torus, 0, 0) > 0, "Inverted loop");
        RequireSurface(
            torus->VerticesCount() == 1152 && torus->FacesCount() == 1152,
            "Duplicated closing ring");
        const auto uv = torus->FacesVerticesUv().View();
        RequireSurface(uv.front().y == 0 && uv.back().y == 1, "Missing length seam");
        const auto points = torus->Vertices().View();
        for (size_t i = 0; i < points.size(); i += 12) {
            const auto next = (i + 12) % points.size();
            RequireSurface(
                glm::dot(points[i] - points[i + 6], points[next] - points[next + 6]) > 0,
                "Flipped section");
        }
        options.inner_ratio_ = .6f;
        Check(Tube::Build(loop, .12f, options), 0, 0);
    }
    const std::array bezier{
        TubePoint{Point(0), .1f, 0, {}, Point(1, 0, 1)},
        TubePoint{Point(0, 0, 4), .1f, 0, Point(1, 0, -1)}
    };
    const auto arch =
        Tube::Build(bezier, {.spline_ = TubeSpline::BEZIER, .sides_ = 8, .divisions_ = 16});
    Check(arch, 0, 2);
    const auto positions = arch->Vertices().View();
    RequireSurface(
        glm::distance((positions[64] + positions[68]) * .5f, Point(.75, 0, 2)) < 1.e-5,
        "Bezier handles ignored");
    const auto spiral =
        Tube::Build(kAxis, .08f, {.spiral_offset_ = .5f, .spiral_angle_ = float(2 * kTurn)});
    Check(spiral, 0, 2);
    const auto helix = spiral->Vertices().View();
    RequireSurface(
        glm::distance((helix[0] + helix[8]) * .5f, Point(.5, 0, 0)) < 1.e-5, "Wrong spiral offset");
}

/**
 * @brief Tests freehand fitting, transactional projection and density on a taper.
 */
void CheckStroke() {
    const std::array sketch{Point(0), Point(0), Point(.5, .001, 0), Point(1, 0, 0), Point(1, 1, 0)};
    auto             controls = Tube::Stroke(sketch, .1f, .01f);
    RequireSurface(
        controls.size() == 3 && controls[1].position_ == sketch[3], "Stroke fit missed corner");
    const auto hit = [](Point p, Point& point, Point& normal) {
        point  = p + Point(0, 0, 1);
        normal = Point(0, 0, 2);
        return true;
    };
    RequireSurface(
        !Tube::Snap(
            controls,
            [&](Point p, Point& point, Point& normal) {
                return p.y == 0 && hit(p, point, normal);
            }) &&
            controls[0].position_ == Point(0),
        "Projection failure committed a partial path");
    RequireSurface(
        Tube::Snap(controls, hit, .5f) && controls[0].position_.z == 1.05f,
        "Surface offset ignored normal length or local radius");
    Check(
        Tube::Build(
            controls,
            {
                .rounding_ = {1, 1}
    }),
        0,
        2);
    const std::array loop{Point(0), Point(1, 0, 0), Point(1, 1, 0), Point(0, 1, 0), Point(0)};
    auto             closed = Tube::Stroke(loop, .1f, .01f, true);
    RequireSurface(closed.size() == 4, "Duplicate stroke seam");
    Check(Tube::Build(closed, {.closed_ = true}), 0, 0);

    const auto taper = Tube::Build(kAxis, .4f, {.end_scale_ = .125f});
    Check(taper, 0, 2);
    const auto vertices = taper->Vertices().View();
    for (size_t i = 0; i + 16 < vertices.size() - 2; i += 16) {
        const double ratio = glm::distance(vertices[i], vertices[i + 16]) /
                             glm::distance(vertices[i], vertices[i + 1]);
        RequireSurface(ratio > .9 && ratio < 1.1, "Taper density drift");
    }
}

/**
 * @brief Exercises bent tubes with correlated changes to path, wall and end treatments.
 */
void CheckBentTubes() {
    constexpr std::array splines{
        TubeSpline::CATMULL_ROM, TubeSpline::B_SPLINE, TubeSpline::BEZIER, TubeSpline::LINEAR};
    for (unsigned sample = 0; sample < 1000; ++sample) {
        /*
         * Change the phase of a nonplanar loop to exercise tilted end frames and seams.
         */
        std::array<Point, 6> path;
        for (size_t i = 0; i < path.size(); ++i) {
            const double angle = kTurn * i / path.size() + sample * .017;
            path[i] =
                Point(1.5 * std::cos(angle), 1.5 * std::sin(angle), .35 * std::sin(2 * angle));
        }

        /*
         * Welded seams require identical end radii and a periodic frame.
         */
        TubeOptions options;
        options.closed_         = sample % 3 == 1;
        options.sides_          = 5 + sample % 21;
        options.spline_         = splines[sample % splines.size()];
        options.divisions_      = 20 + sample % 44;
        options.rounding_       = {float(sample % 9) / 8, float(sample % 7) / 6};
        options.round_segments_ = 2 + sample % 7;
        options.inner_ratio_    = sample % 2 ? .6f : 0.f;
        options.twist_          = options.closed_ ? 0.f : .025f * float(sample % 50);
        options.end_scale_      = options.closed_ ? 1.f : .75f + .01f * float(sample % 55);

        /*
         * Hollow runs and closed loops have zero Euler characteristic, including
         * the two disjoint shells of a hollow loop.
         */
        const int   euler  = options.closed_ || options.inner_ratio_ ? 0 : 2;
        const float radius = .07f + .001f * float(sample % 61);
        const auto  tube   = Tube::Build(path, radius, options);
        try {
            RequireSurface(Check(tube, 0, euler) > 0, "Nonpositive tube volume");
        } catch (const std::exception&) {
            std::fprintf(stderr, "Bent tube sample %u failed\n", sample);
            throw;
        }
    }
    std::puts("1000 bent tubes passed");
}

/**
 * @brief Rejects undefined frames, impossible budgets and intersecting surfaces.
 */
void CheckFailures() {
    const std::array crossing{Point(-1, -1, 0), Point(1, 1, 0), Point(1, -1, 0), Point(-1, 1, 0)};
    const std::array cusp{Point(0), Point(1), Point(0)};
    const std::array invalid{Point(0), Point(std::numeric_limits<float>::infinity())};
    const std::array bow{glm::vec2(-1, -1), glm::vec2(1, 1), glm::vec2(-1, 1), glm::vec2(1, -1)};
    RequireSurface(
        !Tube::Build(crossing, .08f, {.spline_ = TubeSpline::LINEAR}), "Crossing accepted");
    RequireSurface(
        !Tube::Build(cusp, .1f) && !Tube::Build(invalid, .1f), "Undefined path accepted");
    RequireSurface(
        !Tube::Build(kAxis, 0) && !Tube::Build(kAxis, 1, {.inner_ratio_ = 1}),
        "Bad radius accepted");
    RequireSurface(!Tube::Build(kAxis, 1, {.profile_ = bow}), "Bow tie section accepted");
    RequireSurface(
        !Tube::Build(kAxis, 1, {.sides_ = SIZE_MAX}) &&
            !Tube::Build(kAxis, 1, {.divisions_ = SIZE_MAX}) &&
            !Tube::Build(kAxis, 1, {.max_faces_ = 10}),
        "Budget ignored");
}

}

/**
 * @brief Runs analytic and independent topology checks on all tube families.
 * @param argc Argument count including the executable.
 * @param argv Pass --stress to include the full set of bent tubes.
 * @return Zero when all checks pass.
 */
int main(int argc, char** argv) {
    try {
        const bool stress = argc == 2 && std::string_view(argv[1]) == "--stress";
        RequireSurface(argc == 1 || stress, "Usage: ts-tube-test [--stress]");
        CheckVolumes();
        CheckSections();
        CheckRoundovers();
        CheckCurves();
        CheckStroke();
        CheckFailures();
        if (stress) {
            CheckBentTubes();
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Tube failure: %s\n", error.what());
        return 1;
    }
}
