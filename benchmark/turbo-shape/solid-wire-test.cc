/**
 * @file solid-wire-test.cc
 * @brief Exercises spatial wire classification, bounded cuts and retained split provenance.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <solid/solid.h>
#include <solid/split/wire.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <string_view>
#include <glm/geometric.hpp>

namespace {

using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/*
 * Canonical world axes and a nonmonotone selection of all box faces.
 */
constexpr Point                      kX(1., 0., 0.), kY(0., 1., 0.), kZ(0., 0., 1.);
constexpr std::array<std::size_t, 6> kFaces{4, 1, 3, 0, 5, 2};

/**
 * @brief Checks every branch even in release builds.
 * @param ok Required condition.
 * @param reason Failure message.
 */
void Require(bool ok, const char* reason) {
    if (!ok) {
        std::cerr << reason << '\n';
        std::exit(1);
    }
}

/**
 * @brief Looks up a box face by outward normal rather than creation order.
 * @param body Box snapshot.
 * @param direction Desired outward normal.
 * @return Snapshot face id.
 */
std::size_t Face(const Body& body, Point direction) {
    const BodyQuery query(body);
    for (auto id : kFaces) {
        const auto plane = query.FacePlane(id);
        if (plane && glm::dot(glm::cross(plane->du_, plane->dv_), direction) > .999) {
            return id;
        }
    }
    std::exit(2);
}

/**
 * @brief Verifies original edge ids, new seams and exact fragment coverage.
 * @param record Operation with retained source.
 */
void CheckTrace(const SplitRecord& record) {
    const auto& source = record.source_.Shell();
    const auto& output = record.result_.body_.Shell();
    Require(
        output.IsClosedManifold() && record.faces_.size() == output.faces_.size() &&
            record.edges_.size() == output.edges_.size(),
        "untracked entities");
    std::vector<double> lengths(source.edges_.size());
    std::size_t         seams = 0;
    for (std::size_t i = 0; i < output.edges_.size(); ++i) {
        const auto  edge  = output.edges_[i];
        const auto& a     = output.uses_[edge.x];
        const auto& b     = output.uses_[edge.y];
        const auto  left  = record.faces_[output.loops_[a.loop_].face_];
        const auto  right = record.faces_[output.loops_[b.loop_].face_];
        if (!record.edges_[i]) {
            ++seams;
            Require(left.source_ == right.source_ && left.split_ && right.split_, "seam parent");
            continue;
        }

        /*
         * The directed line is checked geometrically as well as by ancestry.
         * Every original edge must be covered exactly once in total length.
         */
        const auto origin = *record.edges_[i];
        Require(
            origin < source.edges_.size() && left.source_ != right.source_, "invalid edge origin");
        const auto original = source.edges_[origin];
        const auto p        = source.vertices_[source.uses_[original.x].vertex_];
        const auto q        = source.vertices_[source.uses_[original.y].vertex_];
        const auto from = output.vertices_[a.vertex_], to = output.vertices_[b.vertex_];
        for (auto point : {from, to}) {
            Require(
                glm::length(glm::cross(point - p, q - p)) < 1.e-9 &&
                    glm::dot(point - p, point - q) <= 1.e-9,
                "fragment off original");
        }
        lengths[origin] += glm::distance(from, to);
    }
    Require(seams > 0, "missing seams");
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        const auto edge = source.edges_[i];
        const auto a    = source.vertices_[source.uses_[edge.x].vertex_];
        const auto b    = source.vertices_[source.uses_[edge.y].vertex_];
        Require(std::abs(lengths[i] - glm::distance(a, b)) < 1.e-9, "incomplete edge");
    }
}

/**
 * @brief Checks strict selection, partial splits, consecutive cuts and history lifetimes.
 */
