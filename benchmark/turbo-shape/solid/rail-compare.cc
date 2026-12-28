/**
 * @file rail-compare.cc
 * @brief Rebuilds linear cross sections from contact jets without reading any expected poles.
 */

#include <solid/blend/linear-blend.h>
#include <solid/blend/rim-face.h>
#include <solid/blend/rim-properties.h>
#include <solid/blend/rim-trace.h>
#include <solid/held/held-kernel.h>
#include <solid/historical/body-history.h>
#include <solid/io/geometry.h>
#include <solid/query/face-integrals.h>
#include <solid/topo/body.h>
#include <solid/topo/periodic-turn.h>
#include <solid/topo/trim-geometry.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Keeps numerical and rejection checks active in optimized builds.
 * @param condition Result of one invariant.
 * @param reason Failure label.
 * @throws std::runtime_error When the assertion fails.
 */
void Require(bool condition, const char* reason) {
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Checks a known cubic at nonuniform stations without any external data.
 * @throws std::runtime_error On geometry, parameter or validation errors.
 */
void Check() {
    const auto     plane = Surface::Plane();
    constexpr auto nan   = std::numeric_limits<double>::quiet_NaN();
    Require(
        !RailContact::On({}, {}, {}) && !RailContact::On(plane, {nan, 0.}, {}) &&
            !RailContact::On(plane, {}, {0., nan}),
        "contact validation");
    std::array<RailStation, 4> rows{};
    constexpr std::array       times{-1., -.875, .25, 2.};
    for (std::size_t i = 0; i < times.size(); ++i) {
        const double t     = times[i];
        rows[i].parameter_ = t;
        for (int s = 0; s < 2; ++s) {
            rows[i].sides_[s] =
                RailContact::On(plane, {t, t * t * t + s}, {1., 3. * t * t}).value();
        }
    }
    const auto sheet = LinearBlendSurface(rows);
    Require(sheet && sheet.ControlNet()->basis_[0].Count() == 10, "cubic net");
    for (int i = 0; i <= 96; ++i) {
        const double u = -1. + i / 32.;
        for (int j = 0; j <= 8; ++j) {
            const double v   = j / 8.;
            const auto   jet = sheet.Jet(u, v, 1).value();
            Require(
                glm::distance(jet.point_, glm::dvec3(u, u * u * u + v, 0.)) < 1.e-12 &&
                    glm::distance(jet.du_, glm::dvec3(1., 3. * u * u, 0.)) < 1.e-12 &&
                    glm::distance(jet.dv_, glm::dvec3(0., 1., 0.)) < 1.e-12,
                "cubic interpolation");
        }
    }
    Require(!LinearBlendSurface({}) && !LinearBlendSurface(std::span(rows).first(1)), "too short");
    for (const double t : {nan, -1., -2., 3.}) {
        auto bad          = rows;
        bad[1].parameter_ = t;
        Require(!LinearBlendSurface(bad), "trace order");
    }
    auto bad         = rows;
    bad[2].sides_[1] = bad[2].sides_[0];
    Require(!LinearBlendSurface(bad), "collapsed section");
    bad                          = rows;
    bad[3].sides_[0].velocity_.x = nan;
    Require(!LinearBlendSurface(bad), "nonfinite tangent");
    bad                    = rows;
    bad[0].sides_[1].du_.z = nan;
    Require(!LinearBlendSurface(bad), "nonfinite support");
    Require(sheet.Point(2., 1.) == glm::dvec3(2., 9., 0.), "stable surface");
}

/**
 * @brief Checks the seam and orientation of both rails, including every cubic handle.
 * @param face Untrimmed chamfer on the default cylinder.
 * @param r Stock radius.
 * @param h Cylinder height.
 * @param d Equal setback.
 * @param upper True when cutting the upper end.
 * @return Number of cubic spans.
 */
std::size_t Inspect(const Surface& face, double r, double h, double d, bool upper) {
    Require(face && face.ControlNet(), "rim rejected");
    const auto& net = *face.ControlNet();
    const auto  n   = net.basis_[0].Count();
    Require(
        net.basis_[0].Degree() == 3 && (n - 1) % 3 == 0 && net.basis_[1].Degree() == 1 &&
            net.basis_[1].Count() == 2 && net.controls_.size() == n * 2,
        "rim net size");
    for (unsigned k = 0; k < 2; ++k) {
        const auto   row    = std::span(net.controls_).subspan(k * n, n);
        const bool   wall   = k == unsigned(!upper);
        const double level  = wall ? (upper ? h - d : d) : (upper ? h : 0.);
        const double radius = wall ? r : r - d;
        Require(
            row.front() == row.back() && row.front().x == radius && row.front().y == 0.,
            "rim seam");
        for (std::size_t i = 0; i < n; ++i) {
            const auto& p = row[i];
            Require(p.z == level && p.w == 1., "rim level");
            if (i % 3 == 0) {
                Require(std::abs(std::hypot(p.x, p.y) - radius) < 1.e-11 * r, "rim contact");
            }
            if (i) {
                const auto& a = row[i - 1];
                Require(a.x * p.y - a.y * p.x > 0., "backward rim");
            }
        }
    }
    return (n - 1) / 3;
}

/**
 * @brief Checks both lifts at every join and at the five interior trace probes per span.
 * @param trace Independent chamfer and its two native support trims.
 * @param write Emit unmodified knots, controls and measured discrepancies for comparison.
 * @return Largest wall and cap lift distances in model units.
 */
glm::dvec2 CheckTrims(const RimTrace& trace, bool write) {
    glm::dvec2 gaps{};
    for (bool wall : {true, false}) {
        const auto&  uv      = wall ? trace.wall_uv_ : trace.cap_uv_;
        const auto&  support = wall ? trace.wall_ : trace.cap_;
        const double v       = wall == trace.upper_ ? 0. : 1.;
        const auto   edge    = trace.sheet_.IsoCurveChecked(1, v).value();
        Require(uv.Space() == edge.Space() && uv.Space().Degree() == 3, "trim basis");
        const auto poles = uv.Controls();
        if (wall) {
            const auto range = support.Domain().range_[0].value();
            Require(poles.front().x == range.x && poles.back().x == range.y, "unwrapped seam");
        } else {
            Require(poles.front() == poles.back(), "cap seam");
        }
        const auto knots = uv.Space().Knots();
        double     peak  = 0.;
        for (std::size_t i = 3; i < poles.size(); i += 3) {
            for (double f : {0., .5, .17, .83, .33, .67, 1.}) {
                const double t     = std::lerp(knots[i], knots[i + 1], f);
                const auto   p     = uv.Point(t).value();
                const auto   q     = support.Point(p.x, p.y).value();
                const auto   delta = glm::distance(q, edge.Point(t).value());
                Require(std::isfinite(delta) && p.z == 0., "trim evaluation");
                if (!wall || f == 0. || f == 1.) {
                    Require(delta < 1.e-10, "trim endpoint or cap lift");
                }
                peak = std::max(peak, delta);
            }
        }
        gaps[wall ? 0 : 1] = peak;
        if (write) {
            std::cout << (wall ? "wall " : "cap ") << peak;
            for (const auto* curve : {&edge, &uv}) {
                std::cout << ' ' << curve->Space().Count();
                for (const auto knot : curve->Space().Knots()) {
                    std::cout << ' ' << knot;
                }
                for (const auto& p : curve->Controls()) {
                    std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
                }
            }
            std::cout << ' ';
        }
    }
    if (write) {
        std::cout << '\n';
    }
    return gaps;
}

/**
 * @brief Checks both placements, an inclined frame and malformed inputs.
 */
void CheckRims() {
    const PlaneForm frame{
        {1., 2., 3.},
        {0., 1., 0.},
        {0., 0., 1.}
    };
    const double nan = std::numeric_limits<double>::quiet_NaN();
    Require(
        !TraceChamferRim(4., 4., nan, true) && !TraceChamferRim(3., 2., 2., false) &&
            !ChamferRimSurface(0., 4., .5, true) && !ChamferRimSurface(3., 4., 3., true) &&
            !ChamferRimSurface(4., 3., 3., true) && !ChamferRimSurface(4., 4., nan, true) &&
            !ChamferRimSurface(
                4.,
                4.,
                1.,
                true,
                {
                    {},
                    {1., 0., 0.},
                    {1., 0., 0.}
    }),
        "rim parameter checks");
    for (bool upper : {false, true}) {
        const auto a = ChamferRimSurface(5., 7., 1., upper);
        const auto b = ChamferRimSurface(5., 7., 1., upper, frame);
        Inspect(a, 5., 7., 1., upper);
        const auto trace = TraceChamferRim(5., 7., 1., upper, frame).value();
        Require(trace.sheet_.ControlNet()->controls_ == b.ControlNet()->controls_, "trim sheet");
        CheckTrims(trace, false);
        const auto cylinder = Cylinder(5., 7., frame);
        const auto tube     = Tube(5., 3., 7., frame);
        for (const auto& stock : {cylinder, tube}) {
            unsigned selected = 0;
            for (std::size_t edge = 0; edge < stock.Counts().edges_; ++edge) {
                const auto pair  = stock.EdgeFaces(edge).value();
                const auto cap   = std::min(pair.x, pair.y);
                const auto wall  = std::max(pair.x, pair.y);
                const auto patch = ChamferRimSurface(stock, edge, 1.);
                if (cap > 1 || wall > 3) {
                    Require(!patch, "unavailable edge");
                } else if (cap == unsigned(upper)) {
                    Require(
                        patch && patch.ControlNet()->controls_ == b.ControlNet()->controls_,
                        "picked surface");
                    ++selected;
                }
            }
            Require(
                selected == 2 && stock.Check() &&
                    !ChamferRimSurface(stock, stock.Counts().edges_, 1.),
                "unchanged stock");
        }
        Require(
            !ChamferRimSurface(tube, 0, 2.) && !ChamferRimSurface(Frustum(3., 5., 7.), 0, 1.) &&
                !ChamferRimSurface(Body{}, 0, 1.),
            "invalid rim stock");
        Require(b && a.Domain().range_ == b.Domain().range_, "rim placement");
        const auto end = a.Domain().range_[0]->y;
        for (int i = 0; i <= 128; ++i) {
            for (const auto v : {0., .5, 1.}) {
                const double u      = end * (i / 128.);
                const auto   p      = a.Jet(u, v, 1).value();
                const auto   q      = b.Point(u, v).value();
                const auto   normal = p.Normal().value();
                Require(
                    glm::distance(
                        q, frame.origin_ + glm::dvec3(p.point_.z, p.point_.x, p.point_.y)) <
                            1.e-11 &&
                        normal.x * p.point_.x + normal.y * p.point_.y > 0. &&
                        (upper ? normal.z > 0. : normal.z < 0.),
                    "rim normals and placement");
            }
        }
    }
}

/**
 * @brief Runs a seeded sweep with validation outside the timed constructor.
 * @param trims Also build the two supports and check all trim spans.
 */
void Stress(bool trims) {
    glm::dvec2 gaps{};
    using Clock = std::chrono::steady_clock;
    std::mt19937_64 rng(739031);
    auto            unit = [&]() { return double(rng() >> 11) * 0x1p-53; };
    Clock::duration elapsed{};
    std::size_t     spans = 0;
    for (unsigned i = 0; i < 100000; ++i) {
        const double r = 1. + 49. * unit(), h = 1. + 49. * unit(),
                     d   = std::min(r, h) * (.001 + .448 * unit());
        const bool upper = i % 2;
        const auto start = Clock::now();
        if (trims) {
            const auto taken = TraceChamferRim(r, h, d, upper);
            elapsed += Clock::now() - start;
            Require(taken.has_value(), "trim stress rejection");
            spans += Inspect(taken->sheet_, r, h, d, upper);
            gaps = glm::max(gaps, CheckTrims(*taken, false));
        } else {
            const auto sheet = ChamferRimSurface(r, h, d, upper);
            elapsed += Clock::now() - start;
            spans += Inspect(sheet, r, h, d, upper);
        }
    }
    if (trims) {
        std::cout << "gaps " << gaps.x << ' ' << gaps.y << '\n';
    }
    std::cout << "100000 " << spans << ' '
              << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
}

/**
 * @brief Verifies a welded annulus with exactly one oriented boundary cycle on each rail.
 * @param sheet Independent cylindrical chamfer.
 * @param tolerance Render tolerance in world units.
 */
void CheckMesh(const Surface& sheet, double tolerance) {
    const auto mesh = sheet.Triangulate(tolerance);
    Require(mesh && !mesh.triangles_.empty() && mesh.deviation_ <= tolerance, "display mesh");
    const auto size = mesh.positions_.size();
    Require(
        mesh.normals_.size() == size && mesh.weld_.size() == size && mesh.uvs_.size() == size,
        "display attributes");
    std::map<std::pair<unsigned, unsigned>, unsigned> edges;
    std::size_t                                       vertices = 0;
    for (unsigned i = 0; i < size; ++i) {
        const auto id = mesh.weld_[i];
        Require(mesh.positions_.at(id) == mesh.positions_[i] && mesh.weld_[id] == id, "seam weld");
        vertices += i == id;
        const auto uv = mesh.uvs_[i];
        Require((i == id) == (uv.x != 1.f), "seam attributes");
        Require(std::abs(glm::length(mesh.normals_[i]) - 1.f) < 1.e-5f, "unit normal");
    }
    for (const auto& triangle : mesh.triangles_) {
        const auto a = mesh.positions_.at(triangle.x);
        const auto b = mesh.positions_.at(triangle.y);
        const auto c = mesh.positions_.at(triangle.z);
        Require(glm::dot(glm::cross(b - a, c - a), mesh.normals_[triangle.x]) > 0.f, "winding");
        for (unsigned j = 0; j < 3; ++j) {
            const auto     x = mesh.weld_[triangle[j]], y = mesh.weld_[triangle[(j + 1) % 3]];
            auto&          uses = edges[std::minmax(x, y)];
            const unsigned bit  = x < y ? 1 : 2;
            Require(x != y && !(uses & bit), "repeated directed edge");
            uses |= bit;
        }
    }
    Require(vertices + mesh.triangles_.size() == edges.size(), "annulus Euler characteristic");
    std::array<std::map<unsigned, unsigned>, 2> cycles;
    for (const auto& [edge, uses] : edges) {
        if (uses == 3) {
            continue;
        }
        const auto [a, b] = edge;
        const float v     = mesh.uvs_[a].y;
        Require((v == 0.f || v == 1.f) && v == mesh.uvs_[b].y, "interior crack");
        auto& cycle = cycles[v == 1.f];
        Require(cycle.emplace(uses == 1 ? a : b, uses == 1 ? b : a).second, "branched rail");
    }
    for (auto& cycle : cycles) {
        Require(cycle.size() >= 3, "missing rail");
        const auto start   = cycle.begin()->first;
        auto       current = start;
        do {
            const auto next = cycle.at(current);
            cycle.erase(current);
            current = next;
        } while (current != start);
        Require(cycle.empty(), "disconnected rail");
    }
    std::cout << vertices << ' ' << mesh.triangles_.size() << ' ' << mesh.deviation_ << '\n';
}

/**
 * @brief Writes a normalized UV grid for comparison to the finished reference face.
 * @param sheet Independent untrimmed support.
 */
void Grid(const Surface& sheet) {
    const auto range = sheet.Domain().range_[0].value();
    for (int j = 0; j <= 128; ++j) {
        for (int k = 0; k <= 8; ++k) {
            const auto p = sheet.Point(std::lerp(range.x, range.y, j / 128.), k / 8.).value();
            std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ';
        }
    }
    std::cout << '\n';
}

/**
 * @brief Prints surface and volume integrals in the reference component order.
 * @param data Raw signed face or aggregate integrals.
 */
void WriteIntegrals(const FaceIntegrals& data) {
    std::cout << ' ' << data.area_ << ' ' << data.volume_;
    for (const auto& m : data.moments_) {
        std::cout << ' ' << m.x << ' ' << m.y << ' ' << m.z;
    }
}

/**
 * @brief Integrates complete oriented support loops from dimensions alone.
 * @param radius Stock radius.
 * @param height Stock height.
 * @param lower Lower end setback, zero if absent.
 * @param upper Upper end setback, zero if absent.
 * @param estimate Explicit area scale, or zero to derive it from the stock.
 */
void Integrals(double radius, double height, double lower, double upper, double estimate) {
    const auto result = RimProperties::Compute(radius, height, lower, upper, estimate);
    Require(result && result->Centroid(), "rim properties");
    const double side = std::max(2. * radius, height);
    std::cout << result->faces_.size() << ' ' << (estimate == 0. ? side * side / 100. : estimate);
    WriteIntegrals(result->total_);
    for (const auto& face : result->faces_) {
        WriteIntegrals(face);
    }
    std::cout << '\n';
}

/**
 * @brief Checks winding, holes, origin shifts, inertia and failed integration inputs.
 */
void CheckIntegrals() {
    const auto         plane = Surface::Plane({
        {0., 0., 2.},
        {1., 0., 0.},
        {0., 1., 0.}
    });
    std::vector<Curve> loop;
    const auto         square = [&](double a, double b, bool hole) {
        const std::array corners{
            glm::dvec3(a, a, 0.), glm::dvec3(b, a, 0.), glm::dvec3(b, b, 0.), glm::dvec3(a, b, 0.)};
        for (unsigned j = 0; j < 4; ++j) {
            const auto  i = hole ? 3 - j : j;
            const auto& p = corners[i];
            const auto& q = corners[(i + 1) % 4];
            loop.push_back(Curve::LineChecked(hole ? q : p, hole ? p : q).value());
        }
    };
    square(0., 2., false);
    square(.5, 1.5, true);
    const auto a = FaceIntegrals::Compute(plane, loop, 0., .04).value();
    const auto b = FaceIntegrals::Compute(plane, loop, 0., .04, {}, 0., true).value();
    const auto c = FaceIntegrals::Compute(plane, loop, 0., .04, {1., 1., 2.}).value();
    Require(
        std::abs(a.area_ - 3.) < 1.e-12 && std::abs(a.volume_ - 6.) < 1.e-12 &&
            a.area_ == b.area_ && a.volume_ == -b.volume_ &&
            glm::distance(a.moments_[4], glm::dvec3(6.)) < 1.e-12 &&
            glm::distance(c.moments_[1], glm::dvec3(1.25, 1.25, 0.)) < 1.e-12 &&
            glm::length(c.moments_[0]) < 1.e-12 && c.volume_ == 0.,
        "plate properties");
    for (unsigned j = 0; j < 8; ++j) {
        Require(a.moments_[j] == (j < 4 ? b.moments_[j] : -b.moments_[j]), "moment orientation");
    }
    constexpr auto selection = FaceProperty::AREA_FIRST_MOMENTS | FaceProperty::VOLUME;
    const auto     chosen =
        FaceIntegrals::ComputeSelected(selection, plane, loop, 0., .04, {}, 0., true);
    Require(
        chosen && chosen->area_ == 0. && std::abs(chosen->volume_ + 6.) < 1.e-12 &&
            glm::distance(chosen->moments_.front(), glm::dvec3(3., 3., 6.)) < 1.e-12,
        "selected properties");
    for (unsigned j = 1; j < chosen->moments_.size(); ++j) {
        Require(chosen->moments_[j] == glm::dvec3(0.), "unselected moments");
    }
    Require(
        !FaceIntegrals::ComputeSelected(FaceProperty{}, plane, loop, 0., .04) &&
            !FaceIntegrals::ComputeSelected(static_cast<FaceProperty>(65), plane, loop, 0., .04) &&
            !FaceIntegrals::ComputeSelected(selection, plane, loop, NAN, .04) &&
            !FaceIntegrals::ComputeSelected(selection, plane, loop, 0., .04, {}, INFINITY),
        "invalid property selection");
    Require(
        !FaceIntegrals::Compute(plane, {}, 0., 1.) && !FaceIntegrals::Compute({}, loop, 0., 1.) &&
            !FaceIntegrals::Compute(plane, loop, 0., -1.) &&
            !FaceIntegrals::Compute(plane, loop, 0., 1., {}, 0., false, 0.) &&
            !RimProperties::Compute(2., 3., 0., 0.) && !RimProperties::Compute(3., 2., 1., 1.) &&
            !RimProperties::Compute(2., 3., 2., 0.) && !RimProperties{}.Centroid(),
        "invalid properties");
    loop.pop_back();
    Require(
        !FaceIntegrals::Compute(plane, loop, 0., .04) &&
            !FaceIntegrals::ComputeSelected(selection, plane, loop, 0., .04),
        "broken hole");

    loop.clear();
    square(0., 2., true);
    Require(
        !FaceIntegrals::Compute(plane, loop, 0., .04) &&
            !FaceIntegrals::ComputeSelected(FaceProperty::VOLUME, plane, loop, 0., .04),
        "clockwise outer boundary without area");
    const std::array flat{
        Curve::LineChecked({0., 0., 0.}, {0., 1., 0.}).value(),
        Curve::LineChecked({0., 1., 0.}, {0., 0., 0.}).value()};
    Require(
        !FaceIntegrals::Compute(plane, flat, 0., .04) &&
            !FaceIntegrals::ComputeSelected(selection, plane, flat, 0., .04),
        "zero area without area output");
}

/**
 * @brief Reads a single sequence of surface differential data.
 * @param rows Reusable input buffer for successive traces.
 * @throws std::runtime_error On an invalid fixture.
 */
void Read(std::vector<RailStation>& rows) {
    std::size_t count;
    Require(bool(std::cin >> count) && count >= 2 && count <= 100000, "station count");
    rows.resize(count);
    for (auto& row : rows) {
        std::cin >> row.parameter_;
        for (auto& contact : row.sides_) {
            for (auto* p : {&contact.point_, &contact.du_, &contact.dv_}) {
                std::cin >> p->x >> p->y >> p->z;
            }
            std::cin >> contact.velocity_.x >> contact.velocity_.y;
        }
    }
    Require(bool(std::cin), "truncated contacts");
}

/**
 * @brief Writes both complete bases and the homogeneous poles in V-major order.
 * @param surface Untrimmed output.
 * @throws std::runtime_error On unexpected rejection.
 */
void Write(const Surface& surface) {
    Require(surface && surface.ControlNet(), "missing net");
    const auto& net = *surface.ControlNet();
    std::cout << "ruled";
    for (const auto& axis : net.basis_) {
        std::cout << ' ' << axis.Degree() << ' ' << axis.Count();
        for (const double knot : axis.Knots()) {
            std::cout << ' ' << knot;
        }
    }
    for (const auto& p : net.controls_) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
    }
    std::cout << '\n';
}

