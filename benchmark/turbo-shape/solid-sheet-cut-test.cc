/**
 * @file solid-sheet-cut-test.cc
 * @brief Checks bounded cuts, simple oriented rings, probe selection and cancellation.
 */

#include <solid/held/held-kernel.h>
#include <solid/runtime/work-scope.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <random>
#include <source_location>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Ring   = std::vector<Point>;
using Kernel = HeldKernel;

/**
 * @brief Keeps structural checks active in optimized binaries.
 * @param condition Required invariant.
 * @param where Call site for reproducible failure messages.
 */
void Check(bool condition, std::source_location where = std::source_location::current()) {
    if (!condition) {
        throw std::runtime_error("sheet cut at line " + std::to_string(where.line()));
    }
}

/**
 * @brief Builds a checked open sheet from directed loops.
 * @param rings One or more closed spatial chains.
 * @return Held source sheet.
 */
PlanarSheet Make(const std::vector<Ring>& rings) {
    std::vector<PlacedSegment> lines;
    for (const auto& ring : rings) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            lines.emplace_back(SpatialLine{ring[i], ring[(i + 1) % ring.size()]});
        }
    }
    return Kernel::PlanarFaces(lines).value();
}

/**
 * @brief Reads each face in incidence order and checks area independently of kernel quadrature.
 * @param sheet A single retained region.
 * @return Positive net area after subtracting clockwise holes.
 */
double Area(const PlanarSheet& sheet) {
    const auto& top = sheet.Incidence();
    Check(top.IsSheet() && top.CheckStructure() && top.Faces().Ids().size() == 1);
    const auto&                frame  = sheet.Chart().frame_;
    const auto                 normal = glm::cross(frame.du_, frame.dv_);
    const auto                 loops  = top.FaceLoops(0).value();
    std::vector<unsigned char> seen(top.Vertices().Ids().size());
    double                     total = 0.;
    for (std::size_t j = 0; j < loops.size(); ++j) {
        const auto& rim = std::get<0>(loops[j]);
        Check(rim.size() >= 3);
        double sum = 0.;
        for (const auto& [edge, forward] : rim) {
            auto pair = top.EdgeVertices(edge).value();
            if (!forward) {
                std::swap(pair[0], pair[1]);
            }
            Check(!seen.at(pair[0]));
            seen[pair[0]] = 1;
            const auto a  = sheet.VertexPoint(pair[0]).value() - frame.origin_;
            const auto b  = sheet.VertexPoint(pair[1]).value() - frame.origin_;
            Check(glm::length(a - b) > 1.e-6 && std::abs(glm::dot(normal, a)) < 1.e-9);
            sum += glm::dot(normal, glm::cross(a, b));
        }
        Check(j ? sum < 0. : sum > 0.);
        total += sum * .5;
    }
    Check(std::ranges::find(seen, 0) == seen.end() && total > 0.);
    Check(std::abs(sheet.Properties(0).value().first - total) < 1.e-9 * total);
    return total;
}

/**
 * @brief Checks a finite cutter passing through two arms, one arm, a bore or a gap.
 */
void Regions() {
    const auto source = Make({
        {{0, 0, 0},
         {10, 0, 0},
         {10, 8, 0},
         {7, 8, 0},
         {7, 2, 0},
         {3, 2, 0},
         {3, 8, 0},
         {0, 8, 0}}
    });
    const auto blade  = [](double a, double b) {
        return Make({
            {{a, 4, -2}, {b, 4, -2}, {b, 4, 2}, {a, 4, 2}}
        });
    };
    const auto cutter = blade(-1, 11);
    const auto all    = Kernel::SplitSheetWhereItCuts(source, cutter).value();
    Check(
        all.size() == 3 && std::abs(Area(all[0]) - 12.) < 1.e-10 &&
        std::abs(Area(all[1]) - 12.) < 1.e-10 && std::abs(Area(all[2]) - 32.) < 1.e-10);
    const std::array picks{Point(1, 7, 3), Point(9, 6, -1), Point(1, 7, 0)};
    const auto       arms = Kernel::TrimKeep(source, cutter, picks).value();
    Check(arms.size() == 2 && std::abs(Area(arms[0]) + Area(arms[1]) - 24.) < 1.e-10);
    const auto one = Kernel::SplitSheetWhereItCuts(source, blade(-1, 6)).value();
    Check(one.size() == 2 && std::abs(Area(one[0]) + Area(one[1]) - 56.) < 1.e-10);
    Check(Kernel::SplitSheetWhereItCuts(source, blade(1, 9)).value().empty());
    Check(Kernel::SplitSheetWhereItCuts(source, blade(3.5, 6.5)).value().empty());
    const auto bore = Make({
        {{0, 0, 0}, {10, 0, 0}, {10, 8, 0}, {0, 8, 0}},
        {{3, 1, 0},  {3, 7, 0},  {7, 7, 0}, {7, 1, 0}}
    });
    Check(Kernel::SplitSheetWhereItCuts(bore, blade(-1, 5)).value().empty());
    const auto opened = Kernel::SplitSheetWhereItCuts(bore, cutter).value();
    Check(
        opened.size() == 2 && std::abs(Area(opened[0]) - 28.) < 1.e-10 &&
        std::abs(Area(opened[1]) - 28.) < 1.e-10);
    const auto window = Make({
        {{-1, 4, -2}, {11, 4, -2}, {11, 4, 2}, {-1, 4, 2}},
        { {1, 4, -1},   {1, 4, 1},  {8, 4, 1}, {8, 4, -1}}
    });
    Check(Kernel::SplitSheetWhereItCuts(bore, window).value().empty());
    for (Point p :
         {Point(1., 4., 0.), Point(1., 4.000001, 0.), Point(5., 7., 0.), Point(NAN, 0., 1.)}) {
        Check(!Kernel::TrimKeep(source, cutter, {&p, 1}));
    }
    Check(
        !Kernel::TrimKeep(source, cutter, {}) &&
        !Kernel::TrimKeep(source, cutter, std::vector<Point>(10001, picks[0])));
    Check(
        !Kernel::SplitSheetWhereItCuts(source, source) &&
        !Kernel::SplitSheetWhereItCuts(source, bore));
}