void History() {
    const auto       box  = Box(Point(10.));
    const auto       left = Face(box, -kX), right = Face(box, kX), top = Face(box, kZ);
    const std::array ids{right, top, left};
    const PlaneForm  cut{3. * kX, kY, kZ};
    BodyHistory      stack(2);
    Require(
        stack.Commit(box) && !stack.CommitSplit(ids, cut) &&
            &stack.Current().Shell() == &box.Shell(),
        "strict miss changed snapshot");
    const auto result = stack.CommitSplit(ids, cut, true);
    Require(
        result && result->missed_ == std::vector{right, left} &&
            result->result_.added_ == std::vector<std::size_t>{0, 1, 0},
        "miss order");
    CheckTrace(*result);
    const auto snapshot = stack.Current();
    for (unsigned i = 0; i < 1024; ++i) {
        Require(
            stack.Undo() && !stack.CurrentSplit() && &stack.Current().Shell() == &box.Shell() &&
                !stack.CommitSplit(ids, cut) && stack.Redo() && stack.CurrentSplit() == result &&
                &stack.Current().Shell() == &snapshot.Shell(),
            "history or redo lost");
    }

    /*
     * Intersecting imprints split earlier seams into new segments with no
     * source edge. Test a replacement branch and a subsequent eviction.
     */
    const std::array<PlacedSegment, 1> x{
        SpatialLine{Point(4., 1., 2.), Point(4., 8., 8.)}
    };
    const std::array<PlacedSegment, 1> y{
        SpatialLine{Point(1., 6., 4.), Point(9., 6., 1.)}
    };
    const std::array wires{
        SweptCurve{x, kZ},
        SweptCurve{y, kZ}
    };
    const SplitTool tool = std::span<const SweptCurve>(wires);
    Require(stack.Undo(), "restore source");
    const auto grid = stack.CommitSplit(kFaces, tool);
    Require(grid && grid->result_.body_.Counts().faces_ == 16 && !stack.Redo(), "two-wire grid");
    CheckTrace(*grid);
    Require(
        stack.Commit(Box(Point(7.))) && !stack.CurrentSplit() && stack.Undo() &&
            stack.CurrentSplit() == grid && !stack.Undo(),
        "retention");
    stack.Clear();
    Require(!stack.CurrentSplit() && result->source_.Counts().faces_ == 6, "record lifetime");
    CheckTrace(*result);
    Require(
        !SplitAllFaces(box, std::array{left, right}, cut) &&
            !SplitFacesWhereCrossed(box, std::array{left, right}, cut),
        "all missed");

    const std::array<std::vector<SketchSegment>, 1> sketch{{{PlanarLine{{{3., 1.}, {3., 4.}}}}}};
    const auto fromSketch = SplitAllFaces(box, std::array{top}, SketchCuts{{}, sketch});
    Require(fromSketch && fromSketch->result_.added_[0] == 1, "sketch imprint");
    CheckTrace(*fromSketch);
    const auto halves = SplitBodyWithTool(box, std::span<const SweptCurve>(wires).first(1));
    Require(
        halves && std::abs(halves->front_.front().Volume() - 400.) < 1.e-8 &&
            std::abs(halves->back_.front().Volume() - 600.) < 1.e-8,
        "wire sides");
}

/**
 * @brief Checks finite coverage, orientation and nonextension of selected sheet faces.
 */
void BoundedSheet() {
    const auto box   = Box(Point(10.));
    const auto sheet = Box({14., 14., 1.}, {-2., -2., 4.});
    const auto top   = Face(sheet, kZ);
    const auto parts = SplitBodyByFaces(box, sheet, top);
    Require(
        parts && parts->front_.front().Centroid().z > 5. && parts->back_.front().Centroid().z < 5.,
        "bounded sheet normal");
    const auto cut = SplitAllFaces(sheet, std::array{top}, PlaneForm{5. * kX, kY, kZ});
    Require(cut && cut->result_.added_[0] == 1, "sheet setup");
    const auto& divided = cut->result_.body_;
    const auto  first = cut->result_.first_[0], second = first + 1;
    Require(
        !SplitBodyByFaces(box, divided, first) && !SplitBodyByFaces(box, divided, second),
        "partial sheet overextended");
    const auto joined = SplitBodyByFaces(box, divided, second, std::array{first, second, first});
    Require(
        joined && joined->front_.front().Shell().IsClosedManifold() &&
            std::abs(joined->back_.front().Volume() - 500.) < 1.e-9,
        "bounded union");
    Require(
        !SplitBodyByFaces(box, divided, first, std::array<std::size_t, 1>{999}) &&
            !SplitBodyByFaces(box, sheet, top, std::array{Face(sheet, kX)}),
        "unsafe sheet");
    const auto extended = SplitBodyWithTool(box, SplitFaceTool{divided, first});
    Require(extended && extended->front_.front().Volume() == 500., "extended face");
}

/**
 * @brief Compares a sheet made of two bounded faces with the original unbroken sheet.
 * @param emit Print canonical topology and exact lattice mass properties.
 */