/**
 * @brief Exercises a detached shell, deliberate corruptions and refusal without partial buffers.
 * @throws std::runtime_error On any invalid acceptance or lost contact.
 */
void CheckShell() {
    using Turn = Detail::PeriodicTurn;
    Require(
        !Turn::Chamfer(2., 4., 0., 0.) && !Turn::Chamfer(2., 4., -1., 0.) &&
            !Turn::Chamfer(2., 4., 2., 0.) && !Turn::Chamfer(3., 4., 2., 2.) &&
            !Turn::Chamfer(2., std::numeric_limits<double>::infinity(), 1., 0.),
        "invalid periodic shell");
    Boundary saved;
    {
        const auto body = Turn::Chamfer(5., 12., .3, 1.4);
        Require(body && body.Check() && body.Inertia() && body.CentralMoments(), "asymmetric cuts");
        saved = body.Shell();
        Require(
            body.Check(CheckLevel::ALL, 0., 1.e-10).status_ == CheckStatus::GAP,
            "interior gap ignored");
        const auto rejected = body.Triangulate(1.e-10);
        Require(
            !rejected && rejected.status_ == MeshStatus::PRECISION && rejected.positions_.empty() &&
                rejected.triangles_.empty() && !body.Triangulate(.01, {1.e15, 0., 0.}),
            "partial or imprecise mesh");
        Require(bool(body.Triangulate(.001, {2., 3., 6.})), "shifted display");
        auto bad           = saved;
        bad.uses_[0].twin_ = 0;
        Require(!bad.Check(), "broken twin");
        bad = saved;
        bad.uses_[2].uv_.x += .1;
        Require(!bad.Check(), "seam moved");
        bad           = saved;
        auto geometry = std::make_shared<TrimGeometry>(*saved.geometry_);
        bad.geometry_ = geometry;
        geometry->tolerances_[0] *= 2.;
        Require(!bad.Check(), "zone changed");
        *geometry            = *saved.geometry_;
        geometry->curves_[2] = geometry->curves_[0];
        Require(!bad.Check() && body.Check(), "replaced ring");
    }
    const auto replay = saved.geometry_->turn_->Rebuild();
    Require(
        saved.Check() && replay && replay.Check() && replay.Triangulate() &&
            replay.Shell().vertices_ == saved.vertices_ && replay.Shell().edges_ == saved.edges_,
        "detached replay");
    saved.vertices_[0].x += .01;
    Require(!saved.IsClosedManifold(), "forged detached vertex");
}

