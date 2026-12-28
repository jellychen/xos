/**
 * @file solid-path-sheet-test.cc
 * @brief Verifies section transport, welded boundaries, analytic points and atomic failure.
 */

#include "solid-wall-check.h"

#include <iostream>
#include <numbers>
#include <random>

namespace {
using Kernel          = HeldKernel;
constexpr auto kFixed = SweepFrame::TRANSLATE;

/**
 * @brief Two lines meeting at a hard corner.
 * @return Connected planar profile.
 */
SketchChain Corner() {
    return {
        PlanarLine{UV(-1., 0.), UV(1., 0.)},
        PlanarLine{ UV(1., 0.), UV(1., 1.)}
    };
}

/**
 * @brief Checks sections clipped to both bisectors along a three-dimensional route.
 */
void Turns() {
    const std::array points{Point(0.), Point(0., 0., 5.), Point(6., 0., 5.), Point(6., 7., 5.)};
    const std::array path{PointPiece{points}};
    const std::array chain{SketchChain{Corner().front()}};
    const auto       sheet = Kernel::SweepSheet({}, chain, path).value();
    Check(sheet.Faces().size() == 3 && sheet.PathInU());
    Check(std::abs(Inspect(sheet, .01, 1).x - 36.) < 1.e-6);
    for (unsigned j = 0; j < 3; ++j) {
        Check(sheet.PathSpan(j) == j && sheet.Sources()[j] == glm::uvec2(0));
        const auto& surface = sheet.Faces()[j];
        for (double t : {0., .25, .5, 1.}) {
            const auto       x = 2. * t - 1.;
            const std::array expected{
                Point(x, 0., 0.),
                Point(x, 0., 5. - x),
                Point(6., 0., 5. - x),
                Point(6., 7., 5. - x)};
            for (double u : {0., .5, 1.}) {
                const auto p = surface.Point(u, t).value();
                Check(glm::distance(p, glm::mix(expected[j], expected[j + 1], u)) < 1.e-11);
            }
        }
    }
    const std::array chains{
        Corner(), SketchChain{CircularArc{UV(0., -1.), .4, 0., 2. * std::numbers::pi}}};
    const auto pair = Kernel::SweepSheet({}, chains, path).value();
    Check(pair.Incidence().FaceShells() == 2);
    Inspect(pair, .01, 3);
    const std::array ring{SketchChain{CircularArc{UV(0.), .6, 0., 2. * std::numbers::pi}}};
    const auto       tube = Kernel::SweepSheet({}, ring, path).value();
    Check(std::abs(Inspect(tube, .005, 2).x / (1.2 * std::numbers::pi * 18.) - 1.) < .005);
}

/**
 * @brief Checks reversed interpolation, exact isocurves, source indices and a wide rational net.
 */
void Sections() {
    const std::array chain{Corner()};
    const std::array points{Point(9., 4., 7.), Point(7., 5., 4.), Point(8., 6., 1.)};
    const std::array path{
        PointPiece{points, {}, true, true}
    };
    const auto sheet = Kernel::SweepSheet({}, chain, path, kFixed).value();
    Check(!sheet.PathInU() && sheet.Faces().size() == 4);
    Inspect(sheet, .02, 1);
    for (unsigned i = 0; i < 4; ++i) {
        const auto& surface = sheet.Faces()[i];
        Check(sheet.PathSpan(i) == i / 2 && sheet.Sources()[i] == glm::uvec2(0, i % 2));
        Check(surface.ControlNet()->basis_[0].Range() == UV(i % 2, 1 + i % 2));
        const auto start = Point(i % 2 ? 1. : -1., 0., 0.);
        for (unsigned j = 0; j < 2; ++j) {
            const auto expected = start + points[2 - i / 2 - j] - points.back();
            Check(glm::distance(surface.Point(i % 2, j).value(), expected) < 1.e-11);
        }
    }
    const std::array linear{
        SketchChain{
                    PlanarLine{UV(0.), UV(1., 0.)},
                    PlanarLine{UV(1., 0.), UV(3., 0.)},
                    PlanarLine{UV(3., 0.), UV(5., 0.)},
                    PlanarLine{UV(5., 0.), UV(5., 2.)}}
    };
    const std::array normal{*Curve::Line(Point(0.), Point(0., 0., 4.))};
    for (auto frame : {SweepFrame::FOLLOW, kFixed}) {
        const auto run = Kernel::SweepSheet({}, linear, normal, frame).value();
        Check(run.Faces().size() == 2 && run.Sources()[0].y == 0 && run.Sources()[1].y == 3);
        const auto& basis = run.Faces().front().ControlNet()->basis_[run.PathInU()];
        Check(
            basis.Range() == UV(0., 3.) && basis.Count() == 4 && basis.Knots()[2] == 1. &&
            basis.Knots()[3] == 2.);
        Check(std::abs(Inspect(run, .01, 1).x - 28.) < 1.e-6);
    }
    std::vector<glm::dvec4> poles;
    std::vector<double>     knots{2., 2., 2.};
    for (unsigned i = 0; i < 65; ++i) {
        const auto w = .75 + .125 * (i % 7);
        poles.emplace_back(w * Point(i, std::sin(i), 0.), w);
        if (i > 1 && i < 64) {
            knots.push_back(1. + i);
        }
    }
    knots.insert(knots.end(), 3, 66.);
    const auto curve    = Curve::Adopt(Basis::Create(2, knots).value(), std::move(poles)).value();
    const auto rail     = PathCurves(path).front();
    const auto native   = Surface::TranslateNurbs(curve, rail);
    const auto anchored = SweepSurface(curve, rail);
    for (double u : {2., 3.25, 34., 65.5, 66.}) {
        for (double v : {0., .17, .75, 1.}) {
            const auto sum = curve.Point(u).value() + rail.Point(v).value();
            Check(glm::distance(native.Point(u, v).value(), sum) < 1.e-11);
            Check(glm::distance(anchored.Point(u, v).value(), sum - points.back()) < 1.e-11);
        }
    }
}

/**
 * @brief Rejects folded surfaces, overlapping chains and disconnected paths without side effects.
 */
void Refusals() {
    const std::array chain{Corner()};
    const auto run = [&](std::initializer_list<Point> p, SweepFrame frame = SweepFrame::FOLLOW) {
        const std::array path{PointPiece{std::span(p)}};
        return Kernel::SweepSheet({}, chain, path, frame);
    };
    const Point a(0.), b(0., 0., 4.);
    Check(!run({}) && !run({a, a}) && !run({a, b, a}));
    Check(!run({a, b}, SweepFrame::DIRECTION) && !run({a, Point(1., 0., 0.)}));
    Check(!run({a, b, Point(0., 0., 1.)}, kFixed) && !run({a, b, Point(.1, 0., 4.)}));
    Check(!run({a, b, Point(5., 0., 4.), Point(5., 0., 0.), a}));
    Check(!run({a, b, Point(NAN, 0., 4.)}, kFixed));
    const std::array gap{*Curve::Line(a, b), *Curve::Line(Point(0., 0., 4.1), Point(0., 0., 7.))};
    Check(!Kernel::SweepSheet({}, chain, gap, kFixed));
    const std::array knots{0., 0., .25, .75, 1., 1.};
    const std::array stopped{
        Curve::Adopt(
            Basis::Create(1, knots).value(), {{a, 1.}, {.5 * b, 1.}, {.5 * b, 1.}, {b, 1.}}
              )
            .value()
    };
    Check(!Kernel::SweepSheet({}, chain, stopped, kFixed));
    const std::array reverse{
        Curve::Adopt(*Basis::Uniform(2), {{a, 1.}, {0., 1., 6., 1.}, {b, 1.}}
         ).value()
    };
    Check(!Kernel::SweepSheet({}, chain, reverse, kFixed));
    Check(!Kernel::SweepSheet({}, chain, reverse));
    Check(!Kernel::SweepSheet({}, chain, std::span<const Curve>{}, kFixed));
    Check(!run({a, Point(1., 1., 1.e-15)}, kFixed));
    const std::array crossing{
        SketchChain{
                    PlanarLine{UV(0.), UV(2.)},
                    PlanarLine{UV(2.), UV(0., 2.)},
                    PlanarLine{UV(0., 2.), UV(2., 0.)}}
    };
    const std::array rail{gap.front()};
    Check(!Kernel::SweepSheet({}, crossing, rail));
    const std::array touching{chain.front(), chain.front()};
    Check(!Kernel::SweepSheet({}, touching, rail, kFixed));
    const auto original = run({a, b}).value();
    const auto before   = original.Triangulate(.01);
    Check(before && !original.Triangulate(-1.) && !original.Triangulate(NAN));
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

    interrupt([&] { return run({a, b}); });
    interrupt([&] { return run({a, b, Point(5., 0., 4.)}); });
    interrupt([&] { return original.Triangulate(.01); });
    const auto after = original.Triangulate(.01);
    Check(
        after && before.positions_ == after.positions_ && before.weld_ == after.weld_ &&
        before.triangles_ == after.triangles_ && before.uvs_ == after.uvs_ &&
        before.normals_ == after.normals_ && before.triangle_faces_ == after.triangle_faces_);
}

/**
 * @brief Samples independent exact positions on oblique linear and rational curved sweeps.
 * @param count Number of deterministic profiles.
 */
void Stress(unsigned count) {
    std::mt19937                           random(67013);
    std::uniform_real_distribution<double> sample(.25, 4.);
    for (unsigned i = 0; i < count; ++i) {
        const double     w = sample(random), h = sample(random), length = sample(random);
        const Point      a(sample(random), sample(random), sample(random));
        const Point      delta(.3 * sample(random), -.2 * sample(random), i % 2 ? h : -h);
        const auto       mid    = a + .5 * delta + Point(.15, .05, 0.);
        const bool       follow = i % 3 == 0;
        const std::array rail{
            follow ? *Curve::Line(a, a + delta)
                   : Curve::Adopt(*Basis::Uniform(2), {{a, 1.}, {mid * w, w}, {a + delta, 1.}}
                     )
                         .value()
        };
        const std::array chain{SketchChain{PlanarLine{UV(-length, 0.), UV(length, 0.)}}};
        const auto       model =
            Kernel::SweepSheet({}, chain, rail, follow ? SweepFrame::FOLLOW : kFixed);
        Check(model && model->Faces().size() == 1 && model->PathInU() == follow);
        const auto& face = model->Faces().front();
        for (double t : {0., .37, 1.}) {
            const auto d = rail.front().Point(t).value() - a;
            for (double f : {0., .25, 1.}) {
                const auto p = face.Point(follow ? t : f, follow ? f : t).value();
                Check(glm::distance(p, d + Point(length * (2. * f - 1.), 0., 0.)) < 1.e-10);
            }
        }
        const auto area = Inspect(*model, .025, 1).x;
        if (follow) {
            Check(std::abs(area / (2. * length * std::hypot(delta.y, delta.z)) - 1.) < 2.e-6);
        }
    }
}
}

/**
 * @brief Runs deterministic geometry, topology and failure regressions.
 * @param argc Argument count.
 * @param argv Optional randomized sample count.
 * @return Zero if every assertion passed.
 */
int main(int argc, char** argv) {
    const auto count = argc > 1 ? std::stoul(argv[1]) : 512u;
    Turns();
    Sections();
    Refusals();
    Stress(unsigned(count));
    std::cout << "Verified section transport, mitres, welded seams, cancellation and " << count
              << " sweeps\n";
}