/**
 * @brief Cancels each stage of an ordered pair and verifies that both source meshes survive.
 */
void Atomic() {
    const auto  a      = Make({
        {{0, 0, 0}, {8, 0, 0}, {8, 6, 0}, {0, 6, 0}}
    });
    const auto  b      = Make({
        {{0, 2, -4}, {8, 2, -4}, {8, 2, 3}, {0, 2, 3}}
    });
    const auto  before = a.Triangulate(.01), other = b.Triangulate(.01);
    const Point left(1, 1, 0), right(1, 2, 1);
    const auto  run   = [&] { return Kernel::MutualTrim(a, b, left, right); };
    const auto  token = CancelToken::AfterPolls(UINT64_MAX);
    {
        const WorkScope scope(token);
        const auto      result = run().value();
        Check(
            std::abs(Area(result.first) - 16.) < 1.e-10 &&
            std::abs(Area(result.second) - 24.) < 1.e-10);
    }
    const auto polls = token.Polls().value();
    Check(polls > 4 && !Kernel::MutualTrim(a, b, left, {1., 2., 0.}));
    for (unsigned i = 1; i <= polls; ++i) {
        const auto      stop = CancelToken::AfterPolls(i);
        const WorkScope scope(stop);
        Check(!run() && stop.Polls() == i);
    }
    const auto after = a.Triangulate(.01), again = b.Triangulate(.01);
    Check(
        before && other && after && again && before.positions_ == after.positions_ &&
        before.triangles_ == after.triangles_ && before.uvs_ == after.uvs_ &&
        before.weld_ == after.weld_ && other.positions_ == again.positions_ &&
        other.triangles_ == again.triangles_ && other.uvs_ == again.uvs_ &&
        other.weld_ == again.weld_);
}

/**
 * @brief Checks random oblique inputs against independent rectangle area and centroid formulas.
 * @param count Number of deterministic cases.
 */
void Stress(unsigned count) {
    std::mt19937 rng(42251);
    const auto   number = [&] { return std::uniform_real_distribution<double>(1., 9.)(rng); };
    for (unsigned i = 0; i < count; ++i) {
        const Point  o(number(), number(), number());
        const auto   u = glm::normalize(Point(number(), -number(), number()));
        const auto   v = glm::normalize(glm::cross(u, Point(0., 1., 0.)));
        const auto   n = glm::cross(u, v);
        const double w = number(), a = number(), b = number();
        const auto   corner = o + w * u;
        const auto   base   = Make({
            {o - a * v, corner - a * v, corner + b * v, o + b * v}
        });
        const auto   blade  = Make({
            {o - u - n, corner + u - n, corner + u + n, o - u + n}
        });
        const auto   pieces = Kernel::SplitSheetWhereItCuts(base, blade).value();
        Check(pieces.size() == 2);
        Check(
            std::abs(Area(pieces[0]) - w * b) < 1.e-8 && std::abs(Area(pieces[1]) - w * a) < 1.e-8);
        const auto keep = o + .5 * (w * u - a * v);
        const auto one  = Kernel::TrimKeep(base, blade, {&keep, 1}).value();
        Check(one.size() == 1 && std::abs(Area(one[0]) - w * a) < 1.e-8);
        Check(glm::length(one[0].Properties(0).value().second - keep) < 1.e-8);
    }
}
}

/**
 * @brief Runs deterministic geometry, refusal and atomicity tests.
 * @param argc Number of command arguments.
 * @param argv Optional stress case count.
 * @return Zero after all checks.
 */
int main(int argc, char** argv) {
    const unsigned count = argc == 2 ? std::stoul(argv[1]) : 1024;
    Regions();
    Atomic();
    Stress(count);
    std::cout << "sheet cut ok " << count << '\n';
}