/**
 * @brief Verifies the packed, welded result with an independent edge and volume count.
 * @param body Candidate with native ordered faces.
 * @return Triangle count for the comparison report.
 * @throws std::runtime_error On any broken face, weld, orientation or physical invariant.
 */
std::size_t InspectShell(const Body& body) {
    const auto& s    = body.Shell();
    const auto  mesh = body.Triangulate(.01);
    Require(
        mesh && mesh.deviation_ <= .01 && mesh.triangle_faces_.size() == mesh.triangles_.size(),
        "rim shell display");
    std::map<std::pair<unsigned, unsigned>, int> edges;
    std::vector<unsigned>                        hits(s.faces_.size());
    std::size_t                                  vertices = 0;
    double                                       volume   = 0.;
    for (std::size_t i = 0; i < mesh.positions_.size(); ++i) {
        const auto v = mesh.weld_.at(i);
        vertices += v == i;
        const auto uv = mesh.uvs_.at(i);
        Require(
            mesh.positions_.at(v) == mesh.positions_[i] && mesh.weld_[v] == v &&
                std::abs(glm::length(mesh.normals_.at(i)) - 1.f) < 1.e-5f && uv.x >= 0.f &&
                uv.x <= 1.f && uv.y >= 0.f && uv.y <= 1.f,
            "weld or attributes");
    }
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        ++hits.at(mesh.triangle_faces_[i]);
        const auto       t = mesh.triangles_[i];
        const glm::dvec3 a = mesh.positions_[t.x], b = mesh.positions_[t.y],
                         c = mesh.positions_[t.z];
        volume += glm::dot(a, glm::cross(b, c)) / 6.;
        for (int k = 0; k < 3; ++k) {
            const auto p = mesh.weld_.at(t[k]), q = mesh.weld_.at(t[(k + 1) % 3]);
            Require(p != q && ++edges[{p, q}] == 1, "repeated directed edge");
        }
    }
    for (const auto& [edge, count] : edges) {
        Require(count == 1 && edges.contains({edge.second, edge.first}), "unpaired triangle edge");
    }
    Require(
        vertices + mesh.triangles_.size() == edges.size() / 2 + 2 &&
            std::ranges::find(hits, 0) == hits.end() &&
            std::abs(volume - body.Volume()) <= mesh.deviation_ * body.Area(),
        "rim render volume");
    return mesh.triangles_.size();
}

