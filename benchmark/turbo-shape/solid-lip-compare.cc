/**
 * @file solid-lip-compare.cc
 * @brief Checks native raised rims, retained sources, oriented undersides and packed meshes.
 */

#include "solid/held/band-rim.h"
#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Change = FaceEditHistory::Change;
using Point  = glm::dvec3;

/**
 * @brief Enforces a test condition in optimized builds.
 * @param value Expected invariant.
 * @param reason Failure diagnostic.
 */
void Require(bool value, const char* reason) {
    if (!value) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Creates a concentric square tube with optional eccentric bore.
 * @param outer Exterior half width.
 * @param inner Interior half width.
 * @param height Extrusion distance.
 * @param shift Horizontal bore displacement.
 * @return A checked planar ring.
 */
Body Square(double outer, double inner, double height, double shift = 0.) {
    Region profile;
    profile.outer_ = {
        {-outer, -outer},
        { outer, -outer},
        { outer,  outer},
        {-outer,  outer}
    };
    profile.holes_ = {
        {{shift - inner, -inner},
         {shift - inner, inner},
         {shift + inner, inner},
         {shift + inner, -inner}}
    };
    return Extrude(profile, height);
}

/**
 * @brief Checks edge incidence and outward winding of the residual deck after float packing.
 * @param body Newly inspected result.
 * @param deck Face left after raising the lip.
 * @param sign Expected signed Z direction.
 */
void Mesh(const Body& body, unsigned deck, double sign) {
    const auto mesh   = body.Triangulate(.05);
    const auto labels = mesh.triangle_faces_.empty()
                            ? body.TriangleFaces()
                            : std::span<const std::uint32_t>(mesh.triangle_faces_);
    Require(
        mesh && mesh.weld_.size() == mesh.positions_.size() &&
            labels.size() == mesh.triangles_.size(),
        "invalid display");
    std::vector<std::pair<unsigned, unsigned>> edges;
    edges.reserve(mesh.triangles_.size() * 3);
    unsigned seen = 0;
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto tri = mesh.triangles_[i];
        for (unsigned j = 0; j < 3; ++j) {
            const auto a = mesh.weld_.at(tri[j]), b = mesh.weld_.at(tri[(j + 1) % 3]);
            Require(
                a != b && a < mesh.positions_.size() && b < mesh.positions_.size(),
                "collapsed display edge");
            edges.emplace_back(a, b);
        }
        if (labels[i] == deck) {
            const Point p = mesh.positions_.at(tri.x);
            const auto  n = glm::cross(
                Point(mesh.positions_.at(tri.y)) - p, Point(mesh.positions_.at(tri.z)) - p);
            Require(n.z * sign > 0., "reversed deck");
            ++seen;
        }
    }
    Require(seen > 0, "missing deck");
    std::ranges::sort(edges);
    Require(
        std::adjacent_find(edges.begin(), edges.end()) == edges.end(), "duplicate directed edge");
    for (const auto& [a, b] : edges) {
        Require(
            std::binary_search(edges.begin(), edges.end(), std::pair{b, a}),
            "unpaired display edge");
    }
}

/**
 * @brief Exercises a sharp line to arc joint and a transformed, downward-facing rim.
 */
void DirectedProfiles() {
    using UV = glm::dvec2;
    const std::array<SketchSegment, 3> pie{
        PlanarLine{UV{}, UV(10., 0.)},
        CircularArc{{}, 10., 0., .5 * std::numbers::pi},
        PlanarLine{UV(0., 10.), UV{}}
    };
    const auto inset = Detail::BandRim::Inset(pie, 1., 1.e-5);
    Require(inset && inset->size() == 3, "sharp corner");
    const auto& arc  = std::get<CircularArc>((*inset)[1]);
    const auto& base = std::get<PlanarLine>((*inset)[0]);
    Require(
        std::abs(arc.radius_ - 9.) < 1.e-12 && glm::distance(base[0], UV(1., 1.)) < 1.e-12 &&
            glm::distance(base[1], UV(std::sqrt(80.), 1.)) < 1.e-12 &&
            std::abs(arc.start_ - std::atan2(1., std::sqrt(80.))) < 1.e-12 &&
            std::abs(arc.sweep_ + 2. * arc.start_ - .5 * std::numbers::pi) < 1.e-12,
        "trimmed arc");
    Require(!Detail::BandRim::Inset(pie, 8., 1.e-5), "inverted corner");
    const PlaneForm frame{
        {13., 22., -4.},
        { 0.,  1.,  0.},
        { 0.,  0.,  1.}
    };
    const auto source = HeldKernel::Hold(Tube(20., 16., 10., frame)).value();
    const auto result =
        HeldKernel::RaiseBand(source, frame.origin_ + 18. * frame.du_, 6., 3., false);
    Require(
        result && result->Native().Check(CheckLevel::ALL) &&
            std::abs(result->Native().Volume() - 2124. * std::numbers::pi) < 1.e-7,
        "rotated overhang");
}

/**
 * @brief Checks failed picks, invalid dimensions, collisions and unchanged history.
 */
