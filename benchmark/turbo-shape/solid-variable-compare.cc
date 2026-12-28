/**
 * @file solid-variable-compare.cc
 * @brief Checks variable rounds, scalar laws, clipping and tangent chain operations.
 */

#include "solid/variable-input.h"
#include "solid/variable-sampling.h"

#include "solid/blend/variable.h"
#include "solid/blend/variable-arc.h"
#include "solid/blend/variable-band.h"
#include "solid/blend/variable-extend.h"
#include "solid/blend/variable-law.h"
#include "solid/blend/variable-plane.h"
#include "solid/blend/variable-predict.h"
#include "solid/blend/variable-seed.h"
#include "solid/blend/variable-trace.h"
#include "solid/topo/edge-pick.h"
#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace XOS::TS::Solid;
using VariableTests::Bits;
using VariableTests::Input;
using VariableTests::Sampling;
using Point = glm::dvec3;

/**
 * @brief Checks every invariant in optimized builds.
 * @param value Required condition.
 * @param message Invariant description.
 */
void Require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Validates connectivity, mass and independent replay of a retained result.
 * @param body Newly published solid.
 */
void Closed(const Body& body) {
    Require(
        body && body.Shell().IsClosedManifold() && body.Check(CheckLevel::ALL) &&
            body.Volume() > 0. && body.Area() > 0.,
        "invalid variable blend");
}

/**
 * @brief Emits a law's structure for an independent comparison with the pinned editor.
 * @param law Editor output, absent for a refused operation.
 */
void Emit(const std::optional<RadiusSpline>& law) {
    if (!law) {
        std::cout << " 0";
        return;
    }
    const auto& profile = law->Profile();
    std::cout << ' ' << profile.Space().Degree() << ' ' << profile.Controls().size();
    for (auto value : profile.Space().Knots()) {
        Bits(value);
    }
    for (auto p : profile.Controls()) {
        Bits(p.x);
    }
    for (auto value : law->Greville()) {
        Bits(value);
    }
}

/**
 * @brief Replays the exact same sequence of editor operations on the C++ implementation.
 */
void Editor() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        bool               smooth;
        input >> smooth;
        std::vector<glm::dvec2> points;
        glm::dvec2              p;
        while (input >> p.x >> p.y) {
            points.push_back(p);
        }
        auto law = RadiusSpline::OfPoints(points, smooth);
        if (!law) {
            std::cout << "0\n";
            continue;
        }
        Emit(law->Reversed());
        Emit(law->Insert(.359417));
        Emit(law->Remove(law->Profile().Controls().size() / 2));
        Emit(law);
        for (unsigned i = 0; i <= 20; ++i) {
            Bits(law->Evaluate(i / 20.).value());
        }
        std::cout << '\n';
    }
}

/**
 * @brief Evaluates a mapped radius and both native derivatives.
 * @param row Edge bounds, assigned map and parameter.
 * @param law Bounded spline.
 */
void Jet(const Input& row, const RadiusSpline& law) {
    const auto jet = law.Jet(row.t_, {row.lo_, row.hi_}, {row.a_, row.b_}, row.reverse_).value();
    Bits(jet.x);
    Bits(jet.y);
    Bits(jet.z);
}

/**
 * @brief Prints all cubic arc controls without passing through a surface conversion.
 * @param row Section angle and radius.
 */
void Section(const Input& row) {
    const auto r   = row.radius_;
    const auto arc = Detail::VariableArc(
        {r, r, 0.}, {0., -1., 0.}, {-1., 0., 0.}, row.degrees_, r, row.kind_ == 'P');
    Require(bool(arc), "section");
    std::cout << ' ' << arc->Controls().size();
    for (const auto p : arc->Controls()) {
        Bits(p.x);
        Bits(p.y);
        Bits(p.z);
    }
}

/**
 * @brief Builds unequal collinear segments from independently indexed planar supports.
 * @param seam Whether one support is split by a transverse seam.
 * @param middle Include a fully internal segment bounded by two support seams.
 * @return Closed box with the first vertical edge split at height six.
 */
Body SplitBox(bool seam, bool middle = false) {
    const std::array points{
        Point(0., 0., 0.),
        Point(20., 0., 0.),
        Point(20., 20., 0.),
        Point(0., 20., 0.),
        Point(0., 0., 20.),
        Point(20., 0., 20.),
        Point(20., 20., 20.),
        Point(0., 20., 20.),
        Point(0., 0., 6.),
        Point(20., 0., 6.),
        Point(0., 0., 13.),
        Point(20., 0., 13.)};
    std::array<PlanarFace, 8> planes;
    planes[0].outer_ = {0, 3, 2, 1};
    planes[1].outer_ = {4, 5, 6, 7};
    planes[2].outer_ = {0, 1, 9, 8};
    planes[6].outer_ = {8, 9, 5, 4};
    planes[3].outer_ = {1, 2, 6, 5, 9};
    planes[4].outer_ = {2, 3, 7, 6};
    planes[5].outer_ = {3, 0, 8, 4, 7};
    if (!seam) {
        planes[2].outer_ = {0, 1, 5, 4, 8};
        planes[3].outer_ = {1, 2, 6, 5};
        return Body::FromFaces(std::span(points).first(9), std::span(planes).first(6));
    }
    if (!middle) {
        return Body::FromFaces(std::span(points).first(10), std::span(planes).first(7));
    }
    planes[3].outer_ = {1, 2, 6, 5, 11, 9};
    planes[5].outer_ = {3, 0, 8, 10, 4, 7};
    planes[6].outer_ = {8, 9, 11, 10};
    planes[7].outer_ = {10, 11, 5, 4};
    return Body::FromFaces(points, planes);
}

/**
 * @brief Checks all seam-welded triangles for valid incidence and opposite winding.
 * @param body Verified candidate.
 */
void Mesh(const Body& body) {
    const auto mesh = body.Triangulate(.04, {});
    Require(
        mesh && !mesh.triangles_.empty() && mesh.weld_.size() == mesh.positions_.size() &&
            mesh.triangle_faces_.size() == mesh.triangles_.size(),
        "missing render mesh");
    std::vector<std::uint64_t> edges;
    edges.reserve(3 * mesh.triangles_.size());
    for (const auto tri : mesh.triangles_) {
        for (unsigned k = 0; k < 3; ++k) {
            const auto a = mesh.weld_.at(tri[k]), b = mesh.weld_.at(tri[(k + 1) % 3]);
            Require(a != b && a < mesh.weld_.size() && b < mesh.weld_.size(), "collapsed triangle");
            edges.push_back(
                (std::uint64_t(std::min(a, b)) << 33) | (std::uint64_t(std::max(a, b)) << 1) |
                std::uint64_t(a < b));
        }
    }
    std::ranges::sort(edges);
    Require(edges.size() % 2 == 0, "open boundary");
    for (std::size_t i = 0; i < edges.size(); i += 2) {
        Require((edges[i] & 1u) == 0 && edges[i + 1] == edges[i] + 1, "unpaired edge");
    }
}

/**
 * @brief Integrates the squared radius independently on each knot span with four Gauss points.
 * @param law Degree at most three.
 * @return Mean squared radius along the entire chain.
 */
double Squared(const RadiusSpline& law) {
    const auto           knots = law.Profile().Space().Knots();
    constexpr std::array nodes{.3399810435848563, .8611363115940526};
    constexpr std::array weights{.6521451548625461, .3478548451374539};
    double               mean = 0.;
    for (std::size_t i = 1; i < knots.size(); ++i) {
        const auto half = (knots[i] - knots[i - 1]) / 2.;
        if (half == 0.) {
            continue;
        }
        for (unsigned j = 0; j < 2; ++j) {
            for (double sign : {-1., 1.}) {
                const auto r = law.Evaluate(knots[i - 1] + half * (1. + sign * nodes[j])).value();
                mean += r * r * half * weights[j];
            }
        }
    }
    return mean;
}

/**
 * @brief Checks true rail offsets and tangent planes, including both sides of an internal joint.
 * @param body Rounded solid.
 * @param row Original stock and traversal direction.
 * @param law Unit-domain radius law.
 */