/**
 * @brief Writes independent topology, zone and directed samples in the reference layout.
 * @param key Fixture identifier.
 * @param body Verified shell.
 * @throws std::runtime_error When a shell or coedge is invalid.
 */
void WriteShell(const std::string& key, const Body& body) {
    Require(body && body.Check() && body.Inertia(), "rim shell rejected");
    const auto& s      = body.Shell();
    const auto  center = body.Centroid();
    std::cout << key << ' ' << s.vertices_.size() << ' ' << s.edges_.size() << ' '
              << s.faces_.size() << ' ' << body.Area() << ' ' << body.Volume() << ' ' << center.x
              << ' ' << center.y << ' ' << center.z;
    for (const auto& p : s.vertices_) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    for (const auto pair : s.edges_) {
        std::cout << ' ' << s.uses_[pair.x].vertex_ << ' ' << s.uses_[pair.y].vertex_;
    }
    for (const auto& loop : s.loops_) {
        std::cout << ' ' << loop.size_;
        for (auto i = loop.first_; i < loop.first_ + loop.size_; ++i) {
            const auto e = s.uses_[i].edge_;
            std::cout << ' ' << (s.edges_[e].x == i ? 1 : -1) * (int(e) + 1);
        }
    }
    for (std::size_t i = 0; i < s.edges_.size(); ++i) {
        std::cout << ' ' << body.EdgeTolerance(i).value();
    }
    for (std::size_t i = 0; i < s.uses_.size(); ++i) {
        const auto& use = s.uses_[i];
        for (double t : {0., .173, .5, .831, 1.}) {
            const auto uv = s.TrimPoint(i, t).value();
            const auto p  = s.EdgePoint(use.edge_, s.edges_[use.edge_].x == i ? t : 1. - t).value();
            const auto q  = s.FacePoint(s.loops_[use.loop_].face_, uv).value();
            Require(glm::distance(p, q) <= body.EdgeTolerance(use.edge_).value(), "coedge zone");
            std::cout << ' ' << uv.x << ' ' << uv.y << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' '
                      << q.x << ' ' << q.y << ' ' << q.z;
        }
    }
    std::cout << ' ' << s.geometry_->gap_ << ' ' << InspectShell(body) << '\n';
}

