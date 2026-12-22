/**
 * @file solid-axis-test.cc
 * @brief Verifies meridian cuts, wall angles and axis statistics on closed analytic solids.
 */

#include <solid/solid.h>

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
 * @brief Checks contracts in optimized builds.
 * @param pass Expected predicate.
 * @param name Failure message.
 */
void Check(bool pass, const char* name) {
    if (!pass) {
        throw std::runtime_error(name);
    }
}

/**
 * @brief Checks cut endpoints and the complete support using independent radius laws.
 * @param i Deterministic sample index.
 * @param emit Emit data for the Rust reference.
 */
void CheckRound(unsigned i, bool emit) {
    const auto      r = 2. + (i % 43) / 16., h = 3. + (i % 31) / 8.;
    const auto      top = i % 3 == 0 ? r : i % 3 == 1 ? r + .5 : r - .75;
    const Point     p{double(i % 17) - 8., double(i % 29) - 14., double(i % 23) - 11.};
    const Point     x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    const PlaneForm frame{p, x, y};
    const auto      body = r == top ? Cylinder(r, h, frame) : Frustum(r, top, h, frame);
    Check(body && body.Check() && body.Shell().IsClosedManifold(), "source solid");
    const auto volume   = body.Volume();
    const auto line     = RevolutionAxis(body);
    const auto expected = top == r ? p : p - z * (r * h / (top - r));
    Check(
        line && glm::distance(line->origin_, expected) < 1.e-9 &&
            glm::dot(line->direction_, top < r ? -z : z) > .999999,
        "axis origin");
    const auto wall = body.ExactFace(2).value();
    Check(
        TurnsAbout(wall, {p, -z}, 1.e-9, h) && !TurnsAbout(wall, {p + x, z}, 1.e-9, h),
        "stored axis");
    const auto bottom = WallsDraftTo(body, 0), upper = WallsDraftTo(body, 1);
    Check(
        bottom && upper && bottom->uniform_ && upper->uniform_ && !WallsDraftTo(body, 2) &&
            std::abs(bottom->radians_ - std::atan2(r - top, h)) < 1.e-12 &&
            std::abs(upper->radians_ + bottom->radians_) < 1.e-12,
        "draft");
    const std::array<std::size_t, 2> sides{2, 3};
    const auto                       stats = FacesAboutAxis(body, sides, {p, 2. * z});
    Check(
        stats && std::abs(stats->near_ - std::min(r, top)) < 1.e-9 &&
            std::abs(stats->far_ - std::max(r, top)) < 1.e-9 && stats->gap_ < .08 &&
            std::abs(stats->lean_ - std::abs(std::sin(bottom->radians_))) < 1.e-9,
        "sampled spread");
    const double    angle  = .01 + (i % 61) * .049;
    const auto      across = std::cos(angle) * x + std::sin(angle) * y;
    const PlaneForm plane{p, across, z};
    Check(
        !AxialFaceSection(body, 0, plane) && !AxialFaceSection(body, 2, {p + y, x, z}),
        "reject non-axial cuts");
    const auto cap = RevolvedFaceSection(body, 0, plane);
    Check(
        cap && cap->size() == 1 &&
            std::abs(glm::distance(cap->front().start_, cap->front().end_) - 2. * r) < 1.e-8,
        "cap diameter");
    std::array<Point, 2> starts;
    std::size_t          count = 0;
    for (auto face : sides) {
        const auto pieces = AxialFaceSection(body, face, plane);
        Check(pieces.has_value(), "missing cut");
        for (const auto& piece : *pieces) {
            Check(piece.kind_ == AxialPieceKind::LINE && count < 2, "meridian count");
            auto a = piece.start_, b = piece.end_;
            if (a.z > b.z) {
                std::swap(a, b);
            }
            const double sign = glm::dot(a - p, across) < 0. ? -1. : 1.;
            Check(
                glm::distance(a, p + sign * r * across) < 1.e-8 &&
                    glm::distance(b, p + h * z + sign * top * across) < 1.e-8,
                "meridian endpoints");
            starts[count++] = a;
        }
    }
    Check(
        count == 2 && glm::distance(starts[0], starts[1]) > r && volume == body.Volume() &&
            body.Check(),
        "both sides and immutable source");
    const auto ring    = Tube(r, .25 * r, h, frame);
    const auto annulus = RevolvedFaceSection(ring, 1, plane);
    Check(annulus && annulus->size() == 2, "annular section");
    const auto sphere = Ball(p, r);
    const auto circle = AxialFaceSection(sphere, 0, plane);
    Check(
        circle && circle->size() == 1 && circle->front().kind_ == AxialPieceKind::CIRCLE &&
            glm::distance(circle->front().centre_, p) < 1.e-10 &&
            std::abs(circle->front().radius_ - r) < 1.e-10,
        "sphere section");
    const auto shared = CommonAxis(std::array<AxisFace, 3>{
        {{sphere, 0}, {body, 2}, {ring, 4}}
    });
    Check(shared.status_ == AxisStatus::ABOUT && shared.selection_ == 1, "cross-body common axis");
    const auto shifted  = Cylinder(r, h, {p + x, x, y});
    const auto conflict = CommonAxis(std::array<AxisFace, 2>{
        {{body, 2}, {shifted, 2}}
    });
    Check(conflict.status_ == AxisStatus::NOT_ABOUT && conflict.selection_ == 1, "axis mismatch");
    if (emit) {
        std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ' << r << ' ' << top << ' ' << h << ' '
                  << line->origin_.z << ' ' << line->direction_.z << ' ' << bottom->radians_ << ' '
                  << upper->radians_ << ' ' << stats->near_ << ' ' << stats->far_ << ' '
                  << stats->lean_ << ' ' << across.x << ' ' << across.y;
        for (const auto& a : starts) {
            std::cout << ' ' << a.x << ' ' << a.y;
        }
        std::cout << '\n';
    }
}