void Sheets(bool emit) {
    for (unsigned i = 0; i < 512; ++i) {
        const double x = 8. + i % 23, y = 9. + i % 19, h = 1. + (i % 113) / 8.;
        const auto   source = Box({x, y, 20.});
        const auto   sheet  = Box({x + 4., y + 4., 1.}, {-2., -2., h - 1.});
        const auto   top    = Face(sheet, kZ);

        /*
         * The seam plane crosses the tool and workpiece. In isolation
         * neither half covers the section. Together they must close it.
         */
        const auto cut = SplitAllFaces(sheet, std::array{top}, PlaneForm{.5 * x * kX, kY, kZ});
        Require(cut && cut->result_.added_[0] == 1, "sheet seam");
        CheckTrace(*cut);
        const auto  id   = cut->result_.first_[0];
        const auto& tool = cut->result_.body_;
        Require(!SplitBodyByFaces(source, tool, id), "incomplete sheet accepted");
        const auto parts = SplitBodyByFaces(source, tool, id, std::array{id + 1});
        Require(parts && parts->back_.size() == 1 && parts->front_.size() == 1, "sheet assembly");
        for (const auto* body : {&parts->back_.front(), &parts->front_.front()}) {
            const auto   count  = body->Counts();
            const auto   center = body->Centroid();
            const bool   back   = body == &parts->back_.front();
            const double height = back ? h : 20. - h;
            Require(
                body->Shell().IsClosedManifold() &&
                    std::abs(body->Volume() - x * y * height) < 1.e-9 &&
                    std::abs(body->Area() - 2. * (x * y + x * height + y * height)) < 1.e-9 &&
                    std::abs(center.z - (back ? h : h + 20.) * .5) < 1.e-10,
                "sheet conservation");
            if (emit) {
                std::cout << count.faces_ << ' ' << count.edges_ << ' ' << count.vertices_;
                for (auto value : {body->Volume(), body->Area(), center.x, center.y, center.z}) {
                    const auto integer = std::llround(value * 16.);
                    Require(std::abs(value * 16. - integer) < 1.e-7, "sheet rounding");
                    std::cout << ' ' << integer;
                }
                std::cout << '\n';
            }
        }
    }
}

/**
 * @brief Checks oriented strips and ambiguous fields against independent geometry.
 */
void Fields() {
    const auto                         box = Box(Point(10.));
    const BodyQuery                    query(box);
    const std::array                   ids{Face(box, -kX), Face(box, kX)};
    const std::array<PlacedSegment, 1> line{
        SpatialLine{Point(5., 4., 0.), Point(5., 6., 8.)}
    };
    const auto top = Face(box, kZ);
    Require(
        query.SweepDirection(std::array{top}, line) == kZ &&
            !query.SweepDirection(std::array{top}, line, kX) &&
            query.SweepDirection(std::array{top}, line, -2. * kZ) == -kZ,
        "sweep direction");
    const auto                         turn = 2. * std::numbers::pi;
    const std::array<PlacedSegment, 1> circle{
        SpatialArc{Point(0., 5., 0.), kZ, kX, 7., 0., turn}
    };
    const std::array<PlacedSegment, 4> cross{
        SpatialLine{Point(0., 0., 0.), Point(8., 8., 2.)},
        SpatialLine{Point(8., 8., 2.), Point(0., 8., 1.)},
        SpatialLine{Point(0., 8., 1.), Point(7., 0., 4.)},
        SpatialLine{Point(7., 0., 4.), Point(0., 0., 0.)}
    };
    const auto curve = Curve::Create(
        *Basis::Uniform(2),
        std::array{
            glm::dvec4(5., 0., 1., 1.), glm::dvec4(10., 10., 8., 2.), glm::dvec4(5., 10., 2., 1.)});
    Require(curve.has_value(), "rational setup");
    const std::array<PlacedSegment, 1> spline{*curve};
    const std::array                   wires{
        SweptCurve{line, kZ},
        SweptCurve{line, -kZ},
        SweptCurve{circle, kZ},
        SweptCurve{circle, -kZ},
        SweptCurve{circle, Point(1.e-12, 0., 1.)},
        SweptCurve{cross, kZ},
        SweptCurve{spline, kZ}
    };
    const auto result = query.SplitPieceSides(ids, std::span<const SweptCurve>(wires));
    Require(result && result->fields_.size() == wires.size(), "wire projection");
    for (std::size_t i = 0; i < wires.size(); ++i) {
        const auto a = result->sides_[0][i], b = result->sides_[1][i];
        Require(
            result->fields_[i] == (i >= 2 && i <= 5 ? FieldKind::LOOP : FieldKind::CURVE),
            "field kind");
        if (i == 5) {
            Require(!a && !b, "ambiguous loop classified");
        } else {
            Require(a == (i != 1) && b == (i == 1), "wrong wire side");
        }
    }
    const std::array bad{
        SweptCurve{line, Point(0.)}
    };
    const std::array<PlacedSegment, 1> axial{
        SpatialLine{Point(0.), kZ}
    };
    const std::array singular{
        SweptCurve{axial, kZ}
    };
    Require(
        !query.SplitPieceSides(ids, std::span<const SweptCurve>(bad)) &&
            !query.SplitPieceSides(ids, std::span<const SweptCurve>(singular)) &&
            !SplitAllFaces(box, kFaces, std::span<const SweptCurve>(wires)),
        "invalid sweep");
}