/**
 * @brief Rejects changes to either parameter curve, the carrier, the frame or the loop.
 * @throws std::runtime_error If an invalid contact shell is published.
 */
void CheckExchange() {
    const auto  body = Detail::PeriodicTurn::Chamfer(5., 12., .3, 1.4);
    std::string bytes;
    Require(body && SaveGeometry(body, GeometryFormat::STEP, bytes), "asymmetric exchange");
    auto decoded = LoadGeometry(bytes);
    Require(
        decoded && decoded.bodies_.size() == 1 && decoded.bodies_[0].Volume() == body.Volume(),
        "asymmetric recovery");
    const auto reject = [&](std::string text) {
        const auto result = LoadGeometry(text, GeometryFormat::STEP);
        Require(!result && result.bodies_.empty(), "damaged STEP accepted");
    };
    for (const auto marker :
         {"=ORIENTED_EDGE(", "=FACE_OUTER_BOUND(", "=ADVANCED_FACE(", "=EDGE_CURVE("}) {
        auto       text = bytes;
        const auto pos  = text.find(");", text.find(marker));
        Require(pos != text.npos && text.at(pos - 1) == '.', "test orientation field");
        text[pos - 2] = text[pos - 2] == 'T' ? 'F' : 'T';
        reject(std::move(text));
    }
    for (const auto marker :
         {"GEOMETRIC_REPRESENTATION_CONTEXT(2)",
          "PARAMETRIC_REPRESENTATION_CONTEXT()",
          "SEAM_CURVE(",
          "DEFINITIONAL_REPRESENTATION(",
          ".CURVE_3D."}) {
        auto text                  = bytes;
        text.at(text.find(marker)) = 'X';
        reject(std::move(text));
    }
    for (const auto marker :
         {"=VERTEX_POINT(",
          "=B_SPLINE_SURFACE_WITH_KNOTS(",
          "=B_SPLINE_CURVE_WITH_KNOTS(",
          "=DEFINITIONAL_REPRESENTATION("}) {
        auto       text  = bytes;
        const auto point = text.rfind("CARTESIAN_POINT('',(", text.find(marker));
        const auto pos   = point + std::string_view("CARTESIAN_POINT('',(").size();
        Require(point != text.npos, "missing point");
        text.replace(pos, text.find(',', pos) - pos, "0.123456789");
        reject(std::move(text));
    }
    const auto end   = bytes.find(");", bytes.find("=CLOSED_SHELL("));
    const auto begin = bytes.find("('',(", bytes.find("=CLOSED_SHELL(")) + 5;
    const auto comma = bytes.find(',', begin);
    const auto first = bytes.substr(begin, comma - begin);
    const auto rest  = bytes.substr(comma + 1, end - comma - 2);
    bytes.replace(begin, end - begin - 1, rest + "," + first);
    Require(bool(LoadGeometry(bytes)), "permuted face list");
}

