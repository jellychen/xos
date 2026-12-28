/**
 * @file solid-revolved-sheet-test.cc
 * @brief Checks angular chart geometry, welded links, winding, nesting and atomic cancellation.
 */

#include "solid-wall-check.h"

#include <iostream>
#include <numbers>
#include <random>

namespace {
using Kernel           = HeldKernel;
constexpr double kPi   = std::numbers::pi;
constexpr double kTurn = 2. * kPi;

/**
 * @brief Creates a sketch segment in axial and radial coordinates.
 * @param a Initial point.
 * @param b Final point.
 * @return Straight segment.
 */
PlanarLine Line(UV a, UV b) {
    return {a, b};
}

/**
 * @brief Builds a single chain about the horizontal sketch axis.
 * @param chain Ordered segments.
 * @param angle Signed extent in radians.
 * @param start Signed initial rotation.
 * @return Owning rotational model.
 */
RevolvedSheet Build(const SketchChain& chain, double angle, double start = 0.) {
    auto sheet = Kernel::RevolveSheet({}, std::span(&chain, 1), {0., 0.}, {1., 0.}, start, angle);
    Check(bool(sheet));
    return std::move(*sheet);
}

/**
 * @brief Checks closed shells, annular sectors and exact poles including orientation inversions.
 */
void Shapes() {
    const SketchChain tube{Line({0., 2.}, {4., 2.})};
    const SketchChain disk{Line({1., 0.}, {1., 3.})};
    const SketchChain ball{
        CircularArc{UV(0.), 2., 0., kPi}
    };
    const SketchChain ring{
        CircularArc{UV(0., 4.), 1., 0., kTurn}
    };
    const SketchChain band{
        Line({0., 1.}, {4., 1.}),
        Line({4., 1.}, {4., 3.}),
        Line({4., 3.}, {0., 3.}),
        Line({0., 3.}, {0., 1.})};
    for (double sign : {-1., 1.}) {
        const auto cylinder = Build(tube, sign * kTurn, .35);
        Check(std::abs(Inspect(cylinder, .002, 2).x - 16. * kPi) < .03);
        const auto sector  = Build(disk, sign * kPi, .21);
        const auto support = sector.Support(0);
        Check(support.ControlNet() && support.ControlNet()->controls_.size() == 4);
        Check(std::abs(Inspect(sector, .002, 1).x - 4.5 * kPi) < .02);
        const auto sphere   = Build(ball, sign * kTurn, .2);
        const auto measured = Inspect(sphere, .006, 0);
        Check(std::abs(measured.x - 16. * kPi) < .1 && std::abs(measured.y - 32. * kPi / 3.) < .1);
        const auto torus = Inspect(Build(ring, sign * kTurn), .012, 0);
        Check(std::abs(torus.x - 16. * kPi * kPi) < .7 && std::abs(torus.y - 8. * kPi * kPi) < .7);
        const auto region = Inspect(Build(band, sign * kTurn), .003, 0);
        Check(std::abs(region.y - 32. * kPi) < .25);
        Inspect(Build(ball, sign * 2.15), .01, 1);
        Inspect(Build(band, sign * 2.15), .01, 2);
        Inspect(Build({Line({0., 0.}, {4., 2.})}, sign * kTurn), .003, 1);
        const auto cusp = Build({Line({0., 0.}, {4., 2.}), Line({4., 2.}, {6., 0.})}, sign * kTurn);
        Check(std::abs(Inspect(cusp, .002, 0).y - 8. * kPi) < .03);
    }
    const std::array nested{SketchChain{CircularArc{UV(0., 4.), .5, 0., kTurn}}, ring};
    const auto cavity = Kernel::RevolveSheet({}, nested, {0., 0.}, {1., 0.}, 0., kTurn).value();
    Check(cavity.Incidence().MaterialRegions() == 1 && cavity.Incidence().Regions().size() == 3);
    Check(std::abs(Inspect(cavity, .012, 0).y - 6. * kPi * kPi) < .9);
    const std::array spaced{tube, SketchChain{Line({0., -6.}, {4., -6.})}};
    const auto       pair = Kernel::RevolveSheet({}, spaced, {0., 0.}, {-1., 0.}, -.4, 2.1);
    Check(pair && pair->Incidence().FaceShells() == 2);
    Inspect(*pair, .01, 2);
    const auto curve = Curve::LineChecked({0., 0., 0.}, {1., 0., 0.}).value();
    Check(!Surface::RevolveNurbs(curve, {}, {1., 0., 0.}, 90.));
    Check(!Surface::RevolveNurbs(curve, {}, {}, 90.));
    Check(!Surface::RevolveNurbs(curve, {}, {0., 0., 1.}, 361.));
    Check(!Surface::RevolveNurbs(curve, {}, {0., 0., 1.}, 0.));
}

/**
 * @brief Exercises crossings, contacts and interrupted builds without modifying retained output.
 */
void Refusals() {
    const SketchChain source{Line({0., 2.}, {2., 3.}), Line({2., 3.}, {4., 1.})};
    const auto        run = [](const SketchChain& chain) {
        return Kernel::RevolveSheet({}, std::span(&chain, 1), {0., 0.}, {1., 0.}, .23, kTurn);
    };
    Check(!run({}));
    Check(!Kernel::RevolveSheet({}, std::span(&source, 1), {}, {1., 0.}, 0., kPi));
    const SketchChain line{source.front()};
    Check(!Kernel::RevolveSheet({}, std::span(&line, 1), {}, {1., 0.}, 0., kTurn - 1.e-5));
    const std::array close{line, SketchChain{Line({0., -2.0001}, {2., -3.0001})}};
    const auto       pair = Kernel::RevolveSheet({}, close, {}, {1., 0.}, 0., kTurn);
    Check(pair && pair->Incidence().FaceShells() == 2);
    Check(!run({Line({1., 0.}, {2., 0.})}));
    Check(!run({Line({0., -1.}, {2., 3.})}));
    Check(!run({Line({0., 2.}, {2., 0.}), Line({2., 0.}, {4., 2.})}));
    Check(!run({Line({0., 1.}, {2., 3.}), Line({2., 3.}, {0., 3.}), Line({0., 3.}, {2., 1.})}));
    Check(!run({Line({0., 1.}, {2., 1.}), Line({3., 1.}, {4., 1.})}));
    Check(!run({
        ConicSegment{{0., 1.}, {2., -1.}, {4., 1.}, 1.}
    }));
    Check(!run({Line({1., 1.}, {1., 1.})}));
    const std::array mirrored{source, SketchChain{Line({0., -2.}, {2., -3.})}};
    Check(!Kernel::RevolveSheet({}, mirrored, {0., 0.}, {1., 0.}, 0., kTurn));
    Check(!Kernel::RevolveSheet({}, mirrored, {0., 0.}, {0., 0.}, 0., 1.));
    Check(!Kernel::RevolveSheet({}, mirrored, {0., 0.}, {1., 0.}, 0., 0.));
    Check(!Kernel::RevolveSheet({}, mirrored, {0., 0.}, {1., 0.}, 0., kTurn + .1));
    Check(!Kernel::RevolveSheet({}, mirrored, {0., 0.}, {1., 0.}, NAN, .3));
    Check(!Kernel::RevolveSheet({}, mirrored, {0., 0.}, {1., 0.}, .3, INFINITY));
    const auto original = run(source).value();
    const auto before   = original.Triangulate(.02);
    Check(before && !original.Triangulate(0.) && !original.Triangulate(1.e-18));
    const auto interrupt = [&](const auto& operation) {
        const auto counter = CancelToken::AfterPolls(UINT64_MAX);
        {
            const WorkScope scope(counter);
            Check(bool(operation()));
        }
        const auto count = counter.Polls().value();
        Check(count >= 2);
        for (std::uint64_t i = 1; i <= count; ++i) {
            const auto      stop = CancelToken::AfterPolls(i);
            const WorkScope scope(stop);
            Check(!operation() && stop.Polls() == i);
        }
    };
    interrupt([&] { return run(source); });
    interrupt([&] { return original.Triangulate(.02); });
    const auto after = original.Triangulate(.02);
    Check(
        after && before.positions_ == after.positions_ && before.weld_ == after.weld_ &&
        before.normals_ == after.normals_ && before.triangles_ == after.triangles_ &&
        before.uvs_ == after.uvs_ && before.triangle_faces_ == after.triangle_faces_);
}

/**
 * @brief Sweeps arbitrary sketch axes and verifies the starting, middle and terminal meridians.
 * @param count Number of independent deterministic fixtures.
 */
void Stress(unsigned count) {
    std::mt19937                           random(302105);
    std::uniform_real_distribution<double> real(1., 6.);
    for (unsigned i = 0; i < count; ++i) {
        const double    r = real(random), h = real(random), next = i % 5 ? real(random) : 0.;
        const double    start = real(random) - 3., sign = i % 2 ? 1. : -1.;
        const double    angle = sign * (i % 3 ? real(random) : kTurn);
        const UV        axis  = glm::normalize(UV(real(random), -real(random)));
        const UV        origin(real(random), real(random)), out(-axis.y, axis.x);
        const double    side = i % 7 ? 1. : -1.;
        const auto      a = origin + side * r * out, b = origin + side * next * out + h * axis;
        const PlaneForm frame{
            {double(i % 47), -4., 5.},
            {            0.,  .8, .6},
            {            1.,  0., 0.}
        };
        const std::array profile{SketchChain{Line(a, b)}};
        auto             sheet = Kernel::RevolveSheet(frame, profile, origin, axis, start, angle);
        if (!sheet) {
            throw std::runtime_error("rejected regular profile " + std::to_string(i));
        }
        const auto n         = glm::cross(frame.du_, frame.dv_);
        const auto radial    = side * (out.x * frame.du_ + out.y * frame.dv_);
        const auto base      = frame.origin_ + origin.x * frame.du_ + origin.y * frame.dv_;
        const auto direction = axis.x * frame.du_ + axis.y * frame.dv_;
        for (unsigned j = 0; j < sheet->Faces().size(); ++j) {
            const auto& face = sheet->Faces()[j];
            Check(sheet->Sources()[j] == glm::uvec2(0));
            const auto u = face.ControlNet()->basis_[0].Range();
            for (double f : {0., .5, 1.}) {
                const double travel = std::abs(angle) == kTurn ? side * kTurn : angle;
                const double theta  = start + travel * (j + f) / sheet->Faces().size();
                const auto   ray    = std::cos(theta) * radial + std::sin(theta) * n;
                for (double v : {0., .25, 1.}) {
                    const auto p        = face.Point(std::lerp(u.x, u.y, f), v).value();
                    const auto expected = base + (v * h) * direction + std::lerp(r, next, v) * ray;
                    Check(glm::distance(p, expected) < 1.e-9);
                }
            }
        }
        const bool full  = std::abs(angle) == kTurn;
        const auto area  = Inspect(*sheet, .035, full && next > 0. ? 2 : 1).x;
        const auto exact = .5 * std::abs(angle) * (r + next) * std::hypot(r - next, h);
        Check(std::abs(area / exact - 1.) < .015);
    }
}
}

/**
 * @brief Runs fixed topology fixtures followed by deterministic stress cases.
 * @param argc Argument count.
 * @param argv Optional number of randomized axis placements.
 * @return Zero when all invariants pass.
 */
int main(int argc, char** argv) {
    const auto count = argc > 1 ? std::stoul(argv[1]) : 512u;
    Shapes();
    Refusals();
    Stress(unsigned(count));
    std::cout << "Verified poles, seams, nested shells, cancellation and " << count
              << " rotations\n";
}