/**
 * @brief Emits direction decisions for independent Rust comparison.
 * @param emit Enable the canonical output stream.
 */
void Turns(bool emit) {
    for (unsigned i = 0; i < 100000; ++i) {
        const auto scale = std::ldexp(1., int(i % 33) - 16);
        const auto base  = ((i * 311) % 100003) / 128.;
        const auto point = [&](double x, double y, double z) {
            return Point(base + scale * x, scale * y - base, z * scale);
        };
        const auto a = point(0., 0., 0.), b = point(5., 0., 1.), c = point(5., 4., 2.),
                   d = point(0., 4., -1.);
        std::vector<Point> p;
        switch (i % 8) {
        case 0:  p = {a, b, c, d, a}; break;
        case 1:  p = {a, d, c, b, a}; break;
        case 2:  p = {a, c, d, point(4., 0., 2.), a}; break;
        case 3:  p = {a, b, c, point(2., 0., 7.), d, a}; break;
        case 4:  p = {a, b, b, c, d, a}; break;
        case 5:  p = {a, b, point(4., 1.e-10, 5.), a}; break;
        case 6:  p = {a, b, c, point(2., 1., -3.), d, a}; break;
        default: p = {a, b, c, d, b, a}; break;
        }
        const std::array directions{kZ, -kZ, Point(3., -4., 7.), kY};
        const auto       sign = Detail::WireTurn(p, directions[(i / 8) % 4]);
        const int        tag  = sign ? (*sign ? 1 : -1) : 0;
        if (i % 32 < 8) {
            constexpr std::array expected{1, -1, 0, 0, 1, 0, 1, 0};
            Require(tag == expected[i % 8], "analytic loop");
        }
        if (emit) {
            std::cout << tag << '\n';
        }
    }
}

/**
 * @brief Exports every length and chord endpoint as an IEEE binary64 bit pattern.
 * @param emit Enable direct comparison with the upstream path evaluator.
 */
void Samples(bool emit) {
    for (unsigned i = 0; i < 2048; ++i) {
        std::vector<glm::dvec4> controls;
        for (unsigned j = 0; j <= 1 + i % 9; ++j) {
            const double w = .5 + ((i + 3 * j) % 13) / 8.;
            controls.emplace_back(j * w, ((j * j + 7 * i) % 19) * w, ((j * 17 + i) % 31) * w, w);
        }
        const auto curve = Curve::Create(*Basis::Uniform(1 + i % 9), controls);
        Require(curve.has_value(), "failed to create path span");
        const std::array<PlacedSegment, 1> spans{*curve};
        const double                       length = Detail::WireLength(spans);
        const auto points = Detail::WireSamples(spans, std::max(length * 1.e-3, 1.e-9), 8192);
        Require(
            length > 0. && points.size() >= 2 &&
                points.front() == Detail::WireEnd(spans[0], false) &&
                points.back() == Detail::WireEnd(spans[0], true),
            "wire samples");
        if (emit) {
            std::cout << std::bit_cast<std::uint64_t>(length) << ' ' << points.size() - 1;
            for (std::size_t j = 1; j < points.size(); ++j) {
                for (int k = 0; k < 3; ++k) {
                    std::cout << ' ' << std::bit_cast<std::uint64_t>(points[j][k]);
                }
            }
            std::cout << '\n';
        }
    }
}

}

/**
 * @brief Runs all local checks and the optional external comparison stream.
 * @param argc Argument count.
 * @param argv Pass --emit to export all reference rows.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    const bool emit = argc == 2 && std::string_view(argv[1]) == "--emit";
    History();
    BoundedSheet();
    Fields();
    Turns(emit);
    Samples(emit);
    Sheets(emit);
    std::cerr << "Wire fields, bounded sheets, split provenance and path samples passed\n";
}