/**
 * @brief Executes the public pick path and repeats validation on the STEP result.
 * @param key Unique case index.
 * @param radius Stock radius.
 * @param height Axial length.
 * @param lower Base setback.
 * @param upper Top setback.
 * @param directory Optional output location for an independent reader.
 * @throws std::runtime_error On lost geometry, changed incidence or failed rollback.
 */
void Exchange(
    unsigned                     key,
    double                       radius,
    double                       height,
    double                       lower,
    double                       upper,
    const std::filesystem::path& directory) {
    const auto              stock = HeldKernel::Hold(Cylinder(radius, height)).value();
    std::vector<glm::dvec3> picks;
    if (lower > 0.) {
        picks.emplace_back(0., radius, 0.);
    }
    if (upper > 0.) {
        picks.emplace_back(0., radius, height);
    }
    Require(!picks.empty() && (!lower || !upper || lower == upper), "common setback");
    const auto  edit   = HeldKernel::Chamfer(stock, picks, std::max(lower, upper)).value();
    const auto& source = edit.Native();
    BodyHistory history;
    Require(
        history.Commit(stock.Native()) && history.Commit(source) && history.Undo() &&
            &history.Current().Shell() == &stock.Native().Shell() &&
            !HeldKernel::Chamfer(stock, picks, radius) && history.Redo() &&
            &history.Current().Shell() == &source.Shell(),
        "picked chamfer undo");
    std::string text, again;
    Require(
        SaveGeometry(source, GeometryFormat::STEP, text) && text.find("SEAM_CURVE(") != text.npos &&
            text.find("PCURVE(") != text.npos,
        "missing periodic STEP data");
    const auto decoded = LoadGeometry(text);
    Require(decoded && decoded.bodies_.size() == 1, "STEP recovery");
    const auto& body = decoded.bodies_.front();
    Require(
        body.Area() == source.Area() && body.Volume() == source.Volume() &&
            body.Centroid() == source.Centroid() &&
            body.CentralMoments() == source.CentralMoments() &&
            body.Shell().vertices_ == source.Shell().vertices_ &&
            body.Shell().edges_ == source.Shell().edges_ &&
            SaveGeometry(body, GeometryFormat::STEP, again) && text == again,
        "periodic recovery drift");
    if (!directory.empty()) {
        const auto path = directory / (std::to_string(key) + ".step");
        Require(
            !std::filesystem::exists(path) && SaveGeometryFile(source, path, GeometryFormat::STEP),
            "STEP disk write");
        const auto file = LoadGeometryFile(path);
        Require(
            file && file.bodies_.size() == 1 && file.bodies_[0].Volume() == source.Volume(),
            "STEP disk recovery");
    }
    WriteShell(std::to_string(key), body);
}
}

