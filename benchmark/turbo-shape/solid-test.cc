/**
 * @file solid-test.cc
 * @brief Checks exact geometry, shape-preserving edits and render topology independently.
 */

#include <solid/solid.h>
#include <solid/query/surface-cell.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <stdexcept>
#include <vector>

#include <glm/glm.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point           = glm::dvec3;
using Edge            = std::pair<unsigned, unsigned>;
constexpr double kPi  = std::numbers::pi;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

/**
 * @brief Keeps every check active in an optimized build.
 * @param valid Test condition.
 * @param message Violated invariant.
 * @throws std::runtime_error On a failed check.
 */
void Require(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Separates the reference fit classification from independent stroke invariants.
 */
void PointSetChecks() {
    const std::array plane{
        Point{0., 0., 2.},
        Point{4., 0., 2.},
        Point{4., 2., 2.},
        Point{0., 2., 2.}
    };
    const auto fit = BestFitPlane(plane, 1.e-8);
    Require(
        fit && fit->type_ == PointSetType::PLANAR && fit->point_ == Point(2., 1., 2.) &&
            fit->normal_ == Point(0., 0., 1.) && fit->gap_ == 0. && fit->radius_ == std::sqrt(5.),
        "least squares plane and center radius");
    const std::array axis{
        Point{1., 2., 0.},
        Point{1., 2., 1.},
        Point{1., 2., 2.}
    };
    Require(
        FitPointSet(axis, 1.e-8)->type_ == PointSetType::PLANAR,
        "NVIDIA line pass can classify collinear samples as planar");
    const std::array collapsed{Point(1.), Point(1.), Point(1.)};
    Require(
        FitPointSet({}, 0.)->type_ == PointSetType::EMPTY &&
            FitPointSet(collapsed, 0.)->type_ == PointSetType::POINT &&
            !BestFitPlane(collapsed, 0.) && !FitPointSet(plane, -1.) && !FitPointSet(plane, kNaN) &&
            !FitPointSet(std::array{Point(0.), Point(kNaN)}, 1.),
        "lower rank and invalid fits");

    const std::vector<Point> loop{
        { 0., 0., 0.},
        { 1., 0., 0.},
        { 0., 1., 0.},
        {-1., 0., 0.},
        { 0., 0., 0.}
    };
    Require(
        SimplifyPolyline(loop, 10., 100.) == std::vector<Point>{loop[0], loop[3], loop[4]} &&
            SimplifyPolyline(loop, 0.) == loop && SimplifyPolyline({}, 1.).empty(),
        "closed loop last farthest tie and protected turn");
    const std::vector<Point> bend{
        { 0., 0., 0.},
        {.01, .1, 0.},
        {.02, 0., 0.}
    };
    Require(
        SimplifyPolyline(bend, .01, 10.) == bend && SimplifyPolyline(bend, .1).size() == 2,
        "short steps require original chord tolerance");
    std::vector<Point> longPath;
    longPath.reserve(100000);
    for (unsigned i = 0; i < 100000; ++i) {
        longPath.emplace_back(double(i), 0., 0.);
    }
    Require(
        SimplifyPolyline(longPath, 1.e-9) == std::vector<Point>{longPath.front(), longPath.back()},
        "straight polyline pressure");

    using UV = glm::dvec2;
    const std::array trace{UV(-2., 1.), UV(2., 1.)};
    const std::array center{UV(-1., 0.), UV(1., 0.)};
    const std::array disk{UV(0.), UV(0.)};
    Require(
        SegmentBandContact(trace, center, {1., 1.}) == UV(-1., 1.) &&
            SegmentBandContact(trace, disk, {1., 3.}) == UV(0., 1.) &&
            !SegmentBandContact(trace, disk, {.5, 4.}) &&
            !SegmentBandContact(trace, center, {-1., 1.}) &&
            !SegmentBandContact(trace, center, {kNaN, 1.}),
        "tangent band and collapsed cap");
}

/**
 * @brief Checks local properties, profile restrictions and all-or-nothing refusal.
 */
void CubicChecks() {
    const SpatialCubic parabola{
        Point{     0.,       .25, 0.},
        Point{1. / 3., -1. / 12., 0.},
        Point{2. / 3., -1. / 12., 0.},
        Point{     1.,       .25, 0.}
    };
    const auto speed  = LocalCubicMinimum(parabola, CurveProperty::SPEED_SQUARED, .5);
    const auto radius = LocalCubicMinimum(parabola, CurveProperty::RADIUS, .5);
    const auto other  = LocalCubicMinimum(parabola, CurveProperty::SPEED_SQUARED, .4);
    Require(other && other->parameter_ == .5 && other->value_ == 1., "parabola speed");
    Require(
        speed && speed->parameter_ == .4999938125000624 && speed->value_ == 1.0000000001531404 &&
            std::abs(speed->value_ - (1. + std::pow(2. * speed->parameter_ - 1., 2))) < 1.e-14,
        "stationary seed follows the reference iteration");
    Require(radius && std::abs(radius->value_ - .5) < 1.e-12, "parabola radius");
    const std::array<glm::dvec4, 4> poles{
        glm::dvec4(parabola[0], 1.),
        glm::dvec4(parabola[1], 1.),
        glm::dvec4(parabola[2], 1.),
        glm::dvec4(parabola[3], 1.)};
    const auto curve    = Curve::Create(*Basis::Uniform(3), poles);
    const auto rational = LocalCurveMinimum(*curve, CurveProperty::RADIUS, .5);
    Require(rational && std::abs(rational->value_ - .5) < 1.e-12, "rational parabola");
    Require(
        !LocalCurveMinimum(*curve, CurveProperty::RADIUS, .5, glm::dvec2{.1, .1}) &&
            !LocalCubicMinimum(parabola, CurveProperty::SPEED_SQUARED, kNaN),
        "invalid search");
    const SpatialCubic line{
        Point{0., 0., 0.},
        Point{1., 0., 0.},
        Point{2., 0., 0.},
        Point{3., 0., 0.}
    };
    Require(
        !LocalCubicMinimum(line, CurveProperty::RADIUS, .5) &&
            ClassifyCubic(line) == CubicStanding::CHORD,
        "line classification");
    auto overshoot = line;
    overshoot[1].x = -2.;
    Require(CubicChordBound(overshoot) == 2., "finite chord");

    const SpatialCubic slow{
        Point{  0.,   0., 0.},
        Point{.001, .002, 0.},
        Point{.002, .001, 0.},
        Point{  0., 100., 0.}
    };
    const auto pieces = CubicPieces(slow);
    Require(
        ClassifyCubic(slow) == CubicStanding::REFUSED && pieces.size() == 2 &&
            pieces.front().points_[0] == slow[0] && pieces.back().points_[3] == slow[3] &&
            pieces.front().points_[3] == pieces.back().points_[0] &&
            CubicPiecesChecked(slow).size() == 4,
        "exact midpoint restrictions");
    const SpatialCubic fold{
        Point{0.,    0., 0.},
        Point{1.,    0., 0.},
        Point{0., .0001, 0.},
        Point{1., .0001, 0.}
    };
    const auto chords = CubicPiecesChecked(fold);
    Require(
        ClassifyCubic(fold) == CubicStanding::CURVE && chords.size() == 8 &&
            std::ranges::all_of(
                chords,
                [](const auto& piece) {
                    return piece.standing_ == CubicStanding::CHORD &&
                           CubicChordBound(piece.points_) <= 1.e-5;
                }),
        "tight bend policy");
    auto stopped        = parabola;
    stopped[2]          = stopped[3];
    const auto rejected = CubicPiecesChecked(stopped);
    Require(
        ClassifyCubic(stopped) == CubicStanding::CURVE && rejected.size() == 1 &&
            rejected.front().standing_ == CubicStanding::REFUSED &&
            rejected.front().points_ == stopped,
        "stationary endpoint rollback");
    stopped[2].x = 1.e9 + 1.;
    Require(!ClassifyCubic(stopped) && CubicPieces(stopped).empty(), "coordinate limit");
    stopped[2].x = kNaN;
    Require(CubicPiecesChecked(stopped).empty(), "nonfinite cubic");
}

/**
 * @brief Checks spline support, derivative sums, and repeated-knot side selection.
 */
void BasisChecks() {
    static_assert(UVSpline::MaxDegree() == 16);
    for (unsigned p = 1; p <= UVSpline::MaxDegree() + 1; ++p) {
        std::vector<double> knots(p + 1, 0.);
        knots.insert(knots.end(), p + 1, 1.);
        std::vector<glm::dvec2> planar;
        std::vector<glm::dvec3> rational;
        for (unsigned i = 0; i <= p; ++i) {
            planar.emplace_back(double(i), double(i * i));
            rational.emplace_back(planar.back(), 1.);
        }
        const bool supported = p <= UVSpline::MaxDegree();
        const auto curve     = UVSpline::Create(knots, planar);
        const auto weighted  = UVSpline::Rational(knots, rational);
        Require(
            bool(curve) == supported && bool(weighted) == supported &&
                bool(Basis::Uniform(p)) == supported,
            "planar degree bound");
        if (supported) {
            Require(
                curve->Space().Degree() == p && weighted->Space().Degree() == p &&
                    curve->Point(.5) && weighted->Point(.5),
                "usable planar spline degree");
        }
    }
    for (unsigned degree = 1; degree <= 16; ++degree) {
        const auto basis = Basis::Uniform(degree, degree + 5).value();
        for (int sample = 0; sample <= 64; ++sample) {
            const auto table = basis.Evaluate(sample / 64., 4).value();
            Require(table.first_ + degree < basis.Count(), "outside local support");
            for (unsigned k = 0; k <= 4; ++k) {
                double total = 0., scale = 1.;
                for (double coefficient : table.rows_[k]) {
                    total += coefficient;
                    scale += std::abs(coefficient);
                }
                Require(std::abs(total - double(!k)) <= 1.e-12 * scale, "partition of unity");
            }
        }
        Require(!basis.Evaluate(kNaN) && !basis.Evaluate(.5, 5), "invalid basis request");
    }
    Require(!Basis::Uniform(0) && !Basis::Uniform(17) && !Basis::Uniform(3, 2), "invalid degree");
    Require(
        !Basis::Create(1, std::array{0., 0., 1., .5}) &&
            !Basis::Create(1, std::array{0., 0., 0., 1.}) &&
            !Basis::Create(1, std::array{0., kNaN, 1., 1.}),
        "invalid knots");
    const auto split = Basis::Create(1, std::array{0., 0., .4, 1., 1.}).value();
    const std::array<glm::dvec4, 3> controls{
        {{0, 0, 0, 1}, {2, 0, 0, 1}, {2, 3, 0, 1}}
    };
    const auto curve         = Curve::Create(split, controls).value();
    const auto [left, right] = curve.Sides(.4).value();
    Require(
        glm::distance(left, {5., 0., 0.}) < 1.e-13 && glm::distance(right, {0., 5., 0.}) < 1.e-13,
        "knot sides");
    const auto near = curve.Split(.4 + 5.e-7);
    const auto far  = curve.Split(.4 + 2.e-6);
    Require(
        near && far && near->first.Space().Range().y == .4 &&
            near->second.Space().Range().x == .4 && far->first.Space().Range().y == .4 + 2.e-6 &&
            !curve.Split(5.e-7) && !curve.Split(1. - 5.e-7) && !curve.Split(kNaN) &&
            !curve.Jet(.5, 5) && !curve.Point(kNaN) && !curve.Jet(kNaN) && curve.Space() == split,
        "SMLib split snap, endpoint refusal and immutable source");
    const auto dense = Basis::Create(2, std::array{0., 0., 0., .3, .3000008, 1., 1., 1.});
    const std::array<glm::dvec4, 5> poles{
        {{0., 0., 0., 1.}, {2., 0., 0., 2.}, {4., .5, 0., 1.}, {5., 2., 0., 1.}, {6., 2., 0., 1.}}
    };
    const auto close = Curve::Create(*dense, poles)->Split(.3000007);
    Require(
        close && close->first.Space().Range().y == .3 && close->second.Space().Range().x == .3 &&
            close->first.Controls().back() == close->second.Controls().front(),
        "first eligible knot wins over nearest knot");
    const auto pole = Curve::Create(
        *Basis::Uniform(1), std::array{glm::dvec4(0., 1., 0., 1.), glm::dvec4(2., 0., 1., -1.)});
    Require(
        pole && !pole->Point(.5) && !pole->Jet(.5, 4) && !pole->Sides(.5),
        "singular rational curve must not publish nonfinite output");
    Require(
        glm::distance(curve.Point(-.2).value(), {-1., 0., 0.}) < 1.e-14, "polynomial continuation");
}

/**
 * @brief Checks exact conics, one-sided edits and rational quotient derivatives.
 */
void CurveChecks() {
    const Point center(3., -2., 8.);
    const auto  circle   = Curve::Arc(center, {2., 0., 0.}, {0., 0., 1.}, 2 * kPi).value();
    const auto  section  = circle.Segment(.125, .87).value();
    const auto  reversed = section.Reversed();
    const auto  range    = section.Space().Range();
    Require(reversed.Space().Range() == range, "reversed clamped domain");
    const auto refined = circle.Insert(.33).value();
    Require(
        circle.IsClosed() && !section.IsClosed() && circle.Controls().size() == 9,
        "circle closure");
    Require(
        !circle.Segment(.8, .2) && !circle.Insert(.25) && !circle.Insert(1.1),
        "invalid refinement");
    for (unsigned i = 0; i <= 800; ++i) {
        const double t = std::lerp(.125, .87, i / 800.);
        const auto   d = circle.Jet(t, 4).value();
        Require(std::abs(glm::distance(d[0], center) - 2.) < 2.e-14, "circle shape");
        Require(std::abs(glm::dot(d[0] - center, d[1])) < 1.e-12, "circle tangent");
        Require(
            std::abs(glm::dot(d[0] - center, d[2]) + glm::dot(d[1], d[1])) < 1.e-10,
            "circle second");
        Require(
            std::abs(
                glm::dot(d[0] - center, d[4]) + 4. * glm::dot(d[1], d[3]) +
                3. * glm::dot(d[2], d[2])) < 1.e-7,
            "circle fourth");
        Require(
            glm::distance(d[0], section.Point(t).value()) < 1.e-12 &&
                glm::distance(d[0], reversed.Point((range.x + range.y) - t).value()) < 1.e-12 &&
                glm::distance(d[0], refined.Point(t).value()) < 1.e-12,
            "edit changed shape");
    }
    Require(
        !Curve::Arc(center, {}, Point(0., 0., 1.), 1.) && !Curve::LineChecked(center, center) &&
            !circle.Point(kNaN),
        "invalid curve");
    const auto raw  = Curve::Line(center, center);
    const auto zero = Curve::LineFromVector(center, {});
    Require(
        raw && zero && raw->Controls().front() == raw->Controls().back() &&
            std::ranges::equal(raw->Controls(), zero->Controls()) &&
            !Curve::Line({kNaN, 1., 2.}, center) && !Curve::LineFromVector(center, {kNaN, 0., 0.}),
        "raw degenerate line and nonfinite inputs");

    // A small positive interval rounds away at the opposite end of the domain.
    const std::array breaks{0., 0., 1.e-40, 1., 1.};
    const auto       space = Basis::Create(1, breaks).value();
    const std::array poles{
        glm::dvec4(0., 0., 0., 1.), glm::dvec4(1., 2., 0., 1.), glm::dvec4(3., 1., 0., 1.)};
    const auto tiny    = Curve::Create(space, poles).value();
    bool       invalid = false;
    try {
        static_cast<void>(tiny.Reversed());
    } catch (const std::domain_error&) {
        invalid = true;
    }
    const auto reflected = tiny.ReversedData();
    Require(
        invalid && !tiny.ReversedChecked() && tiny.Space() == space && reflected.knots_[2] == 1. &&
            reflected.controls_.front() == poles.back() &&
            std::ranges::equal(tiny.Controls(), poles),
        "collapsed reflected interval leaves source intact");
    const auto preserved = section.ReversedChecked();
    Require(
        preserved && preserved->Space() == reversed.Space() &&
            std::ranges::equal(preserved->Controls(), reversed.Controls()),
        "checked reversal preserves reference data");
    const std::array invalidPiece{
        PointPiece{.spans_ = std::span(&tiny, 1), .reversed_ = true}
    };
    Require(PathCurves(invalidPiece).empty(), "unrepresentable reversed path");
}

/**
 * @brief Checks raw line rejection at sketch and body boundaries, including failed history edits.
 */
void LineAdmissionChecks() {
    const Point      z(0., 0., 1.);
    const std::array coincident{
        glm::dvec4(1., 2., 0., 1.), glm::dvec4(2., 4., 0., 2.), glm::dvec4(4., 8., 0., 4.)};
    const auto quadratic = Curve::Create(*Basis::Uniform(2), coincident).value();
    const auto broken    = Curve::Create(*Basis::Uniform(1, 3), coincident).value();
    const auto loop      = Curve::Arc({}, {2., 0., 0.}, z, 2. * kPi).value();
    const auto usable    = [](const Curve& curve) {
        return !PathCurves(std::array{PointPiece{.spans_ = std::span(&curve, 1)}}).empty();
    };
    Require(
        !usable(quadratic) && !usable(broken) && usable(loop),
        "projective collapse and nonconstant closed path");
    for (unsigned i = 1; i <= 1024; ++i) {
        const Point      a(double(i), double(i % 7), 0.);
        const Point      b         = a + Point(1. + i / 1024., 0., 0.);
        const Point      c         = a + Point(0., 2. + i / 512., 0.);
        const auto       collapsed = Curve::Line(a, a).value();
        const std::array ring{
            Curve::Line(a, b).value(), Curve::Line(b, c).value(), Curve::Line(c, a).value()};
        const std::array bad{collapsed, ring[0], ring[1], ring[2]};
        const auto       original = Extrude(ring, z), edited = Extrude(ring, 2. * z);
        BodyHistory      history;
        Require(
            original && edited && history.Commit(original) && history.Commit(edited) &&
                history.Undo() && !history.Commit(Extrude(bad, z)) &&
                &history.Current().Shell() == &original.Shell() && history.Redo() &&
                &history.Current().Shell() == &edited.Shell(),
            "collapsed line must not enter a solid or replace redo");
        for (bool reverse : {false, true}) {
            const std::array path{
                PointPiece{.spans_ = bad, .reversed_ = reverse}
            };
            const std::array valid{
                PointPiece{.spans_ = ring, .reversed_ = reverse}
            };
            Require(
                PathCurves(path).empty() && PathCurves(valid).size() == 3,
                "collapsed explicit line in a point path");
        }
    }
}

/**
 * @brief Checks unbounded end knots, jumps and exact rational Bezier extraction.
 */
void CutChecks() {
    const auto circle = Curve::Arc({}, {2., 0., 0.}, {0., 0., 1.}, 2. * kPi).value();
    const auto pieces = circle.BezierPieces();
    Require(pieces.size() == 4 && !circle.Split(0.) && !circle.Split(1.), "Bezier span count");
    for (unsigned i = 0; i < 4; ++i) {
        const auto range = pieces[i].Space().Range();
        Require(
            pieces[i].Controls().size() == 3 && range == glm::dvec2(i * .25, (i + 1) * .25),
            "Bezier support");
        const auto t = (range.x + range.y) * .5;
        Require(glm::distance(*circle.Point(t), *pieces[i].Point(t)) < 1.e-13, "Bezier trace");
    }

    const auto gap = Basis::Create(1, std::array{0., 0., .5, .5, 1., 1.}).value();
    const std::array<glm::dvec4, 4> controls{
        {{0, 0, 0, 1}, {1, 0, 0, 1}, {3, 0, 0, 1}, {4, 0, 0, 1}}
    };
    const auto jump = Curve::Create(gap, controls)->Split(.5).value();
    Require(
        jump.first.Point(.5)->x == 1. && jump.second.Point(.5)->x == 3., "discontinuous limits");

    std::vector<glm::dvec4> ribbons(controls.begin(), controls.end());
    for (auto h : controls) {
        h.y = 1.;
        ribbons.push_back(h);
    }
    const auto strip           = Surface::Nurbs(gap, *Basis::Uniform(1), ribbons);
    const auto [first, second] = strip.Split(0, .5);
    Require(
        strip.Triangulate(10.).status_ == MeshStatus::TOPOLOGY && first.Triangulate(.01) &&
            second.Triangulate(.01),
        "display bridged separate sheets");

    for (unsigned p = 1; p <= 16; ++p) {
        std::vector<double> knots;
        for (unsigned i = 0; i <= 2 * p + 7; ++i) {
            knots.push_back(double(i) - p);
        }
        const auto              basis = Basis::Create(p, knots).value();
        std::vector<glm::dvec4> polygon;
        for (std::size_t i = 0; i < basis.Count(); ++i) {
            polygon.emplace_back(double(i), std::sin(double(i)), 0., .25 + double(i % 5));
        }
        const auto original = Curve::Create(basis, polygon).value();
        for (auto interval :
             {glm::dvec2(0., 7.),
              glm::dvec2(1., 6.),
              glm::dvec2(2.125, 2.875),
              glm::dvec2(.12, 6.87)}) {
            const auto piece = original.Segment(interval.x, interval.y).value();
            Require(
                piece.Space().IsClamped() && piece.Space().Range() == interval,
                "unclamped cut range");
            for (unsigned i = 0; i <= 32; ++i) {
                const double t = std::lerp(interval.x, interval.y, i / 32.);
                Require(
                    glm::distance(*original.Point(t), *piece.Point(t)) < 2.e-12,
                    "unclamped cut shape");
            }
        }
    }
}

/**
 * @brief Accumulates each binary64 word in the same order as the SMLib seam fixture.
 * @param state Current record for a surface and direction.
 * @param jet Position and five derivative vectors.
 */
void AddJet(std::uint64_t& state, const SurfaceJet& jet) noexcept {
    for (const auto& vector : {jet.point_, jet.du_, jet.dv_, jet.duu_, jet.duv_, jet.dvv_}) {
        for (double x : {vector.x, vector.y, vector.z}) {
            state = (state ^ std::bit_cast<std::uint64_t>(x)) * 1099511628211ULL;
        }
    }
}

/**
 * @brief Checks the exact SMLib leaf order, both spatial bounds and signed clipping.
 */
void CellChecks() {
    const auto              basis = Basis::Uniform(2).value();
    std::vector<glm::dvec4> net;
    for (unsigned j = 0; j < 3; ++j) {
        for (unsigned i = 0; i < 3; ++i) {
            net.emplace_back(2. * i, 1.5 * j, i == 1 && j == 1 ? 4. : 2., 1.);
        }
    }
    const auto                       roof = Surface::Nurbs(basis, basis, net);
    std::vector<Detail::SurfaceCell> cells;
    Require(Detail::SurfaceCells(roof, cells) && cells.size() == 8, "roof subdivision");
    std::uint64_t digest = 14695981039346656037ULL;
    const auto    mix    = [&](double x) {
        digest = (digest ^ std::bit_cast<std::uint64_t>(x)) * 1099511628211ULL;
    };
    for (const auto& cell : cells) {
        for (auto p : {cell.start_, cell.end_}) {
            mix(p.x);
            mix(p.y);
        }
        for (auto p : {cell.low_, cell.high_, cell.axes_[0], cell.axes_[1], cell.axes_[2]}) {
            mix(p.x);
            mix(p.y);
            mix(p.z);
        }
        for (unsigned i = 0; i < 3; ++i) {
            mix(cell.lower_[i]);
            mix(cell.upper_[i]);
        }
        const auto uv   = (cell.start_ + cell.end_) / 2.;
        const auto p    = roof.Point(uv.x, uv.y).value();
        const auto span = cell.Clip(p, {0., 0., 1.}, 1.e-5, 1.e-5);
        Require(span && span->x < 0. && span->y > 0., "inside interval");
        Require(
            !cell.Clip(p, {}, 1.e-5, 1.e-5) && !cell.Clip(p, {1., 0., 0.}, -1., 1.e-5),
            "invalid clipping");
    }
    Require(digest == 0x8d6d926b89fa3270ULL, "SMLib roof leaf values");
    Require(!Detail::SurfaceCells({}, cells) && cells.empty(), "empty surface");
    net[4].w = 0.;
    Require(
        !Detail::SurfaceCells(Surface::Nurbs(basis, basis, net), cells) && cells.empty(),
        "singular net");
}

/**
 * @brief Checks N_SrfInsertKnot and N_SrfSplit samples against smlib-tensors.py.
 */
void TensorEditChecks() {
    constexpr std::array<std::uint64_t, 32> kSmlib{
        0xc7e7ecc36ec2b4e4ULL, 0xb4d0b8af30e1ad1dULL, 0x9139e751b8761eaeULL, 0xab14db326e3f8cd1ULL,
        0x0af4ab27284461eaULL, 0xb2fa58be4de8a20cULL, 0x93b54d3d3a33d6e2ULL, 0x4e5c61ceec88431eULL,
        0xad3f77a1e9d14c36ULL, 0x3e35b5e271d0a74fULL, 0xbed96202f72f75a0ULL, 0x0bd2694b12919084ULL,
        0xc19b15a48265e92bULL, 0xd475dcd9790b0293ULL, 0x749810f7a2c019edULL, 0xf3f2d425c79f50adULL,
        0xe245facdceeeb2ffULL, 0x71e16be95b6bd7b3ULL, 0x9681b74c58496840ULL, 0x828fc89db4ba1aedULL,
        0x18e0881ffc38db49ULL, 0x99f16190355e0c2eULL, 0xe9103c8ba45768b8ULL, 0x0340f84f59fcaf60ULL,
        0x043fd266c6791d1eULL, 0x4ec35de68efa9513ULL, 0x5a1f6714afc36410ULL, 0x14ce0db7eaad27efULL,
        0x8c21c17b43d52463ULL, 0xd884839ff6f4aadaULL, 0x9e29500286694532ULL, 0xa63624324e648400ULL};
    unsigned drift = 0;
    for (unsigned p = 1; p <= 16; ++p) {
        const auto u = Basis::Uniform(p, p == 3 ? 128 : p + 4).value(),
                   v = Basis::Uniform(17 - p, p == 3 ? 129 : 22 - p).value();
        std::vector<glm::dvec4> net;
        for (std::size_t j = 0; j < v.Count(); ++j) {
            for (std::size_t i = 0; i < u.Count(); ++i) {
                const double w = double((i * 7 + j * 3) % 11 + 1) / 8.;
                net.push_back(glm::dvec4(double(i), double(j), std::cos(double(i + j)), 1.) * w);
            }
        }
        const auto source = Surface::Nurbs(u, v, net);
        const auto before = source.Form();
        const auto patch  = source.Segment(0, .13, .86).Segment(1, .23, .72);
        Require(
            patch && !source.Insert(2, .4) && !source.Segment(1, .7, .2) &&
                !source.Segment(0, -.1, 1.) && !source.Split(1, kNaN).first &&
                !Surface().Split(1, .3).second && !Sphere(1.).Insert(0, .4),
            "invalid tensor cut");
        for (unsigned axis = 0; axis < 2; ++axis) {
            std::uint64_t digest  = 14695981039346656037ULL;
            const double  t       = .375;
            const auto    refined = source.Insert(axis, t);
            const auto [a, b]     = source.Split(axis, t);
            Require(
                a && b && refined && a.Domain().range_[axis]->y == t &&
                    b.Domain().range_[axis]->x == t,
                "tensor cut failed");
            for (unsigned i = 0; i <= 16; ++i) {
                const double f        = i / 16.;
                const auto   uv       = axis ? glm::dvec2(f, t) : glm::dvec2(t, f);
                const auto   original = source.Jet(uv.x, uv.y).value();
                AddJet(digest, original);
                for (const auto* shape : {&refined, &a, &b}) {
                    const auto q = shape->Jet(uv.x, uv.y).value();
                    AddJet(digest, q);
                    Require(
                        glm::distance(q.point_, original.point_) < 2.e-12, "tensor seam position");
                    if (glm::distance(q.du_, original.du_) >= 2.e-10 ||
                        glm::distance(q.dv_, original.dv_) >= 2.e-10 ||
                        glm::distance(q.duv_, original.duv_) >= 2.e-8) {
                        ++drift;
                    }
                }
                const auto x = std::lerp(.13, .86, f), y = std::lerp(.72, .23, f);
                Require(
                    glm::distance(*patch.Point(x, y), *source.Point(x, y)) < 2.e-12,
                    "interior cut drift");
            }
            Require(digest == kSmlib[(p - 1) * 2 + axis], "SMLib tensor seam record");
        }
        Require(
            source.Form() == before && std::get<Tensor>(*before).controls_ == net,
            "edit changed input");
    }
    std::cout << "Tensor seam derivative comparisons outside shape thresholds: " << drift
              << "/1632\n";
}

/**
 * @brief Compares exact boundary interpolation, section extraction and projected parameters.
 */
void PatchChecks() {
    const auto                      basis = Basis::Uniform(2).value();
    const std::array<glm::dvec4, 3> lower{
        {{0, 0, 0, 1}, {1, 0, 1, 1}, {2, 0, 0, 1}}
    };
    const std::array<glm::dvec4, 3> upper{
        {{0, 2, 0, 1}, {1, 2, -1, 1}, {2, 2, 0, 1}}
    };
    const auto a = Curve::Create(basis, lower).value(), b = Curve::Create(basis, upper).value();
    const auto side  = Curve::Line({0, 0, 0}, {0, 2, 0}).value(),
               other = Curve::Line({2, 0, 0}, {2, 2, 0}).value();
    const auto patch = Coons(a, b, side, other);
    const auto ruled = Ruled(a, b);
    Require(patch && ruled && !Coons(a, b, other, side) && !Ruled(a, side), "Coons compatibility");
    const auto                      iso = patch.IsoCurve(1, .4).value();
    const std::array                breaks{0., 0., .5, .5, 1., 1.};
    const auto                      broken = Basis::Create(1, breaks).value();
    const std::array<glm::dvec4, 8> splitNet{
        {{0., 0., 0., 1.},
         {1., 0., 0., 1.},
         {3., 0., 0., 1.},
         {4., 0., 0., 1.},
         {0., 1., 0., 1.},
         {1., 1., 0., 1.},
         {3., 1., 0., 1.},
         {4., 1., 0., 1.}}
    };
    const auto split = Surface::Nurbs(broken, *Basis::Uniform(1), splitNet);
    const auto left  = split.IsoCurve(0, std::nextafter(.5, 0.));
    const auto right = split.IsoCurve(0, std::nextafter(.5, 1.));
    const auto along = split.IsoCurve(1, .5);
    Require(
        split && !split.IsoCurve(0, .5) && left && right && along && left->Controls()[0].x <= 1. &&
            right->Controls()[0].x >= 3. && along->Space() == broken,
        "reject ambiguous section and retain both adjacent limits");
    const SurfaceProjector projector(patch);
    for (unsigned i = 0; i <= 50; ++i) {
        const double t   = i / 50.;
        const auto   jet = patch.Jet(t, .4).value();
        Require(glm::distance(jet.point_, iso.Point(t).value()) < 1.e-13, "isoparametric curve");
        Require(
            glm::distance(jet.point_, ruled.Point(t, .4).value()) < 1.e-13, "ruled equivalence");
        Require(
            glm::distance(a.Point(t).value(), patch.Point(t, 0.).value()) < 1.e-13, "lower rim");
        Require(
            glm::distance(b.Point(t).value(), patch.Point(t, 1.).value()) < 1.e-13, "upper rim");
        Require(
            glm::distance(projector.Project(jet.point_).value(), glm::dvec2{t, .4}) < 1.e-8,
            "projector");
        const auto full = patch.Partials(t, .4).value();
        Require(
            glm::distance(full[1][1], jet.duv_) < 1.e-12 && glm::length(full[3][1]) < 1.e-12,
            "mixed derivative");
    }
    Require(
        !projector.Project({100., 10., 4.}) && !projector.Project({}, -1.), "projection distance");
    Require(
        !patch.Jet(0., kNaN) && !patch.IsoCurve(2, .5) && !patch.Partials(kNaN, 0.),
        "invalid parameters");
    const auto plane = Surface::Plane({
        {1, 2, 3},
        {2, 1, 0},
        {1, 3, 0}
    });
    Require(
        glm::distance(SurfaceProjector(plane).Project({5, 9, 3}).value(), glm::dvec2{1, 2}) <
            1.e-13,
        "plane projection");
    Require(!SurfaceProjector(plane).Project({5, 9, 4}), "plane tolerance");
    const auto singular = Surface::Nurbs(
        *Basis::Uniform(1),
        *Basis::Uniform(1),
        std::array<glm::dvec4, 4>{
            {{0, 0, 0, 1}, {1, 0, 0, -1}, {0, 1, 0, 1}, {1, 1, 0, -1}}
    });
    Require(!singular.Point(.5, .5) && !singular.Triangulate(), "zero weight");
}

/**
 * @brief Exercises row allocation and one-sided seam behavior on a full rational cylinder.
 */
void GridChecks() {
    const auto circle = Curve::Arc({}, {1., 0., 0.}, {0., 0., 1.}, 2. * kPi).value();
    const auto sheet  = Extrude(circle, {0., 0., 3.});
    Require(sheet.Domain().period_.x == 1. && sheet.Domain().period_.y == 0., "closed direction");
    Require(
        glm::distance(sheet.Point(1.12, .42).value(), sheet.Point(.12, .42).value()) < 1.e-13,
        "seam wrap");
    std::vector<double> stations(128);
    for (std::size_t i = 0; i < stations.size(); ++i) {
        stations[i] = double(i) / (stations.size() - 1);
    }
    const auto grid = sheet.SampleGrid(stations, stations);
    Require(grid.size() == stations.size() * stations.size(), "grid size");
    for (std::size_t i = 0; i < grid.size(); ++i) {
        const auto& g      = grid[i];
        const auto  direct = sheet.Jet(stations[i % 128], stations[i / 128]).value();
        Require(
            g.point_ == direct.point_ && g.du_ == direct.du_ && g.dv_ == direct.dv_ &&
                g.duu_ == direct.duu_ && g.duv_ == direct.duv_ && g.dvv_ == direct.dvv_,
            "grid drift");
        Require(std::abs(glm::length(glm::dvec2(g.point_)) - 1.) < 1.e-12, "rational cylinder");
        Require(
            std::abs(g.Curvature(glm::normalize(g.du_), glm::normalize(g.du_)).value() + 1.) <
                1.e-11,
            "cylinder curvature");
    }
    stations.back() = kNaN;
    Require(sheet.SampleGrid(stations, stations).empty(), "partial grid");
    auto       scratch  = grid;
    const auto capacity = scratch.capacity();
    Require(
        !sheet.SampleGrid(stations, stations, scratch) && scratch.empty() &&
            scratch.capacity() == capacity,
        "scratch failure");
    stations.back() = 1.;
    Require(
        sheet.SampleGrid(stations, stations, scratch) && scratch.size() == grid.size() &&
            scratch.capacity() == capacity,
        "scratch reuse");
    const auto              wide = Basis::Uniform(3, 41).value();
    std::vector<glm::dvec4> points(41 * 4);
    for (unsigned j = 0; j < 4; ++j) {
        for (unsigned i = 0; i < 41; ++i) {
            points[41 * j + i] = {double(i), double(j), double(i * j), 1.};
        }
    }
    const auto          large = Surface::Nurbs(wide, *Basis::Uniform(3), points);
    std::vector<double> many(333, .77);
    for (unsigned order = 0; order <= 2; ++order) {
        Require(
            large.SampleGrid(many, stations, scratch, order) &&
                scratch.back().point_ == large.Jet(.77, 1., order).value().point_ &&
                glm::distance(scratch.back().point_, large.Point(.77, 1.).value()) < 2.e-12,
            "wide grid storage");
    }
    Require(!sheet.SampleGrid(stations, many, scratch, 3) && scratch.empty(), "bad grid order");
    const auto profile = Curve::Line({2., 0., 0.}, {2., 0., 3.}).value();
    const auto turn    = Surface::Revolve({.profile_ = profile, .swap_ = true});
    const auto d       = turn.Partials(kPi / 2., .5).value();
    Require(
        glm::distance(d[0][0], {0., 2., 1.5}) < 1.e-13 &&
            glm::distance(d[4][0], {0., 2., 0.}) < 1.e-13 &&
            glm::distance(d[0][1], {0., 0., 3.}) < 1.e-13,
        "revolution derivatives");
    Require(!Surface::Revolve({.profile_ = profile, .axis_ = Point{}}), "invalid axis");
    Require(
        !Surface::Axial({
            .z_ = Point{}
    }) &&
            !Surface::Axial({.x_ = {0., 0., 2.}}) && !Surface::Axial({.z_ = {kNaN, 0., 1.}}),
        "degenerate axial frame");
}

/**
 * @brief Validates welded incidence, reverse edge uses and the link of every vertex.
 * @param mesh Display streams with a seam correspondence.
 * @param euler Expected Euler characteristic after welding.
 * @param loops Expected boundary component count.
 */
void Topology(const RenderMesh& mesh, int euler, unsigned loops) {
    Require(mesh && !mesh.triangles_.empty(), "mesh rejected");
    const auto count = mesh.positions_.size();
    Require(
        count == mesh.weld_.size() && count == mesh.normals_.size() && count == mesh.uvs_.size(),
        "parallel streams");
    std::set<unsigned>                               vertices;
    std::set<Edge>                                   directed;
    std::map<unsigned, std::map<unsigned, unsigned>> links;
    for (std::size_t i = 0; i < count; ++i) {
        const auto id = mesh.weld_[i];
        Require(
            id < count && mesh.weld_[id] == id && mesh.positions_[id] == mesh.positions_[i],
            "seam snap");
        Require(std::abs(glm::length(mesh.normals_[i]) - 1.f) < 1.e-5f, "unit normal");
    }
    for (const auto& t : mesh.triangles_) {
        Require(t.x < count && t.y < count && t.z < count, "triangle index");
        const Point a(mesh.positions_[t.x]), b(mesh.positions_[t.y]), c(mesh.positions_[t.z]);
        const Point n(mesh.normals_[t.x] + mesh.normals_[t.y] + mesh.normals_[t.z]);
        Require(glm::dot(glm::cross(b - a, c - a), n) > 0., "flipped triangle");
        for (unsigned i = 0; i < 3; ++i) {
            const auto x = mesh.weld_[t[i]], y = mesh.weld_[t[(i + 1) % 3]],
                       z = mesh.weld_[t[(i + 2) % 3]];
            Require(x != y && directed.emplace(x, y).second, "duplicate oriented halfedge");
            vertices.insert(x);
            Require(links[x].emplace(y, z).second, "non-manifold link");
        }
    }
    std::map<unsigned, unsigned> boundary;
    for (const auto& [a, b] : directed) {
        if (!directed.contains({b, a})) {
            Require(boundary.emplace(a, b).second, "branched boundary");
        }
    }
    const long edges = long((directed.size() + boundary.size()) / 2);
    Require(
        long(vertices.size()) - edges + long(mesh.triangles_.size()) == euler,
        "Euler characteristic");
    for (const auto& [id, fan] : links) {
        const bool  open    = boundary.contains(id);
        const auto  first   = open ? boundary.at(id) : fan.begin()->first;
        auto        current = first;
        std::size_t visits  = 0;
        while (fan.contains(current)) {
            current = fan.at(current);
            Require(++visits <= fan.size(), "repeated fan arc");
            if (current == first) {
                break;
            }
        }
        Require(visits == fan.size() && (open != (current == first)), "disconnected vertex fan");
    }
    unsigned rings = 0;
    while (!boundary.empty()) {
        const auto first   = boundary.begin()->first;
        auto       current = first;
        do {
            const auto next = boundary.at(current);
            boundary.erase(current);
            current = next;
        } while (current != first);
        ++rings;
    }
    Require(rings == loops, "boundary count");
}

/**
 * @brief Independently measures every triangle at its edge midpoints and centroid.
 * @param mesh Render mesh.
 * @param distance Analytic world-space distance to the exact surface.
 * @param tolerance Maximum requested sampled error.
 */
template <class Function>
void CheckDeviation(const RenderMesh& mesh, const Function& distance, double tolerance) {
    for (const auto& t : mesh.triangles_) {
        const Point a(mesh.positions_[t.x]), b(mesh.positions_[t.y]), c(mesh.positions_[t.z]);
        for (const auto p : {.5 * (a + b), .5 * (a + c), .5 * (b + c), (a + b + c) / 3.}) {
            Require(distance(p) <= tolerance, "excessive sag");
        }
    }
}

/**
 * @brief Verifies parameter reflection, signed partials, mesh fans and failed tensor edits.
 */
void ReversalChecks() {
    const auto cylinder = CylinderSide(2., 4.).ToNurbs();
    const auto torus    = Torus(6., 1.5).ToNurbs();
    const auto sphere   = Sphere(4.).ToNurbs();
    Require(
        cylinder && sphere && torus && !Surface().Reversed(1) &&
            !Surface::Plane().ReversedChecked(0) && !Sphere(1.).ReversedData(0) &&
            !cylinder.ReversedData(2) && !torus.Reversed(2) && !sphere.ReversedChecked(2),
        "invalid reversal input");
    for (const auto* shape : {&cylinder, &torus, &sphere}) {
        const auto* source   = shape->ControlNet();
        const auto  original = source->controls_;
        for (unsigned axis = 0; axis < 2; ++axis) {
            const auto patch = shape->ReversedChecked(axis);
            const auto twice = patch.Reversed(axis);
            Require(
                patch && twice && patch.Domain().period_ == shape->Domain().period_ &&
                    patch.Domain().range_ == shape->Domain().range_ &&
                    twice.ControlNet()->controls_ == original &&
                    patch.ControlNet()->basis_[1 - axis] == source->basis_[1 - axis],
                "tensor seam, domain or double reversal");
            Topology(patch.Triangulate(.035), shape == &sphere ? 2 : 0, shape == &cylinder ? 2 : 0);

            // Avoid knots so both evaluations approach the same side of each polynomial.
            const auto u = source->basis_[0].Range(), v = source->basis_[1].Range();
            for (unsigned i = 0; i < 32; ++i) {
                const double a = std::lerp(u.x, u.y, (i + .375) / 32.);
                const double b = std::lerp(v.x, v.y, ((i * 11) % 32 + .625) / 32.);
                const auto   x = shape->Jet(a, b).value();
                const auto   y =
                    patch.Jet(axis ? a : u.x + u.y - a, axis ? v.x + v.y - b : b).value();
                const auto near = [](Point first, Point second) {
                    return glm::distance(first, second) < 1.e-10 * std::max(1., glm::length(first));
                };
                Require(
                    near(x.point_, y.point_) && near(x.du_, axis ? y.du_ : -y.du_) &&
                        near(x.dv_, axis ? -y.dv_ : y.dv_) && near(x.duu_, y.duu_) &&
                        near(x.duv_, -y.duv_) && near(x.dvv_, y.dvv_) &&
                        near(x.Normal().value(), -y.Normal().value()),
                    "reversed tensor chain rule");
            }
        }
        Require(
            shape->ControlNet() == source && source->controls_ == original,
            "mutated source tensor");
    }

    // A tiny first span collapses during reflection, even though all source knots are finite.
    const auto                tiny   = Basis::Create(1, std::array{0., 0., 1.e-40, 1., 1.}).value();
    const auto                simple = Basis::Uniform(1).value();
    std::array<glm::dvec4, 6> net;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const unsigned w = axis ? 2 : 3;
        for (unsigned i = 0; i < net.size(); ++i) {
            net[i] = {i % w, i / w, 0., 1.};
        }
        const auto patch = Surface::Nurbs(axis ? simple : tiny, axis ? tiny : simple, net);
        const auto raw   = patch.ReversedData(axis);
        Require(
            raw && raw->knots_[axis][2] == 1. && !patch.Reversed(axis) &&
                !patch.ReversedChecked(axis) && patch.Reversed(1 - axis) &&
                !patch.ReversedChecked(1 - axis) && patch.ControlNet()->basis_[axis] == tiny,
            "lost span in reflected or untouched direction");
    }
}