void Rails(const Body& body, const Input& row, const RadiusSpline& law) {
    const auto& surfaces = body.Shell().geometry_->surfaces_;
    const auto  axis     = row.axis_;
    const auto  pick     = row.Pick();
    unsigned    strips   = 0;
    for (const auto& surface : surfaces) {
        const auto* net = surface.ControlNet();
        if (!net) {
            continue;
        }
        ++strips;
        const auto range = net->basis_[0].Range();
        for (unsigned j = 1; j < 16; ++j) {
            const auto t      = range.x + (range.y - range.x) * j / 16.;
            const auto radius = law.Evaluate(t).value();
            const auto z      = row.size_[axis] * (row.reverse_ ? 1. - t : t);
            unsigned   sides  = 0;
            for (double v : {0., 1.}) {
                const auto jet    = surface.Jet(t, v, 1).value();
                const auto point  = jet.point_;
                const auto normal = jet.Normal().value();
                Require(std::abs(point[axis] - z) < 1.e-9, "axial station");
                for (unsigned k = 1; k <= 2; ++k) {
                    const auto a = (axis + k) % 3, b = (axis + 3 - k) % 3;
                    if (std::abs(point[a] - pick[a]) < 1.e-9) {
                        Require(
                            std::abs(std::abs(point[b] - pick[b]) - radius) < 1.e-9,
                            "radius mismatch");
                        Require(std::abs(std::abs(normal[a]) - 1.) < 1.e-10, "lost tangency");
                        sides |= 1u << k;
                    }
                }
            }
            Require(sides == 6, "missing rail");
        }
    }
    Require(strips == (row.kind_ == 'B' ? 1u : 2u), "strip count");
    const double ideal  = (1. - std::numbers::pi / 4.) * Squared(law) * row.size_[axis];
    const double actual = row.size_[0] * row.size_[1] * row.size_[2] - body.Volume();
    Require(std::abs(actual - ideal) < 1.e-4 * ideal, "removed material");
}

/**
 * @brief Tests a retained box edge and prints native mass properties and vertices.
 * @param row Stock, pick and orientation.
 * @param law Bounded scalar spline.
 */
void Round(const Input& row, const RadiusSpline& law) {
    const auto body =
        row.kind_ == 'B' ? HeldKernel::Hold(Box({row.size_[0], row.size_[1], row.size_[2]})).value()
                         : HeldKernel::Hold(SplitBox(row.kind_ == 'C')).value();
    const auto  volume = body.Native().Volume();
    const auto  p      = row.Pick();
    const Point pick(p[0], p[1], p[2]);
    auto        start = pick;
    start[row.axis_]  = row.reverse_ ? row.size_[row.axis_] : 0.;
    const std::array picks{Point(0., 0., 13.), Point(0., 0., 3.)};
    const auto       result = row.kind_ == 'B' ? HeldKernel::FilletVariable(body, pick, start, law)
                                               : HeldKernel::FilletVariableChain(body, picks, start, law);
    Require(
        body.Native().Volume() == volume &&
            body.Native().Counts().faces_ == (row.kind_ == 'C' ? 7u : 6u),
        "stock mutation");
    if (!result) {
        std::cout << " refused";
        return;
    }
    const auto& out = result->Native();
    Closed(out);
    Mesh(out);
    Rails(out, row, law);
    const auto counts = out.Counts();
    std::cout << " ok " << counts.vertices_ << ' ' << counts.edges_ << ' ' << counts.faces_ << ' '
              << out.Area() << ' ' << out.Volume();
    for (const auto v : out.Shell().vertices_) {
        std::cout << ' ' << v.x << ' ' << v.y << ' ' << v.z;
    }
}

/**
 * @brief Builds the variable-width swept plate and wall as an independent planar shell.
 * @param width End width in model units.
 * @return Closed stock before rounding.
 */
Body Ledge(double width) {
    std::vector<Point>      vertices;
    std::vector<PlanarFace> faces;
    for (const auto x : {0., 40.}) {
        const auto w = x == 0. ? 20. : width;
        vertices.insert(
            vertices.end(),
            {
                {x,  0.,   0.},
                {x,   w,   0.},
                {x,   w, -15.},
                {x, 30., -15.},
                {x, 30.,  30.},
                {x,   w,  30.},
                {x,   w,  15.},
                {x,  0.,  15.}
        });
    }
    for (unsigned i = 0; i < 8; ++i) {
        const auto j = (i + 1) % 8;
        faces.push_back({
            {i, j, j + 8, i + 8},
            {},
            {},
            false
        });
    }
    faces.push_back({
        {7, 6, 5, 4, 3, 2, 1, 0},
        {},
        {},
        false
    });
    faces.push_back({
        {8, 9, 10, 11, 12, 13, 14, 15},
        {},
        {},
        false
    });
    return Body::FromFaces(vertices, faces);
}

/**
 * @brief Writes one lattice on the complete clipped domain.
 * @param surface Checked spline band.
 * @param sampling Grid resolution or equal-height midline sampling.
 */
void Grid(const Surface& surface, Sampling sampling) {
    const auto range = surface.ControlNet()->basis_[0].Range();
    std::cout << " grid";
    const unsigned nu = sampling == Sampling::DENSE ? 128 : 16,
                   nv = sampling == Sampling::DENSE ? 16 : 8;
    for (unsigned i = 0; i <= nu; ++i) {
        for (unsigned j = 0; j <= nv; ++j) {
            const auto q =
                surface.Point(std::lerp(range.x, range.y, double(i) / nu), double(j) / nv).value();
            std::cout << ' ' << q.x << ' ' << q.y << ' ' << q.z;
        }
    }
}

/**
 * @brief Compares independent and compatible cubic fits at measured contact stations.
 * @return Zero for a complete sequence of center and radial vector triples.
 */