/**
 * @brief Checks ordered weld clusters, parameter precision and multi-root torus encounters.
 */
void Boundaries() {
    const auto block = Box({1., 2., 3.});
    Check(
        CommonAxis({}).status_ == AxisStatus::UNDETERMINED && !RevolutionAxis(block) &&
            !FacesAboutAxis(block, {}, {}),
        "empty and planar");
    Check(
        CommonAxis(std::array<AxisFace, 1>{{{block, 6}}}).status_ == AxisStatus::INVALID,
        "missing face");
    const auto sphere = Ball({}, 2.);
    Check(!RevolutionAxis(sphere), "sphere is undetermined");
    const auto ring = FaceSurface{
        FaceSurfaceKind::TORUS, {},
         {0., 0., 1.},
         3., 1.
    };
    const auto roots = MeetingLevelsOnAxis(
        ring,
        {
            {},
            {1., 0., 0.}
    });
    const std::array expected{-4., -2., 2., 4.};
    Check(
        roots && roots->size() == 4 &&
            std::ranges::equal(
                *roots, expected, [](double a, double b) { return std::abs(a - b) < 1.e-12; }),
        "quartic crossings");
    Check(
        !MeetingLevelsOnAxis(
            ring,
            {
                {},
                {}
    }) &&
            MeetingLevelsOnAxis(ring, {{0., 0., 1.}, {1., 0., 0.}})->size() == 2 &&
            MeetingLevelsOnAxis(ring, {{0., 0., 2.}, {1., 0., 0.}})->empty(),
        "torus tangency and miss");
    std::array<AxialPiece, 3> pieces{
        {{AxialPieceKind::LINE, {-1., 0., 0.}, {1.e-6, 0., 0.}},
         {AxialPieceKind::LINE, {0., 1.e-6, 0.}, {0., 1., 0.}},
         {AxialPieceKind::ARC, {0., 1. + 1.e-6, 0.}, {1., 1., 0.}, {1., 0., 0.}, 1.}}
    };
    WeldSectionEnds(pieces, 1.e-6);
    Check(
        glm::length(pieces[0].end_) < 1.e-12 && pieces[0].end_ == pieces[1].start_ &&
            pieces[1].end_ == pieces[2].start_ && pieces[2].start_.y == 1. + 1.e-6,
        "arc priority and line intersection");
    const auto                basis = Basis::Uniform(1).value();
    std::array<glm::dvec4, 4> points{
        {{0., 0., 0., 1.}, {1., 0., 0., 1.}, {0., 1., 0., 1.}, {2., 2., 0., 2.}}
    };
    const auto face = [&]() { return FaceExact{Surface::Nurbs(basis, basis, points), {}}; };
    const auto a    = face();
    points.back().z = 2.e-7;
    Check(
        SameExactSurface(a, face(), 1.e-7) && !SameExactSurface(a, face(), 9.e-8),
        "rational displacement");
    points.back().w = 2.0001;
    Check(
        !SameExactSurface(a, face(), 1.) &&
            !SameExactSurface(a, a, std::numeric_limits<double>::quiet_NaN()),
        "weight and tolerance");
    const auto c1 = Cylinder(1., 3.),
               c2 = Cylinder(
                   1.,
                   3.,
                   {
                       {5.e-6, 0., 0.}
    }),
               c3       = Cylinder(1., 3., {{1.e-5, 0., 0.}});
    const auto selected = CommonAxis(std::array<AxisFace, 3>{
        {{c1, 2}, {c2, 2}, {c3, 2}}
    });
    Check(
        selected.status_ == AxisStatus::ABOUT && selected.selection_ == 1,
        "second candidate succeeds");
}
}

/**
 * @brief Verifies the axis operations without mutating source snapshots.
 * @param argc Argument count.
 * @param argv Optional reference output switch.
 * @return Zero after all cases pass.
 */
int main(int argc, char** argv) {
    const bool emit = argc == 2 && std::string_view(argv[1]) == "--emit";
    std::cout << std::setprecision(17);
    unsigned i = 0;
    try {
        Boundaries();
        for (; i < 512; ++i) {
            CheckRound(i, emit);
        }
    } catch (const std::exception& error) {
        std::cerr << "case " << i << " " << error.what() << '\n';
        return 1;
    }
    if (!emit) {
        std::cout << "512 axis, trim, spread, draft and weld cases passed\n";
    }
    return 0;
}