/**
 * @brief Tests analytic and spline display paths, exceptional inputs and budget failure.
 */
void MeshChecks() {
    const auto sphere = Sphere(4.);
    const auto mesh   = sphere.Triangulate(.01);
    Topology(mesh, 2, 0);
    CheckDeviation(mesh, [](Point p) { return std::abs(glm::length(p) - 4.); }, .01);
    const auto torus = Torus(6., 1.5).Triangulate(.01);
    Topology(torus, 0, 0);
    CheckDeviation(
        torus,
        [](Point p) { return std::abs(std::hypot(std::hypot(p.x, p.y) - 6., p.z) - 1.5); },
        .01);
    Topology(CylinderSide(2., 4.).Triangulate(), 0, 2);
    Topology(ConeSide(2., 4.).Triangulate(), 1, 1);
    const auto circle   = Curve::Arc({}, {1., 0., 0.}, {0., 0., 1.}, 2. * kPi).value();
    const auto rational = Extrude(circle, {0., 0., 4.}).Triangulate(.005);
    Topology(rational, 0, 2);
    CheckDeviation(rational, [](Point p) { return std::abs(std::hypot(p.x, p.y) - 1.); }, .005);
    const std::array<Point, 4> corners{
        {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 2}}
    };
    const auto patch = Bezier(2, 2, corners);
    const auto bent  = patch.Triangulate(.01);
    Topology(bent, 1, 1);
    Require(bent.deviation_ <= .01 && bent.triangles_.size() > 2, "diagonal refinement");

    TessellationOptions options;
    options.max_triangles_ = 2;
    const auto failed      = sphere.Triangulate(options);
    Require(
        !failed && failed.status_ == MeshStatus::BUDGET && failed.positions_.empty() &&
            failed.triangles_.empty(),
        "partial budget result");
    options.bounds_ = std::array<glm::dvec2, 2>{
        {{-5, 5}, {2, 4}}
    };
    Topology(Surface::Plane().Triangulate(options), 1, 1);
    const Point offset(1.e10, -1.e10, 2.e10);
    const auto  distant = Sphere(5., offset);
    Require(
        distant.Triangulate(.01).status_ == MeshStatus::PRECISION, "loss of position precision");
    options         = {};
    options.origin_ = offset;
    Topology(distant.Triangulate(options), 2, 0);
    Require(
        !Sphere(-1.) && !Torus(1., 2.) && !Surface::Plane().Triangulate() &&
            !sphere.Triangulate(kNaN) && !sphere.Triangulate(-.1),
        "invalid display input");
    Require(sphere.Triangulate(.00000000000001).triangles_.empty(), "unbounded subdivision");
}