void Refusals() {
    const auto      ring  = HeldKernel::Hold(Square(20., 16., 10., 1.)).value();
    const auto      block = HeldKernel::Hold(Box({20., 20., 10.})).value();
    FaceEditHistory history;
    history.faces_.emplace_back(Change::RIM, 123);
    const auto saved  = history.faces_;
    const auto reject = [&](const HeldBody& source, Point pick, double width, double height) {
        const auto volume = source.Native().Volume();
        Require(
            !HeldKernel::RaiseBand(source, pick, width, height, true, &history),
            "invalid lip published");
        Require(
            source.Native().Volume() == volume && history.faces_ == saved, "failure mutated state");
    };
    const Point pick{18., 0., 10.};
    reject(block, pick, 1., 2.);
    reject(ring, {200., 0., 10.}, 1., 2.);
    for (double bad :
         {-1.,
          0.,
          1.e-6,
          std::numeric_limits<double>::infinity(),
          std::numeric_limits<double>::quiet_NaN()}) {
        reject(ring, pick, bad, 2.);
        reject(ring, pick, 2., bad);
    }
    for (double width : {3., 4., 5., 20., 30.}) {
        reject(ring, pick, width, 2.);
    }
    for (bool round : {false, true}) {
        const auto regular =
            HeldKernel::Hold(round ? Tube(20., 16., 10.) : Square(20., 16., 10.)).value();
        for (double width : {4., 4. + 1.e-6, 4. - 1.e-6}) {
            reject(regular, pick, width, 2.);
        }
    }

    Stop      stop;
    WorkScope scope(stop);
    stop.Request();
    reject(ring, pick, 1., 2.);
}

/**
 * @brief Runs a complete two-loop lip and checks every history slot.
 * @param round Use two half-turn walls per circle.
 * @param outside Raise the exterior loop.
 * @param bottom Raise the lower face downwards.
 * @param radius Outer radius or square half width.
 * @param gap Width of the original annulus.
 * @param height Thickness of the initial body.
 * @param width Width of the raised band.
 * @param rise Outward travel.
 */
void Compare(
    bool   round,
    bool   outside,
    bool   bottom,
    double radius,
    double gap,
    double height,
    double width,
    double rise) {
    const auto inner = radius - gap;
    const auto source =
        HeldKernel::Hold(round ? Tube(radius, inner, height) : Square(radius, inner, height))
            .value();
    const auto      initial = source.Native().Volume();
    const Point     pick{radius - .5 * gap, 0., bottom ? 0. : height};
    FaceEditHistory history;
    const auto      result = HeldKernel::RaiseBand(source, pick, width, rise, outside, &history);
    Require(result.has_value(), "valid rim refused");
    const auto& body  = result->Native();
    const auto& shell = body.Shell();
    Require(
        body.Check(CheckLevel::ALL) && shell.IsClosedManifold() &&
            source.Native().Volume() == initial,
        "invalid result or source mutated");
    const auto& input = source.Native().Shell();
    const auto  n     = static_cast<unsigned>(input.faces_.size());
    const auto  face  = history.faces_.back().second;
    const auto& loop  = input.loops_.at(input.faces_.at(face).first_ + !outside);
    Require(
        history.faces_.size() == shell.faces_.size() &&
            shell.faces_.size() == n + 2 * loop.size_ + 1,
        "face count");
    for (unsigned i = 0; i < n - 1; ++i) {
        Require(
            history.faces_[i] == std::pair{Change::KEPT, i + (i >= face)}, "kept face identity");
    }
    Require(
        history.faces_[n - 1] == std::pair{Change::MODIFIED, face} &&
            history.faces_.back().first == Change::OFFSET,
        "face provenance");
    for (unsigned i = 0; i < 2 * loop.size_; ++i) {
        const auto edge = input.uses_[loop.first_ + i % loop.size_].edge_;
        Require(history.faces_[n + i] == std::pair{Change::WALL, edge}, "generator provenance");
    }
    const auto scale  = round ? std::numbers::pi : 4.;
    const auto high   = outside ? radius : inner + width;
    const auto low    = high - width;
    const auto volume = initial + scale * width * (high + low) * rise;
    const auto area =
        source.Native().Area() +
        2. * scale *
            ((high + low) * rise +
             (width > gap ? (high * high - low * low) - (radius * radius - inner * inner) : 0.));
    Require(
        std::abs(body.Volume() - volume) < 1.e-9 * volume &&
            std::abs(body.Area() - area) < 1.e-9 * area,
        "area or volume");
    Mesh(body, n - 1, bottom == (width > gap) ? 1. : -1.);
    std::cout << "closed " << shell.vertices_.size() << ' ' << shell.edges_.size() << ' '
              << shell.faces_.size() << ' ' << body.Area() << ' ' << body.Volume();
}
}

/**
 * @brief Validates rejected operations and streams measurements for each positive case.
 * @return Zero after processing all complete inputs.
 */
int main() {
    Refusals();
    DirectedProfiles();
    std::cout << std::setprecision(17);
    unsigned id;
    bool     round, outside, bottom;
    double   radius, gap, height, width, rise;
    while (std::cin >> id >> round >> outside >> bottom >> radius >> gap >> height >> width >>
           rise) {
        std::cout << id << ' ';
        Compare(round, outside, bottom, radius, gap, height, width, rise);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
