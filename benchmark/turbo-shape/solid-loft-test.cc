/**
 * @file solid-loft-test.cc
 * @brief Exercises skin interpolation, open and periodic lofts and atomic rejection.
 */

#include "solid-wall-check.h"

#include <iostream>
#include <numbers>
#include <random>

namespace {
using Kernel = HeldKernel;

/**
 * @brief Builds parallel levels borrowing the given chain.
 * @param profile Open or closed sketch.
 * @param n Number of equally spaced stations.
 * @return Placed sections on planes two units apart.
 */
std::vector<LoftProfile> Levels(const SketchChain& profile, unsigned n) {
    std::vector<LoftProfile> result;
    for (unsigned i = 0; i < n; ++i) {
        PlaneForm frame;
        frame.origin_.z = 2. * i;
        result.push_back({frame, profile});
    }
    return result;
}

/**
 * @brief Checks actual points against input curves, including degree and domain changes.
 */
void Interpolation() {
    const auto line = Curve::Line({0., 0., 0.}, {2., 1., 0.}).value();
    const auto quad = Curve::FromEuclidean(
                          *Basis::Uniform(2),
                          {
                              {0., 0., 1., .77},
                              {1., 3., 1., .77},
                              {2., 1., 1., .77}
    })
                          .value();
    Check(quad.Controls()[1] == glm::dvec4(1., 3., 1., 1.));
    const auto rational =
        Curve::FromEuclidean(
            *Basis::Adopt(
                2,
                {
                    -2., -2., -2., -.5, 1., 1., 1.
    }),
            {{0., 0., 3., 1.}, {1., 2., 3., .9}, {1.5, 1., 3., 1.1}, {2., 1., 3., 1.}})
            .value();
    auto             refined = line.Insert(.25).value();
    const std::array sections{refined, quad, rational};
    Check(!LoftSurface(sections));
    for (bool across : {false, true}) {
        const auto wall = Surface::SkinNurbs(sections, 1, across);
        Check(bool(wall));
        const auto& net     = *wall.ControlNet();
        const auto& profile = net.basis_[across];
        const auto& path    = net.basis_[!across];
        Check(profile.Degree() == 2 && profile.Count() == 6 && path.Count() == 3);
        for (unsigned j = 0; j < 3; ++j) {
            const auto range = sections[j].Space().Range();
            const auto t     = path.Knots()[1 + j];
            for (unsigned k = 0; k <= 256; ++k) {
                const double s        = k / 256.;
                const auto   expected = sections[j].Point(std::lerp(range.x, range.y, s)).value();
                const auto   p        = across ? wall.Point(t, s) : wall.Point(s, t);
                Check(p && glm::distance(expected, *p) < 1.e-12);
            }
        }
    }
    Check(!Curve::FromEuclidean(
        *Basis::Uniform(1),
        {
            {0., 0., 0., 0.},
            {1., 1., 1., 1.}
    }));
    Check(!Curve::FromEuclidean(
        *Basis::Uniform(1),
        {
            {0., 0., 0.,   1.},
            {1., 1., 1., 101.}
    }));
    Check(!Curve::FromEuclidean(
        *Basis::Uniform(1),
        {
            {NAN, 0., 0., 1.},
            { 1., 1., 1., 1.}
    }));
    const std::array same{line, line, line};
    Check(!Surface::SkinNurbs(same));
    Check(bool(Surface::SkinNurbs(std::span(same).first(2))));
    Check(
        !Surface::SkinNurbs({}) && !Surface::SkinNurbs(sections, 0) &&
        !Surface::SkinNurbs(sections, 4));
    std::vector<Curve> longRun;
    for (unsigned i = 0; i < 80; ++i) {
        longRun.push_back(*Curve::Line({0., 0., i}, {1., 0., i}));
    }
    const auto strip = Surface::SkinNurbs(longRun);
    Check(strip && glm::distance(strip.Point(.5, .5).value(), Point(.5, 0., 39.5)) < 1.e-11);
}

/**
 * @brief Verifies smooth runs, creases and real shared rails on a circular wall.
 */
void Periodic() {
    const SketchChain circle{
        CircularArc{UV(2., 1.), 2., 0., 2. * std::numbers::pi}
    };
    const auto tube = Kernel::LoftSheet(Levels(circle, 5)).value();
    Check(tube.IsLoft() && tube.PathInU() && tube.Faces().size() == 4);
    Check(tube.Incidence().Edges().Ids().size() == 12 && !tube.PathSpan(0));
    const auto area = Inspect(tube, .01, 2).x;
    Check(std::abs(area / (32. * std::numbers::pi) - 1.) < .005);
    const SketchChain straight{
        PlanarLine{UV(0., 0.), UV(2., 0.)},
        PlanarLine{UV(2., 0.), UV(4., 0.)}
    };
    const auto sheet = Kernel::LoftSheet(Levels(straight, 4)).value();
    Check(sheet.Faces().size() == 1 && std::abs(Inspect(sheet, .01, 1).x - 24.) < 1.e-5);
    const SketchChain turn{
        PlanarLine{   UV(0.,      0.),    UV(2., 0.)},
        ConicSegment{{2., 0.}, {3., 1.}, {2., 2.}, .75}
    };
    auto levels                = Levels(turn, 5);
    levels[1].plane_.origin_.x = 1.;
    levels[3].plane_.origin_.x = -1.;
    const auto creased         = Kernel::LoftSheet(levels, 1).value();
    Check(creased.Faces().size() == 6);
    Inspect(creased, .01, 1);
    const auto smooth = Kernel::LoftSheet(levels, 3).value();
    Check(smooth.Faces().size() == 2);
    Inspect(smooth, .01, 1);
}

/**
 * @brief Checks invalid input, interior contact, cancellation and immutability.
 */
void Refusals() {
    const SketchChain line{
        PlanarLine{UV(0., 0.), UV(3., 0.)}
    };
    const SketchChain reverse{
        PlanarLine{UV(3., 0.), UV(0., 0.)}
    };
    auto levels = Levels(line, 3);
    Check(
        !Kernel::LoftSheet({}) && !Kernel::LoftSheet(Levels(line, 1)) &&
        !Kernel::LoftSheet(Levels(line, 51)) && !Kernel::LoftSheet(levels, 4));
    levels[1].chain_ = reverse;
    Check(!Kernel::LoftSheet(levels));
    levels[1].chain_           = line;
    levels[1].plane_.origin_.z = 0.;
    Check(!Kernel::LoftSheet(levels));
    levels[1].plane_.origin_.z = 9.;
    Check(!Kernel::LoftSheet(levels));
    levels[1].plane_.origin_.z = 2.;
    const SketchChain crossing{
        PlanarLine{UV(0., 0.), UV(3., 2.)},
        PlanarLine{UV(3., 2.), UV(3., 0.)},
        PlanarLine{UV(3., 0.), UV(0., 2.)}
    };
    const SketchChain retrace{
        line.front(), PlanarLine{UV(3., 0.), UV(1., 0.)}
    };
    const SketchChain gap{
        line.front(), PlanarLine{UV(2., 0.), UV(3., 2.)}
    };
    Check(
        !Kernel::LoftSheet(Levels(crossing, 3)) && !Kernel::LoftSheet(Levels(retrace, 2)) &&
        !Kernel::LoftSheet(Levels(gap, 2)));
    const auto keep   = Kernel::LoftSheet(levels).value();
    const auto before = keep.Triangulate(.005);
    Check(before && !keep.Triangulate(NAN) && !keep.Triangulate(0.));
    const auto interrupt = [](const auto& operation) {
        const auto counter = CancelToken::AfterPolls(UINT64_MAX);
        {
            const WorkScope scope(counter);
            Check(bool(operation()));
        }
        const auto count = counter.Polls().value();
        Check(count > 1);
        for (unsigned i = 1; i <= count; ++i) {
            const auto      token = CancelToken::AfterPolls(i);
            const WorkScope scope(token);
            Check(!operation() && token.Polls() == i);
        }
    };
    interrupt([&] { return Kernel::LoftSheet(levels); });
    interrupt([&] { return keep.Triangulate(.005); });
    const auto after = keep.Triangulate(.005);
    Check(
        after && before.positions_ == after.positions_ && before.weld_ == after.weld_ &&
        before.triangles_ == after.triangles_ && before.uvs_ == after.uvs_ &&
        before.normals_ == after.normals_);
}

/**
 * @brief Verifies every sampled wall and every profile against an analytic drifting prism.
 * @param count Number of deterministic trials.
 */
void Stress(unsigned count) {
    std::mt19937_64                        random(33179);
    std::uniform_real_distribution<double> size(1., 12.);
    for (unsigned i = 0; i < count; ++i) {
        const auto  width = size(random), height = size(random);
        const auto  n      = 2 + i % 7;
        const bool  closed = i % 2;
        const UV    a(0.), b(width, 0.), c(width, height), d(0., height);
        SketchChain chain{
            PlanarLine{a, b},
            PlanarLine{b, c}
        };
        if (closed) {
            chain.emplace_back(PlanarLine{c, d});
            chain.emplace_back(PlanarLine{d, a});
        }
        auto        levels = Levels(chain, n);
        const Point delta(size(random) * .03, size(random) * .05, i % 5 ? 2. : -2.);
        for (unsigned j = 0; j < n; ++j) {
            levels[j].plane_.origin_ = delta * double(j);
        }
        const auto sheet = Kernel::LoftSheet(levels, 1 + i % 3);
        Check(sheet && sheet->Faces().size() == chain.size() && sheet->IsLoft());
        const auto area = Inspect(*sheet, .02, closed ? 2 : 1).x;
        const auto expected =
            (n - 1) * (closed ? 2. : 1.) *
            (width * std::hypot(delta.y, delta.z) + height * std::hypot(delta.x, delta.z));
        Check(std::abs(area / expected - 1.) < 2.e-6);
        for (Index k = 0; k < sheet->Faces().size(); ++k) {
            const auto source = sheet->Sources()[k].y;
            Check(source == (closed ? (k + 3) % 4 : k) && !sheet->PathSpan(k));
            const auto start = std::get<PlanarLine>(chain[source])[0];
            for (unsigned j = 0; j < n; ++j) {
                const auto p = sheet->Faces()[k].Point(double(j) / (n - 1), k).value();
                Check(glm::distance(p, Point(start, 0.) + double(j) * delta) < 1.e-10);
            }
        }
    }
}
}

/**
 * @brief Runs independent geometry and incidence checks.
 * @param argc Argument count.
 * @param argv Optional positive stress count.
 * @return Zero after all invariants pass.
 */
int main(int argc, char** argv) {
    const auto count = argc > 1 ? std::stoul(argv[1]) : 512u;
    Interpolation();
    Periodic();
    Refusals();
    Stress(unsigned(count));
    std::cout << "Verified loft stations, creases, welded links, rejection, cancellation and "
              << count << " prisms\n";
}