int Contacts() {
    unsigned id = 0, count = 0;
    while (std::cin >> id) {
        Require(bool(std::cin >> count) && count && count <= 4096, "contact count");
        Detail::VariableSections          family;
        std::vector<std::array<Point, 3>> stations(count);
        for (auto& station : stations) {
            for (auto& p : station) {
                Require(bool(std::cin >> p.x >> p.y >> p.z), "contact coordinates");
            }
            Require(family.Include(station[1], station[2]), "contact range");
        }
        std::cout << id;
        Detail::VariableSections independent;
        for (const auto& [center, first, last] : stations) {
            for (const auto* sections : {&independent, &family}) {
                const auto arc = sections->Contact(center, first, last);
                Require(bool(arc), "contact fit");
                std::cout << ' ' << arc->Controls().size();
                for (const auto& pole : arc->Controls()) {
                    Bits(pole.x);
                    Bits(pole.y);
                    Bits(pole.z);
                }
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Fits the perpendicular unit frame after accumulating all contact distances.
 * @param trace Original or independently solved stations of one band.
 * @return Section size or zero for an unavailable trace.
 */
std::size_t Width(std::span<const Detail::VariableStation> trace) {
    Detail::VariableSections sections;
    const Point              x(1., 0., 0.), y(0., 1., 0.);
    if (!sections.Include(x, y) || !sections.IncludeContacts(trace)) {
        return 0;
    }
    return sections.Contact(Point(0.), x, y).value().Controls().size();
}

/**
 * @brief Reports both terminal transverse derivatives or the independent transverse size.
 * @param capStep Probe physical caps using one-sided differences.
 * @param widths Measure the contact family in the bidirectional chart.
 * @return Nonzero on a malformed split sweep.
 */
int Rails(bool widths = false, bool capStep = false) {
    std::cout << std::setprecision(17);
    Input row;
    while (row.Read()) {
        Require(row.kind_ == 'C', "expected a split sweep");
        auto law = RadiusSpline::Create(row.degree_, row.knots_, row.radii_).value();
        if (row.reverse_) {
            law = law.Reversed().value();
        }
        for (unsigned edge = 0; edge < 2; ++edge) {
            const glm::dmat3 frame{
                {0., 0.,             1.},
                {1., 1.,             0.},
                {0., 0., edge ? 6. : 0.}
            };
            const glm::dvec2 range = edge ? glm::dvec2(.3, 1.) : glm::dvec2(0., .3);
            const auto       trace = Detail::VariableTrace(
                law.Profile(), edge ? 14. : 6., 2., 20., true, range, frame, widths, capStep);
            if (widths) {
                std::cout << row.id_ << ' ' << edge << ' ' << Width(trace) << '\n';
                continue;
            }
            std::cout << row.id_ << ' ' << edge << ' ' << trace.size();
            if (trace.size() > 1) {
                const auto& last   = trace.back();
                const auto  span   = last.parameter_ - trace[trace.size() - 2].parameter_;
                const auto  handle = last.RailControl(-span);
                std::cout << ' ' << span << ' ' << last.tangent_.y << ' ' << last.opposite_ << ' '
                          << last.point_.y << ' ' << handle.y << ' ' << handle.z;
            }
            std::cout << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Recomputes split-sweep subdivision from raw intersection stations.
 * @return Zero when both strips of every law have been processed.
 */
int Stations() {
    std::cout << std::setprecision(17);
    Input row;
    while (row.Read()) {
        Require(row.kind_ == 'C', "expected a split sweep");
        auto law = RadiusSpline::Create(row.degree_, row.knots_, row.radii_).value();
        if (row.reverse_) {
            law = law.Reversed().value();
        }
        std::cout << row.id_;
        for (unsigned edge = 0; edge < 2; ++edge) {
            unsigned count = 0;
            Require(bool(std::cin >> count) && count >= 2 && count <= 5000, "station count");
            std::vector<Detail::VariableStation> trace(count);
            for (auto& p : trace) {
                Require(
                    bool(
                        std::cin >> p.parameter_ >> p.point_.x >> p.point_.y >> p.tangent_.x >>
                        p.tangent_.y),
                    "incomplete intersection");
                p.opposite_ = p.tangent_.y;
            }
            const glm::dvec2 range   = edge ? glm::dvec2(.3, 1.) : glm::dvec2(0., .3);
            auto             refined = Detail::RefineVariableTrace(
                law.Profile(), edge ? 14. : 6., 2., 20., range, std::move(trace));
            std::cout << ' ' << refined.size();
            for (const auto& p : refined) {
                std::cout << ' ' << p.parameter_ << ' ' << p.point_.x << ' ' << p.point_.y << ' '
                          << p.tangent_.x << ' ' << p.tangent_.y;
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Fits independent bands from measured radial gaps. No shell is built in this mode.
 * @return Zero after consuming both frame sequences of every split sweep.
 */
int Frames() {
    std::cout << std::setprecision(17);
    Input row;
    while (row.Read()) {
        Require(row.kind_ == 'C', "expected a split sweep");
        auto law = RadiusSpline::Create(row.degree_, row.knots_, row.radii_).value();
        if (row.reverse_) {
            law = law.Reversed().value();
        }
        std::cout << row.id_;
        for (unsigned edge = 0; edge < 2; ++edge) {
            unsigned count = 0;
            Require(bool(std::cin >> count) && count && count <= 4096, "frame count");
            Detail::VariableSections sections;
            for (unsigned j = 0; j < count; ++j) {
                Point a, b;
                Require(
                    bool(std::cin >> a.x >> a.y >> a.z >> b.x >> b.y >> b.z) &&
                        sections.Include(a, b),
                    "measured frame");
            }
            const auto section =
                sections.Profile({1., 1., 0.}, {0., -1., 0.}, {-1., 0., 0.}, 90., 1.).value();
            const glm::dvec2 range = edge ? glm::dvec2(.3, 1.) : glm::dvec2(0., .3);
            const auto       band  = Detail::VariableBand(
                law.Profile(),
                section,
                {0., 0., edge ? 6. : 0.},
                {0., 0., edge ? 20. : 6.},
                2.,
                20.,
                true,
                range);
            Require(bool(band), "frame skin");
            std::cout << ' ' << section.Controls().size();
            Grid(band, Sampling::DENSE);
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Tests the independent traced construction without replacing the analytic rail assertions.
 * @param row Stock, pick and orientation.
 * @param law Original law in application order.
 * @param sampling Grid resolution or equal-height midline sampling.
 * @param fit Optional cap policy overriding the input chart.
 */
void Traced(
    const Input&               row,
    const RadiusSpline&        law,
    Sampling                   sampling,
    std::optional<VariableFit> fit) {
    const bool swept = row.kind_ == 'L';
    const bool chain = row.kind_ == 'C' || row.kind_ == 'D';
    Require(swept || chain || row.kind_ == 'B', "trace input");
    const auto stock  = chain   ? SplitBox(row.kind_ == 'C')
                        : swept ? Ledge(row.size_[1])
                                : Box({row.size_[0], row.size_[1], row.size_[2]});
    const auto before = stock.Volume();
    const auto p      = row.Pick();
    Point      start{p[0], p[1], p[2]};
    const auto pick    = start;
    start[row.axis_]   = 0.;
    const auto ordered = row.reverse_ ? law.Reversed().value() : law;
    const auto chart   = fit                         ? *fit
                         : swept || row.kind_ == 'C' ? Detail::VariableFit::NORMALIZED
                                                     : Detail::VariableFit::PHYSICAL;
    const auto out     = [&]() -> Body {
        if (chain) {
            const auto       retained = HeldKernel::Hold(stock).value();
            const std::array picks{pick, Point(0., 0., 3.)};
            const auto       edited =
                HeldKernel::FilletVariableChain(retained, picks, start, ordered, chart);
            Require(
                retained.Native().Volume() == before && retained.Native().Check(),
                "chain mutation");
            return edited ? edited->Native() : Body{};
        }
        const auto hit = NearestEdge(stock, pick);
        Require(hit && hit->distance_ < 1.e-9, "traced pick");
        const std::array selected{static_cast<unsigned>(hit->edge_)};
        return Detail::VariableBlend(stock.Shell(), selected, start, ordered, chart);
    }();
    Require(stock.Volume() == before && stock.Check(), "traced mutation");
    if (!out) {
        std::cout << " refused " << static_cast<unsigned>(out.Status());
        return;
    }
    Closed(out);
    Mesh(out);
    Require(out.Volume() < before, "traced removal");
    const auto counts = out.Counts();
    std::cout << " ok " << counts.vertices_ << ' ' << counts.edges_ << ' ' << counts.faces_ << ' '
              << out.Area() << ' ' << out.Volume();
    for (const auto v : out.Shell().vertices_) {
        std::cout << ' ' << v.x << ' ' << v.y << ' ' << v.z;
    }
    unsigned strips = 0;
    for (const auto& surface : out.Shell().geometry_->surfaces_) {
        if (!surface.ControlNet()) {
            continue;
        }
        ++strips;
        if (sampling == Sampling::MIDLINE) {
            Require(row.kind_ == 'C', "midline requires a split sweep");
            const auto range = surface.ControlNet()->basis_[0].Range();
            VariableTests::Midline(
                [&](double t) { return surface.Point(std::lerp(range.x, range.y, t), .5).value(); },
                strips == 1 ? 0. : 6.,
                strips == 1 ? 6. : 20.);
        } else {
            Grid(surface, sampling);
        }
    }
    Require(strips == (chain ? 2u : 1u), "missing traced band");
}

/**
 * @brief Runs native geometry and numerical comparisons.
 * @param traced Select the separately traced planar construction.
 * @param sampling Grid resolution or equal-height midline sampling.
 * @param fit Optional cap policy overriding the input chart.
 * @return Zero on a complete input stream.
 */
int Compare(
    bool                       traced   = false,
    Sampling                   sampling = Sampling::GRID,
    std::optional<VariableFit> fit      = {}) {
    std::cout << std::setprecision(17);
    Input row;
    while (row.Read()) {
        std::cout << row.id_;
        if (row.kind_ == 'A' || row.kind_ == 'P') {
            Section(row);
        } else {
            const auto law = RadiusSpline::Create(row.degree_, row.knots_, row.radii_).value();
            if (row.kind_ == 'J') {
                Jet(row, law);
            } else if (traced) {
                Traced(row, law, sampling, fit);
            } else {
                Round(row, law);
            }
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Checks the whole law on an unsorted unequal chain against a single unbroken edge.
 * @param stock Original cuboid.
 * @param law Checked law.
 */
void Chain(const HeldBody& stock, const RadiusSpline& law) {
    const auto       split = HeldKernel::Hold(SplitBox(true)).value();
    const std::array picks{Point(0., 0., 13.), Point(0., 0., 3.)};
    for (double z : {0., 20.}) {
        const Point start(0., 0., z);
        const auto  result = HeldKernel::FilletVariableChain(split, picks, start, law);
        Require(bool(result), "split chain");
        const auto& out = result->Native();
        Closed(out);
        const auto direct = HeldKernel::FilletVariable(stock, Point(0., 0., 10.), start, law);
        Require(
            direct && std::abs(direct->Native().Volume() - out.Volume()) < 1.e-7, "chain volume");
        const auto radius   = law.Evaluate(z == 0. ? .3 : .7).value();
        unsigned   contacts = 0;
        for (const auto p : out.Shell().vertices_) {
            if (std::abs(p.z - 6.) < 1.e-10 && std::abs(p.x + p.y - radius) < 1.e-10) {
                ++contacts;
            }
        }
        Require(contacts == 2, "chain arclength");
    }
}

/**
 * @brief Checks mutable law extensions, singular rollback and G1 endpoint clamping.
 */
void CheckVariableLaw() {
    const glm::dvec2 unit{0., 1.};
    const auto       linear =
        RadiusSpline::Create(1, std::array{0., 0., 1., 1.}, std::array{1., 3.}).value();
    Detail::VariableLaw law(linear.Profile());
    const auto          low = law.Evaluate(-.25, unit, unit, false);
    Require(
        low && *low == Point(.5, 2., 0.) && law.Profile().Space().Range().x == -.5,
        "law lower extension");
    const auto high = law.Evaluate(-.25, unit, unit, true);
    Require(
        high && *high == Point(3.5, -2., 0.) &&
            law.Profile().Space().Range() == glm::dvec2(-.5, 1.5),
        "law reversed extension");
    Require(
        !law.Evaluate(.5, {0., -0.}, unit, false) && !linear.Jet(-.25, unit, unit, false) &&
            law.Profile().Space().Range() == glm::dvec2(-.5, 1.5),
        "law invalid interval");
    const auto flat =
        RadiusSpline::Create(1, std::array{0., 0., 1., 1.}, std::array{2., 2.}).value();
    Detail::VariableLaw singular(flat.Profile());
    Require(
        !singular.Evaluate(-.1, unit, unit, false) && singular.Profile().Space().Range() == unit &&
            singular.Evaluate(.5, unit, unit, false).value() == Point(2., 0., 0.),
        "law singular rollback");
    const auto periodic =
        RadiusSpline::Create(1, std::array{0., 0., .25, .75, 1., 1.}, std::array{2., 3., 1., 2.})
            .value();
    Detail::VariableLaw closed(periodic.Profile());
    Require(
        closed.Evaluate(-.25, unit, unit, false).value() == Point(2., 4., 0.) &&
            closed.Profile().Space().Range() == unit,
        "law G1 clamp");
}

/**
 * @brief Exercises repeated G1 extension on both ends of an oblique linear spline.
 */
void CheckSpineExtension() {
    const auto                basis = Basis::Create(1, std::array{0., 0., 2., 10., 10.}).value();
    std::array<glm::dvec4, 3> poles{
        {
         {0., 0., 0., 1.},
         {3., 4., 0., 1.},
         {15., 20., 0., 1.},
         }
    };
    const auto spine = Curve::Create(basis, poles).value();
    const auto low   = Detail::ExtendVariableSpine(spine, -20.);
    const auto high  = Detail::ExtendVariableSpine(spine, 30.);
    Require(
        low && high && low->Controls().size() == 5 && high->Controls().size() == 5,
        "G1 span count");
    Require(
        low->Space().Knots()[2] == -9. && high->Space().Knots()[4] == 19., "G1 intermediate knots");
    Require(
        glm::length(Point(low->Controls().front()) - Point(-30., -40., 0.)) < 1.e-13 &&
            glm::length(Point(high->Controls().back()) - Point(45., 60., 0.)) < 1.e-13,
        "G1 oblique endpoints");
    Require(
        std::ranges::equal(spine.Controls(), poles) && !Detail::ExtendVariableSpine(spine, -0.) &&
            !Detail::ExtendVariableSpine(spine, std::numeric_limits<double>::infinity()),
        "invalid extension or mutated source");

    poles[1]             = poles[0];
    const auto duplicate = Curve::Create(basis, poles).value();
    const auto fallback  = Detail::ExtendVariableSpine(duplicate, -2.);
    Require(
        fallback &&
            glm::length(Point(fallback->Controls().front()) - Point(-15., -20., 0.)) < 1.e-13,
        "G1 duplicate endpoint fallback");
    poles[2] = poles[0];
    Require(
        !Detail::ExtendVariableSpine(Curve::Create(basis, poles).value(), -2.),
        "singular extension");
}

/**
 * @brief Checks the unweighted spine evaluation in case 20 and both endpoint rules.
 */
void CheckSpineSeed() {
    const double end   = 20. / 6.;
    const auto   basis = Basis::Create(1, std::array{0., 0., 1., end, end}).value();
    const std::array<glm::dvec4, 3> poles{
        {
         {0., 0., 0., 1.},
         {0., 0., 6., 1.},
         {0., 0., 20., 1.},
         }
    };
    const auto spine = Curve::Create(basis, poles).value();
    const auto jet   = Detail::VariableSpineJet(spine, 1.0000016666666667);
    Require(jet && (*jet)[0].z == 6.0000099999999996 && (*jet)[2] == Point(0.), "spine rounding");
    const auto mid = Detail::VariableSpineSeed(spine, {2., 0., 3.}, .2);
    Require(
        mid && mid->projected_ == .5 && mid->parameter_ == .5 &&
            mid->bounds_ == glm::dvec2(-end, 2. * end),
        "spine drop");
    const auto low  = Detail::VariableSpineSeed(spine, {0., 0., -3.}, .2);
    const auto high = Detail::VariableSpineSeed(spine, {0., 0., 23.}, .2);
    Require(
        low && low->projected_ == 0. && low->parameter_ == -.5 && high && high->projected_ == end &&
            high->parameter_ == end + .5,
        "spine extrapolation");

    const glm::dvec2 domain{0., 10.};
    const auto       snapped = Detail::RequestVariableSpine(domain, -1.e-13);
    Require(snapped && snapped->parameter_ == 0. && !snapped->extension_, "spine snapping");
    Require(
        Detail::RequestVariableSpine(domain, -.1).value().extension_ == -1. &&
            Detail::RequestVariableSpine(domain, 12.).value().extension_ == 14.,
        "spine extension");
    Require(
        !Detail::VariableSpineSeed(spine, Point(0.), -1.) &&
            !Detail::VariableSpineJet(spine, -1.) && !Detail::RequestVariableSpine({0., -0.}, 0.),
        "invalid spine inputs");
}

/**
 * @brief Checks a reversed plane, oblique normals and chart clipping.
 */
void CheckTrialPlane() {
    const Point                   x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    const Detail::VariableSupport first{2. * z, y, z, x}, second{4. * z, z, x, y};
    const auto                    plane = Detail::VariableRetryPlane(-z, first, second);
    Require(plane && *plane == glm::dvec4(0., 0., -1., 3.), "reversed plane coefficients");
    auto tilted        = second;
    tilted.dv_         = x + y;
    const auto oblique = Detail::VariableRetryPlane(z, first, tilted);
    Require(oblique && oblique->z == 1. / std::sqrt(2.), "plane magnitude");
    tilted.dv_ = tilted.du_;
    Require(
        !Detail::VariableRetryPlane(z, first, tilted) &&
            !Detail::VariableRetryPlane(z, first, first),
        "singular plane");

    const Detail::VariableRail a{
        { 0.,  0.},
        { 1.,  0.},
        {-1., -1.},
        { 1.,  1.}
    };
    const Detail::VariableRail b{
        { 0.,  0.},
        { 0.,  2.},
        {-1., -1.},
        { 1.,  1.}
    };
    const auto reverse = Detail::PredictVariableStep({a, b}, -2.);
    Require(
        reverse && reverse->support_ == 1 && reverse->step_ == -.5 && !reverse->blocked_ &&
            reverse->uv_[1].y == -1.,
        "second chart clips first");
    const auto near = Detail::PredictVariableStep({a, a}, 1. + 5.e-11);
    Require(
        near && !near->support_ && near->uv_[0].x == 1. && near->step_ > 1.,
        "retain parameter and clamp near endpoint");
    auto edge       = a;
    edge.point_.x   = 1.;
    const auto stop = Detail::PredictVariableStep({edge, b}, 1.);
    Require(stop && stop->blocked_ && stop->support_ == 0, "outward boundary");
    Require(a.Correct(-2., {-.5, 0.}) == -.5, "signed correction");
}

/**
 * @brief Checks the clipped and scaled trials, retained Jacobian and invalid input handling.
 */
void CheckBoundedStep() {
    using System = Detail::VariableSystem;
    using Row    = System::Row;
    const Row  lower{}, upper{1., 1., 1., 1., 1.};
    unsigned   calls    = 0;
    const auto evaluate = [&](const Row& point) -> std::optional<System> {
        System system{};
        for (unsigned i = 0; i < 5; ++i) {
            system.jacobian_[i][i] = 1.;
        }
        switch (++calls) {
        case 1:
            Require(point == lower, "initial guess");
            system.residual_ = {-2., -1.};
            break;
        case 2:
            Require(point == Row{1., 1.}, "coordinate clamp");
            system.residual_[1] = .5;
            break;
        case 3:
            Require(point == Row{1., .5}, "scaled clamp");
            system.jacobian_[1][1] = 2.;
            system.residual_[1]    = .25;
            system.converged_      = true;
            break;
        case 4:
            Require(point == Row{1., .25}, "retained Jacobian");
            system.converged_ = true;
            break;
        default: return {};
        }
        return system;
    };
    const auto result = Detail::SolveVariableStep(lower, lower, upper, 1.e-5, evaluate);
    Require(
        result && result->accepted_ && result->parameters_ == Row{1., .25} && calls == 4,
        "bounded station");
    Require(
        !Detail::SolveVariableStep(lower, upper, lower, 1.e-5, evaluate) && calls == 4,
        "inverted bounds");
    const auto bad = [](const Row&) -> std::optional<System> { return {}; };
    Require(!Detail::SolveVariableStep(lower, lower, upper, 1.e-5, bad), "missing jet");
}

/**
 * @brief Checks the span ratio, midpoint, raw input validation and short tail.
 */
void CheckStations() {
    const Point origin(0.), end(1., 0., 0.);
    Require(
        !Detail::VariableThroughStep(0., 1., origin, origin, end) &&
            !Detail::VariableThroughStep(0., 1., origin, end, origin) &&
            !Detail::VariableThroughStep(1., 1., origin, end, end) &&
            !Detail::VariableThroughStep(
                0., 1., origin, end, Point(std::numeric_limits<double>::infinity())),
        "invalid through point");
    Require(
        Detail::VariableThroughStep(3., 5., origin, 4. * end, end) == .5,
        "through point chord ratio");
    Require(
        !Detail::VariableDifference(Point(1.), Point(1.), 1.) &&
            !Detail::VariableDifference(Point(1.), Point(0.), 0.) &&
            !Detail::VariableDifference(Point(1.), Point(0.), -1.) &&
            !Detail::VariableDifference(
                Point(std::numeric_limits<double>::infinity()), Point(0.), 1.),
        "invalid clipped tangent");
    constexpr double threshold = 1. + 1.e-12;
    for (double sign : {-1., 1.}) {
        double step = sign * 3.;
        Require(
            Detail::RetryVariableStep(1., threshold, step) && step == sign * 2., "growth equality");
        Require(
            !Detail::RetryVariableStep(1., std::nextafter(threshold, 2.), step) &&
                step == sign * 2.,
            "growth progress");
        Require(
            Detail::RetryVariableStep(1., std::nullopt, step) && step == sign * (2. / 1.5),
            "failed growth");
    }

    const auto law =
        RadiusSpline::Create(1, std::array{0., 0., 1., 1.}, std::array{1., 1.}).value();
    const auto station = [](double t) {
        return Detail::VariableStation{
            t, { t, 1.},
             {1., 0.}
        };
    };
    const auto refine = [&](std::vector<Detail::VariableStation> values) {
        return Detail::RefineVariableTrace(law.Profile(), 6., 2., 20., {0., .3}, std::move(values));
    };
    const auto split = refine({station(0.), station(1.), station(5.)});
    Require(
        split.size() == 4 && split[2].parameter_ == 3. && split[2].point_ == glm::dvec2(3., 1.),
        "split midpoint");
    const auto trimmed = refine({station(0.), station(1.), station(1.0625)});
    Require(trimmed.size() == 2 && trimmed.back().parameter_ == 1.0625, "short tail");
    Require(
        refine({}).empty() && refine({station(0.)}).empty() &&
            refine({station(0.), station(0.)}).empty() &&
            refine({station(1.), station(0.)}).empty(),
        "station order");
    auto bad     = station(1.);
    bad.tangent_ = glm::dvec2(0.);
    Require(refine({station(0.), bad}).empty(), "station tangent");
    bad           = station(1.);
    bad.opposite_ = std::numeric_limits<double>::infinity();
    Require(refine({station(0.), bad}).empty(), "opposite tangent");
    bad          = station(1.);
    bad.point_.y = std::numeric_limits<double>::quiet_NaN();
    Require(refine({station(0.), bad}).empty(), "station coordinates");
}

/**
 * @brief Checks the fitted extension midpoint on the first support of native sweep 885.
 */
void CheckExtensionMidpoint() {
    const auto law = RadiusSpline::Create(
                         3,
                         std::array{0., 0., 0., 0., .25, .75, 1., 1., 1., 1.},
                         std::array{
                             0.8977696869007861,
                             2.309810751482702,
                             2.597822939709968,
                             1.4949025540783643,
                             2.262321397420423,
                             1.5655313922127838})
                         .value();
    const glm::dmat3 frame{
        {0., 0., 1.},
        {1., 1., 0.},
        {0., 0., 0.}
    };
    const auto trace =
        Detail::VariableTrace(law.Profile(), 6., 2., 20., true, glm::dvec2(0., .3), frame);
    Require(trace.size() == 50, "extension refinement count");
    const auto& point = trace[41];
    Require(
        std::abs(point.parameter_ - 1.8294090129712597) < 1.e-7 &&
            glm::length(point.point_ - glm::dvec2(-2.3619284960520663, -2.1099927818378497)) <
                1.e-7,
        "extension contact midpoint");

    // A clipped trial at the upper chart limit must snap to the through point
    // without shrinking the step used on the next outward attempt.
    auto upper = frame;
    upper[2].z = 6.;
    const auto second =
        Detail::VariableTrace(law.Profile(), 14., 2., 20., true, glm::dvec2(.3, 1.), upper);
    const auto cap = std::ranges::find_if(second, [](const auto& p) { return p.point_.x == 14.; });
    Require(
        cap != second.end() && std::abs(cap->parameter_ - 14.14077970286454) < 1.e-7,
        "clipped through point parameter");
    const auto stepped = std::ranges::any_of(second, [](const auto& p) {
        return std::abs(p.parameter_ - (14.14077970286454 + 1.751575561523437)) < 1.e-7 &&
               glm::length(p.point_ - glm::dvec2(15.36218505227328, .7610816899277255)) < 1.e-7;
    });
    Require(stepped, "upper extension step");
    Require(
        !second.empty() && std::abs(second.back().parameter_ - 32.240364602450356) < 1.e-7 &&
            glm::length(second.back().point_ - glm::dvec2(20.98133836155441, -10.)) < 1.e-7,
        "transverse boundary contact");

    // Last two incoming transverse Bezier coordinates observed in FlushCurve.
    Require(second.size() == 63, "terminal rail station count");
    const auto incoming =
        second.back().RailControl(second[61].parameter_ - second.back().parameter_);
    Require(
        std::abs(incoming.y + 9.9999257076711157) < 1.e-10 &&
            std::abs(incoming.z + 9.9999009434762822) < 1.e-10,
        "independent terminal rail handles");

    // Holdout sweep 856 grows through a shorter axial candidate before snapping.
    const auto retry = RadiusSpline::Create(
                           3,
                           std::array{0., 0., 0., 0., .25, .75, 1., 1., 1., 1.},
                           std::array{
                               1.6553356170825608,
                               1.0171973160026184,
                               2.9316335819261483,
                               .8387757094641104,
                               2.9696844656289123,
                               2.544747132311733})
                           .value();
    const auto extended =
        Detail::VariableTrace(retry.Profile(), 14., 2., 20., true, glm::dvec2(.3, 1.), upper);
    const auto hit =
        std::ranges::find_if(extended, [](const auto& p) { return p.point_.x == 14.; });
    Require(
        hit != extended.end() && std::abs(hit->parameter_ - 14.06107914333737) < 1.e-7,
        "adjusted trial through point");
}

/**
 * @brief Preserves the best extrapolated contact when the native corrector stops at 30 steps.
 */
void CheckExtendedTrace() {
    // Reversed cubic from the second sweep series, case 967.
    const auto law = RadiusSpline::Create(
                         3,
                         std::array{0., 0., 0., 0., .375, .5, .625, 1., 1., 1., 1.},
                         std::array{
                             2.8179719091289197,
                             2.382831658046838,
                             3.1782716318874566,
                             0.8788854891894214,
                             1.7903648856211114,
                             1.4491156220418493,
                             2.0545166550658482})
                         .value();
    const glm::dmat3 frame{
        {0., 0., 1.},
        {1., 1., 0.},
        {0., 0., 6.}
    };
    const auto trace =
        Detail::VariableTrace(law.Profile(), 14., 2., 20., true, glm::dvec2(.3, 1.), frame);
    const auto found = std::ranges::any_of(trace, [](const auto& p) {
        return std::abs(p.parameter_ - 24.005833591097353) < 2.e-9 &&
               std::abs(p.point_.x + 6. - 26.70620759170308) < 2.e-9;
    });
    Require(found, "extended contact before clipping");
}

/**
 * @brief Checks clipped contacts and physical stations from SMLib sweep 912.
 */
void CheckClippedTrace() {
    // Original clamped radius law and the first six units of its split spine.
    const auto law = RadiusSpline::Create(
                         3,
                         std::array{0., 0., 0., 0., .375, .5, .625, 1., 1., 1., 1.},
                         std::array{
                             1.0734344946289784,
                             1.3100933368255054,
                             2.6194836105388246,
                             3.1720184754541245,
                             1.2444342300487958,
                             1.7416616935615705,
                             1.425619890207264})
                         .value();
    const glm::dmat3 frame{
        {0., 0., 1.},
        {1., 1., 0.},
        {0., 0., 0.}
    };
    const auto trace =
        Detail::VariableTrace(law.Profile(), 6., 2., 20., true, glm::dvec2(0., .3), frame);
    Require(!trace.empty(), "clipped trace");

    // This accepted point is slightly off the law. Projecting it back erases a step.
    const auto found = std::ranges::any_of(trace, [](const auto& p) {
        return std::abs(p.parameter_ - 9.424645384115138e-7) < 1.e-10 &&
               std::abs(p.point_.x + 2.9999900799332524) < 1.e-10 &&
               std::abs(p.point_.y - 1.2261552778281999) < 1.e-10;
    });
    Require(found, "lost clipped contact");

    // Require every physical position in order, including the two inserted stations.
    const std::array expected{
        glm::dvec2(0., 1.0734344946289782),
        glm::dvec2(1.539011757923383, 1.3026257624281086),
        glm::dvec2(3.038514335663819, 1.6460920518733422),
        glm::dvec2(6., 2.4411158291762476)};
    std::size_t index = 0;
    for (const auto& p : trace) {
        if (p.point_.x >= 0. && p.point_.x <= 6.) {
            Require(
                index < expected.size() && glm::length(p.point_ - expected[index]) <= 1.e-7,
                "physical trace station");
            ++index;
        }
    }
    Require(index == expected.size(), "physical trace count");
    Require(
        Detail::VariableTrace(law.Profile(), 6., 2., 20., true, glm::dvec2(.3, 0.), frame).empty(),
        "reversed trace interval");
}

/**
 * @brief Checks projected chain mass against the pinned editor and guards the open UV case.
 * @param split Retained stock with the support split at height six.
 */
void CheckProjected(const HeldBody& split) {
    const std::array picks{Point(0., 0., 10.), Point(0., 0., 3.)};
    const std::array knots{0., 0., 0., 0., .25, .75, 1., 1., 1., 1.};
    const auto       volume = split.Native().Volume();
    const auto       check  = [&](std::array<double, 6> radii,
                           double                area,
                           double                mass,
                           bool                  allowRefusal) {
        for (auto fit :
             {VariableFit::PROJECTED_CAPS,
              VariableFit::BIDIRECTIONAL_CAPS,
              VariableFit::CONTACT_SECTIONS}) {
            const auto law = RadiusSpline::Create(3, knots, radii).value();
            const auto result = HeldKernel::FilletVariableChain(split, picks, Point(0.), law, fit);
            Require(
                split.Native().Volume() == volume && split.Native().Check(CheckLevel::ALL),
                "projected stock mutation");
            if (!result && allowRefusal && fit == VariableFit::PROJECTED_CAPS) {
                continue;
            }
            Require(bool(result), "projected chain refused");
            const auto& body = result->Native();
            Closed(body);
            Mesh(body);
            Require(
                std::abs(body.Area() - area) <= 1.e-7 && std::abs(body.Volume() - mass) <= 1.e-7,
                "projected chain mass");
        }
    };
    /*
     * The accumulated step at the internal split changes the lower trim
     * on main 1005 and holdout 877. Both formerly failed the UV loop check.
     */
    const auto checkThrough = [&](const RadiusSpline& law, double area, double mass) {
        const auto result = HeldKernel::FilletVariableChain(
            split, picks, Point(0.), law, VariableFit::CONTACT_SECTIONS);
        Require(bool(result), "internal through point refused");
        const auto& body = result->Native();
        Closed(body);
        Mesh(body);
        Require(
            std::abs(body.Area() - area) <= 1.e-7 && std::abs(body.Volume() - mass) <= 1.e-7,
            "internal through point mass");
        Require(
            split.Native().Volume() == volume && split.Native().Check(CheckLevel::ALL),
            "through point stock mutation");
    };
    checkThrough(
        RadiusSpline::Create(
            3,
            std::array{0., 0., 0., 0., .375, .5, .625, 1., 1., 1., 1.},
            std::array{
                3.181459575826727,
                0.9575966639944976,
                1.2829953156962006,
                3.044869278430733,
                2.0494173591169456,
                1.2279759189754946,
                1.1650037579338104})
            .value(),
        2380.9490360182781,
        7982.2853327533276);
    checkThrough(
        RadiusSpline::Create(
            3,
            knots,
            std::array{
                2.6583228299071315,
                2.090632587282249,
                1.5557280776157707,
                3.096246169123946,
                1.3800346162596164,
                1.0616285467090552})
            .value(),
        2380.7207171038108,
        7981.5305198129417);

    // Independent interior points from the two previously failing dense grids.
    const auto checkGrid =
        [&](const RadiusSpline& law, unsigned band, unsigned row, Point expected) {
            const auto result = HeldKernel::FilletVariableChain(
                split, picks, Point(0.), law, VariableFit::CONTACT_SECTIONS);
            Require(bool(result), "projected grid refused");
            const auto& body = result->Native();
            Closed(body);
            Mesh(body);
            const auto& surface = body.Shell().geometry_->surfaces_.at(band);
            const auto* net     = surface.ControlNet();
            Require(net != nullptr, "missing grid support");
            const auto range  = net->basis_[0].Range();
            const auto sample = surface.Point(std::lerp(range.x, range.y, double(row) / 128.), .5);
            Require(sample && glm::length(*sample - expected) <= 1.e-9, "projected grid position");
            Require(
                split.Native().Volume() == volume && split.Native().Check(CheckLevel::ALL),
                "grid stock mutation");
        };
    // 194 reaches the upper chart within the normalized clipping tolerance.
    checkGrid(
        RadiusSpline::Create(
            2,
            std::array{0., 0., 0., 1., 1., 1.},
            std::array{1.7368014230098057, 1.817563955608522, 2.912031896079835})
            .value(),
        1,
        27,
        {0.5884914738760403, 0.5884914738720453, 8.960750084107392});
    // 377 crosses the split before reaching the limit of the original spine.
    checkGrid(
        RadiusSpline::Create(
            3,
            std::array{0., 0., 0., 0., 1., 1., 1., 1.},
            std::array{2.53906250245175, 0.9023581537109736, 3.239939846867603, 1.0828030331540586})
            .value(),
        0,
        101,
        {0.564254608766059, 0.5642546087660351, 4.720565134486613});
    // Sweep 600 reaches both extension limits on a nearly constant cubic.
    const auto flat =
        RadiusSpline::Create(
            3,
            std::array{0., 0., 0., 0., 1., 1., 1., 1.},
            std::array{
                1.8666362865657533, 1.8666367299473892, 1.8666282774786445, 1.866625275856684})
            .value();
    const auto clipped = HeldKernel::FilletVariableChain(
        split, picks, Point(0.), flat, VariableFit::CONTACT_SECTIONS);
    Require(bool(clipped), "extension limit refused");
    Closed(clipped->Native());
    Mesh(clipped->Native());
    Require(
        std::abs(clipped->Native().Area() - 2382.4628659166378) <= 1.e-7 &&
            std::abs(clipped->Native().Volume() - 7985.0155057986958) <= 1.e-7 &&
            split.Native().Volume() == volume && split.Native().Check(CheckLevel::ALL),
        "extension limit mass or stock mutation");
    // Sweep 559 accepts the initial offset sample at the upper cap.
    const auto shallow =
        RadiusSpline::Create(
            3,
            std::array{0., 0., 0., 0., 1., 1., 1., 1.},
            std::array{
                1.7805210940988445, 1.7805259475444173, 1.780526507035117, 1.7805270950465122})
            .value();
    const auto upper = HeldKernel::FilletVariableChain(
        split, picks, Point(0.), shallow, VariableFit::CONTACT_SECTIONS);
    Require(bool(upper), "upper offset refused");
    Closed(upper->Native());
    Mesh(upper->Native());
    Require(
        std::abs(upper->Native().Area() - 2383.3377709431593) <= 1.e-7 &&
            std::abs(upper->Native().Volume() - 7986.3660164250059) <= 1.e-7 &&
            split.Native().Volume() == volume && split.Native().Check(CheckLevel::ALL),
        "initial offset mass or stock mutation");
    // Both supports of sweep 151 require six poles.
    const auto quadratic =
        RadiusSpline::Create(
            2,
            std::array{0., 0., 0., 1., 1., 1.},
            std::array{0.9756280810263767, 1.995139458564959, 2.1220951139580246})
            .value();
    const auto widened = HeldKernel::FilletVariableChain(
        split, picks, Point(0.), quadratic, VariableFit::CONTACT_SECTIONS);
    Require(bool(widened), "measured section refused");
    Closed(widened->Native());
    Mesh(widened->Native());
    Require(
        std::abs(widened->Native().Area() - 2384.2628466427313) <= 1.e-7 &&
            std::abs(widened->Native().Volume() - 7987.1381569897731) <= 1.e-7,
        "measured section mass");
    Detail::VariableStation station;
    station.point_.y = 2.;
    station.contact_ = {2. + 1.e-8, 2.};
    Require(Width(std::span(&station, 1)) == 6, "wide contact");
    station.contact_.x = std::numeric_limits<double>::quiet_NaN();
    Require(!Width(std::span(&station, 1)), "nonfinite contact");
    // 885
    check(
        {0.8977696869007861,
         2.309810751482702,
         2.597822939709968,
         1.4949025540783643,
         2.262321397420423,
         1.5655313922127838},
        2381.967697541723,
        7982.019699233237,
        false);
    // 856
    check(
        {1.6553356170825608,
         1.0171973160026184,
         2.9316335819261483,
         0.8387757094641104,
         2.9696844656289123,
         2.544747132311733},
        2381.5555871804827,
        7983.567378680795,
        false);
    // 891, with the input law put in tracing order.
    check(
        {0.9712873491245931,
         2.4022602281415786,
         1.1041945150667845,
         2.385858127379766,
         3.1915004908134663,
         2.9501319126632586},
        2379.4251364959755,
        7978.728393715469,
        false);
    // 888
    check(
        {0.9985091589441915,
         2.659060365632591,
         3.0770342366122527,
         0.965177210364629,
         2.548702482799384,
         1.821190906533086},
        2380.6941729184273,
        7979.442395332705,
        true);
}

/**
 * @brief Exercises all dimensions, reversal, single-ended collapse, bad input and cancellation.
 */
void Smoke() {
    CheckVariableLaw();
    CheckSpineExtension();
    CheckSpineSeed();
    CheckTrialPlane();
    CheckBoundedStep();
    CheckStations();
    CheckClippedTrace();
    CheckExtendedTrace();
    CheckExtensionMidpoint();
    Detail::VariableSections frames;
    const Point              x(1., 0., 0.), y(0., 1., 0.);
    const auto               profile = [&] { return frames.Profile(Point(0.), x, y, 90., 1.); };
    Require(
        !profile() && !frames.Include(x, x) && !frames.Include(x, -x) &&
            !frames.Include(Point(0.), y) &&
            !frames.Include(x, Point(std::numeric_limits<double>::infinity())),
        "singular frames");
    Require(
        !frames.Contact(Point(0.), x, -x) && !frames.Contact(Point(0.), Point(0.), y) &&
            !frames.Contact(Point(0.), x, Point(std::numeric_limits<double>::quiet_NaN())),
        "invalid frame fit");
    Require(frames.Contact(Point(0.), x, y).value().Controls().size() == 5, "isolated frame");
    Require(
        frames.Include(x, y) && frames.Include(x, y - 1.e-12 * x) &&
            profile().value().Controls().size() == 5,
        "snapped quadrant");
    Require(
        frames.Include(2. * x, 3. * y - 1.e-9 * x) && frames.Include(x, y) &&
            !frames.Include(x, x) && profile().value().Controls().size() == 6,
        "shared section count");
    Require(frames.Contact(Point(0.), x, y).value().Controls().size() == 6, "compatible frame");

    const auto       body = HeldKernel::Hold(Box({20., 20., 20.})).value();
    const std::array stations{glm::dvec2(0., 1.), glm::dvec2(1., 3.)};
    const auto       linear = RadiusSpline::Through(stations).value();
    const auto       cubic =
        RadiusSpline::Create(
            3, std::array{0., 0., 0., 0., 1., 1., 1., 1.}, std::array{1., 4., 2., 3.})
            .value();
    const auto taper =
        RadiusSpline::Create(1, std::array{0., 0., 1., 1.}, std::array{0., 3.}).value();
    const Point start(0.), pick(0., 0., 10.);
    for (const auto* law : {&linear, &cubic, &taper}) {
        const auto result = HeldKernel::FilletVariable(body, pick, start, *law);
        Require(bool(result), "missing single-edge round");
        Closed(result->Native());
        Require(result->Native().Counts().vertices_ == (law == &taper ? 9u : 10u), "end collapse");
    }
    Chain(body, linear);
    Chain(body, cubic);
    const auto split = HeldKernel::Hold(SplitBox(true)).value();
    CheckProjected(split);
    const double     original = split.Native().Volume();
    const std::array picks{Point(0., 0., 13.), Point(0., 0., 3.), Point(0., 0., 13.)};
    const auto       triple = HeldKernel::Hold(SplitBox(true, true)).value();
    const std::array segments{Point(0., 0., 17.), Point(0., 0., 3.), Point(0., 0., 9.)};
    const auto       checkJoin = [](const Body& candidate, double height, double radius) {
        unsigned ends = 0;
        for (auto v : candidate.Shell().vertices_) {
            ends += std::abs(v.z - height) < 1.e-10 &&
                    ((std::abs(v.x) < 1.e-10 && std::abs(v.y - radius) < 1.e-10) ||
                     (std::abs(v.y) < 1.e-10 && std::abs(v.x - radius) < 1.e-10));
        }
        Require(ends == 2, "chain contact vertices");
    };
    for (const auto mode :
         {VariableFit::PHYSICAL,
          VariableFit::NORMALIZED,
          VariableFit::TRACED_CAPS,
          VariableFit::PROJECTED_CAPS,
          VariableFit::BIDIRECTIONAL_CAPS,
          VariableFit::CONTACT_SECTIONS}) {
        for (double z : {0., 20.}) {
            const auto round =
                HeldKernel::FilletVariableChain(split, picks, {0., 0., z}, linear, mode);
            Require(bool(round), "oriented chain");
            Closed(round->Native());
            Mesh(round->Native());
            checkJoin(round->Native(), 6., linear.Evaluate(z == 0. ? .3 : .7).value());
            for (const auto* law : {&linear, &cubic, &taper}) {
                const auto three =
                    HeldKernel::FilletVariableChain(triple, segments, {0., 0., z}, *law, mode);
                Require(bool(three), "internal segment");
                Closed(three->Native());
                Mesh(three->Native());
                for (double h : {6., 13.}) {
                    const auto radius = law->Evaluate(std::abs(h - z) / 20.).value();
                    checkJoin(three->Native(), h, radius);
                }
            }
        }
    }
    Require(
        !HeldKernel::FilletVariableChain(split, picks, start, linear, static_cast<VariableFit>(99)),
        "invalid chart");
    const auto tooLarge =
        RadiusSpline::Create(1, std::array{0., 0., 1., 1.}, std::array{21., 1.}).value();
    Require(!HeldKernel::FilletVariable(body, pick, start, tooLarge), "oversized");
    Require(
        !HeldKernel::FilletVariableChain(split, picks, start, tooLarge, VariableFit::NORMALIZED) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, tooLarge, VariableFit::TRACED_CAPS) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, tooLarge, VariableFit::PROJECTED_CAPS) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, tooLarge, VariableFit::BIDIRECTIONAL_CAPS) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, tooLarge, VariableFit::CONTACT_SECTIONS) &&
            split.Native().Volume() == original && split.Native().Check(),
        "chain atomic rejection");
    Require(!HeldKernel::FilletVariable(body, Point(500.), start, linear), "far pick");
    Require(!HeldKernel::FilletVariableChain(body, {}, start, linear), "empty chain");
    Require(
        !HeldKernel::FilletVariableChain(
            body, std::array{pick, Point(20., 20., 10.)}, start, linear),
        "disconnected chain");
    Require(
        !HeldKernel::FilletVariableChain(body, std::array{pick, Point(10., 0., 0.)}, start, linear),
        "nontangent chain");
    Require(
        !RadiusSpline::Create(1, std::array{0., 0., 1., 1.}, std::array{0., 0.}), "double pole");
    Require(
        !RadiusSpline::Create(1, std::array{0., 0., .5, 1., 1.}, std::array{1., 0., 2.}), "pinch");
    Require(
        !RadiusSpline::Create(1, std::array{0., .1, 1., 1.}, std::array{1., 2.}),
        "unclamped start");
    Require(
        !linear.Insert(0.) && !linear.Remove(0) && !linear.Jet(-1.) && !linear.Jet(.5, {1., 1.}),
        "invalid map");
    Require(!linear.Evaluate(std::numeric_limits<double>::quiet_NaN()), "nan");
    Stop      stop;
    WorkScope scope(stop);
    stop.Request();
    Require(!HeldKernel::FilletVariable(body, pick, start, linear), "cancelled");
    Require(
        !HeldKernel::FilletVariableChain(split, picks, start, linear, VariableFit::NORMALIZED) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, linear, VariableFit::TRACED_CAPS) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, linear, VariableFit::PROJECTED_CAPS) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, linear, VariableFit::BIDIRECTIONAL_CAPS) &&
            !HeldKernel::FilletVariableChain(
                split, picks, start, linear, VariableFit::CONTACT_SECTIONS) &&
            split.Native().Volume() == original,
        "chain cancellation");
    Require(body.Native().Volume() == 8000. && body.Native().Counts().vertices_ == 8, "rollback");
}

}

/**
 * @brief Runs the smoke suite or explicit independent comparison modes.
 * @param argc Number of arguments.
 * @param argv Optional comparison, frame replay, sampling or editor mode.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--through-step") {
        Point  start, predicted, through;
        double previous, trial;
        while (std::cin >> previous) {
            Require(
                bool(
                    std::cin >> trial >> start.x >> start.y >> start.z >> predicted.x >>
                    predicted.y >> predicted.z >> through.x >> through.y >> through.z),
                "incomplete through point");
            const auto step =
                Detail::VariableThroughStep(previous, trial, start, predicted, through);
            Require(step.has_value(), "invalid through step");
            Bits(*step);
            Bits(previous + *step);
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--difference") {
        Point  forward, backward;
        double step;
        while (std::cin >> step) {
            Require(
                bool(
                    std::cin >> forward.x >> forward.y >> forward.z >> backward.x >> backward.y >>
                    backward.z),
                "incomplete boundary samples");
            const auto tangent = Detail::VariableDifference(forward, backward, step);
            Require(tangent.has_value(), "invalid boundary difference");
            Bits(tangent->x);
            Bits(tangent->y);
            Bits(tangent->z);
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--end-widths") {
        return Rails(true, true);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--solved-widths") {
        return Rails(true);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--widths") {
        std::size_t                          count;
        std::vector<Detail::VariableStation> trace;
        while (std::cin >> count) {
            Require(count > 0 && count <= 15000, "section count");
            trace.resize(count);
            for (auto& p : trace) {
                Require(bool(std::cin >> p.point_.y >> p.contact_.x >> p.contact_.y), "frame");
            }
            std::cout << Width(trace) << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--growth") {
        double step, previous, raw;
        bool   found;
        while (std::cin >> step) {
            Require(bool(std::cin >> previous >> found >> raw), "incomplete growth input");
            step *= 1.5;
            const auto candidate = found ? std::optional{raw} : std::nullopt;
            std::cout << Detail::RetryVariableStep(previous, candidate, step);
            Bits(step);
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--reverse-parameters") {
        std::size_t count = 0;
        while (std::cin >> count) {
            Require(count <= 5000, "trace size");
            std::vector<Detail::VariableStation> stations(count);
            for (std::size_t i = 0; i < count; ++i) {
                stations[i].point_.x = double(i);
                Require(bool(std::cin >> stations[i].parameter_), "missing parameter");
            }
            Detail::ReverseVariableTrace(stations);
            std::cout << count;
            for (std::size_t i = 0; i < count; ++i) {
                Require(stations[i].point_.x == double(count - 1 - i), "trace order");
                Bits(stations[i].parameter_);
            }
            std::cout << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--sections") {
        return Compare(true, Sampling::DENSE, VariableFit::CONTACT_SECTIONS);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--bidirectional") {
        return Compare(true, Sampling::DENSE, VariableFit::BIDIRECTIONAL_CAPS);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--contacts") {
        return Contacts();
    }
    if (argc == 2 && std::string_view(argv[1]) == "--rails") {
        return Rails();
    }
    if (argc == 2 && std::string_view(argv[1]) == "--stations") {
        return Stations();
    }
    if (argc == 2 && std::string_view(argv[1]) == "--frames") {
        return Frames();
    }
    if (argc == 2 && std::string_view(argv[1]) == "--editor") {
        Editor();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--projected") {
        return Compare(true, Sampling::DENSE, VariableFit::PROJECTED_CAPS);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--caps") {
        return Compare(true, Sampling::DENSE, VariableFit::TRACED_CAPS);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--dense") {
        return Compare(true, Sampling::DENSE);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--midline") {
        return Compare(true, Sampling::MIDLINE);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--traced") {
        return Compare(true);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        return Compare();
    }
    if (argc != 1) {
        return 1;
    }
    Smoke();
    std::cout << "variable fillet smoke passed\n";
}