/**
 * @brief Exercises 1,024 deterministic changes of scale, shape and boundary configuration.
 */
void MeshPressure() {
    for (unsigned i = 1; i <= 1024; ++i) {
        const double size      = .125 + i * .01271;
        const double tolerance = size * (.015 + .002 * (i % 23));
        switch (i % 4) {
        case 0: {
            const auto mesh = Sphere(size).Triangulate(tolerance);
            Topology(mesh, 2, 0);
            CheckDeviation(
                mesh, [&](Point p) { return std::abs(glm::length(p) - size); }, tolerance);
            break;
        }
        case 1: {
            const auto tube = size * (.1 + .03 * (i % 25));
            const auto mesh = Torus(size, tube).Triangulate(tolerance);
            Topology(mesh, 0, 0);
            CheckDeviation(
                mesh,
                [&](Point p) {
                    return std::abs(std::hypot(std::hypot(p.x, p.y) - size, p.z) - tube);
                },
                tolerance);
            break;
        }
        case 2: {
            const double height = size * (.4 + .16 * (i % 20));
            const auto   mesh   = ConeSide(size, height).Triangulate(tolerance);
            Topology(mesh, 1, 1);
            CheckDeviation(
                mesh,
                [&](Point p) {
                    return std::abs(std::hypot(p.x, p.y) - size * (1. - p.z / height));
                },
                tolerance);
            break;
        }
        default: {
            const std::array<Point, 4> points{
                {{0, 0, 0}, {size, 0, 0}, {0, size, 0}, {size, size, size}}
            };
            const auto mesh = Bezier(2, 2, points).Triangulate(tolerance);
            Topology(mesh, 1, 1);
            CheckDeviation(
                mesh, [&](Point p) { return std::abs(p.z - p.x * p.y / size); }, tolerance);
            break;
        }
        }
    }
}
}

/**
 * @brief Runs independent checks on the public surface API.
 * @return Nonzero on an invalid shape, differential, seam, winding or budget result.
 */
int main() {
    try {
        BasisChecks();
        PointSetChecks();
        CurveChecks();
        CubicChecks();
        LineAdmissionChecks();
        CutChecks();
        CellChecks();
        TensorEditChecks();
        PatchChecks();
        GridChecks();
        ReversalChecks();
        MeshChecks();
        MeshPressure();
        std::cout << "Solid geometry and rendering checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