/**
 * @brief Runs independent cubic regression and optional SMLib trace replay.
 * @param argc Argument count.
 * @param argv Optional stress, mesh or profile mode.
 * @return Zero for complete valid input.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    Check();
    CheckRims();
    CheckIntegrals();
    const std::string_view mode = argc >= 2 ? argv[1] : "";
    if (mode == "--step-shell") {
        CheckExchange();
        unsigned key;
        double   r, h, l, u;
        while (std::cin >> key >> r >> h >> l >> u) {
            Exchange(key, r, h, l, u, argc == 3 ? argv[2] : "");
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (mode == "--rim-shell" || mode == "--time-rim-shell") {
        CheckShell();
        std::string key;
        double      r, h, l, u;
        while (std::cin >> key >> r >> h >> l >> u) {
            using Clock      = std::chrono::steady_clock;
            const auto start = Clock::now();
            const auto body  = Detail::PeriodicTurn::Chamfer(r, h, l, u);
            if (mode == "--time-rim-shell") {
                const auto elapsed = Clock::now() - start;
                std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()
                          << '\n';
            }
            WriteShell(key, body);
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (mode == "--stress" || mode == "--trim-stress") {
        Stress(mode == "--trim-stress");
        return 0;
    }
    std::vector<RailStation> rows;
    std::string              kind;
    while (std::cin >> kind) {
        if (mode == "--contact-integrals" || mode == "--time-integrals") {
            double      scale;
            std::string tag;
            Require(bool(std::cin >> scale >> tag) && tag == "contacts", "contact integral input");
            Read(rows);
            using Clock        = std::chrono::steady_clock;
            auto       sheet   = LinearBlendSurface(rows);
            const auto start   = Clock::now();
            const auto face    = Detail::RimFace::Bevel(std::move(sheet)).value();
            const auto part    = FaceIntegrals::Compute(face.surface_, face.loop_, 0., scale);
            const auto elapsed = Clock::now() - start;
            Require(part.has_value(), "contact integral");
            if (mode == "--time-integrals") {
                std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()
                          << '\n';
            }
            std::cout << kind;
            WriteIntegrals(*part);
            std::cout << '\n';
            continue;
        }
        if (mode == "--integrals") {
            double r, h, lo, hi, scale;
            Require(bool(std::cin >> r >> h >> lo >> hi >> scale), "integral input");
            std::cout << kind << ' ';
            Integrals(r, h, lo, hi, scale);
            continue;
        }
        if (kind == "rim") {
            double r, h, d;
            bool   upper;
            Require(bool(std::cin >> r >> h >> d >> upper), "rim dimensions");
            if (mode == "--trims") {
                CheckTrims(TraceChamferRim(r, h, d, upper).value(), true);
                continue;
            }
            const auto sheet = ChamferRimSurface(r, h, d, upper);
            Inspect(sheet, r, h, d, upper);
            if (mode == "--mesh") {
                CheckMesh(sheet, .01);
            } else if (mode == "--profiles") {
                Grid(sheet);
            } else {
                Write(sheet);
            }
            continue;
        }
        Require(kind == "contacts", "unexpected record");
        Read(rows);
        Write(LinearBlendSurface(rows));
    }
    return 0;
}
