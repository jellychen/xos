/**
 * @file solid-held-compare.cc
 * @brief Checks retained construction, native reconstruction and failure isolation.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <chrono>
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
using K     = HeldKernel;
using Clock = std::chrono::steady_clock;

/**
 * @brief Fails the test even in release builds.
 * @param ok Required condition.
 * @param label Assertion context.
 * @throws std::runtime_error If the condition is false.
 */
void Require(bool ok, const char* label) {
    if (!ok) {
        throw std::runtime_error(label);
    }
}

/**
 * @brief Converts a polygon to a closed sequence of straight spatial curves.
 * @param r Planar source.
 * @return Spatial profile in loop order.
 */
std::vector<Curve> Lines(const Region& r) {
    std::vector<Curve> result;
    const auto         at = [&](std::size_t i) {
        auto uv = r.outer_[i % r.outer_.size()];
        return r.frame_.origin_ + r.frame_.du_ * uv.x + r.frame_.dv_ * uv.y;
    };
    for (std::size_t i = 0; i < r.outer_.size(); ++i) {
        result.push_back(Curve::Line(at(i), at(i + 1)).value());
    }
    return result;
}

/**
 * @brief Checks directed adjacency, geometry and independent reconstruction.
 * @param source Source handle.
 * @param copy Imported solid and maps.
 */
void Compare(const HeldBody& source, const ImportedBody& copy) {
    const auto& a     = source.Native();
    const auto& b     = copy.body_.Native();
    const auto& shell = a.Shell();
    Require(
        &shell != &b.Shell() && shell.vertices_ == b.Shell().vertices_ &&
            b.Shell().IsClosedManifold(),
        "independent shell");
    Require(
        copy.faces_.size() == shell.faces_.size() && copy.edges_.size() == shell.edges_.size(),
        "map lengths");
    Require(
        source.GeometryBytes() > 0 && source.GeometryBytes() == copy.body_.GeometryBytes(),
        "geometry charge");
    Require(
        std::abs(a.Volume() - b.Volume()) <= 1.e-9 * (1. + a.Volume()) &&
            std::abs(a.Area() - b.Area()) <= 1.e-9 * (1. + a.Area()) &&
            glm::length(a.Centroid() - b.Centroid()) <= 1.e-9 * (1. + glm::length(a.Centroid())),
        "mass");
    for (std::size_t i = 0; i < copy.faces_.size(); ++i) {
        const auto id = copy.faces_[i];
        Require(id == i && a.FaceLoops(i).size() == b.FaceLoops(id).size(), "face identity");
    }
    std::vector<bool> seen(copy.edges_.size());
    for (std::size_t i = 0; i < copy.edges_.size(); ++i) {
        const auto id = copy.edges_[i];
        Require(id < seen.size() && !seen[id], "edge bijection");
        seen[id]     = true;
        auto       x = *a.EdgeVertices(i), y = *b.EdgeVertices(id);
        const bool reverse = x.x != y.x;
        Require(x == (reverse ? glm::uvec2(y.y, y.x) : y), "endpoints");
        for (double t : {.125, .5, .875}) {
            const auto p = shell.EdgePoint(i, t), q = b.Shell().EdgePoint(id, reverse ? 1. - t : t);
            Require(
                p && q && glm::length(*p - *q) <= 1.e-10 * (1. + glm::length(*p)), "edge position");
        }
    }
    for (std::size_t i = 0; i < shell.vertices_.size(); ++i) {
        Require(source.VertexTolerance(i) == copy.body_.VertexTolerance(i), "vertex tolerance");
    }
    Require(!source.VertexTolerance(shell.vertices_.size()), "past vertex");
}

/**
 * @brief Verifies closed form volume and record identity after construction.
 * @param item Candidate under test.
 * @param volume Analytic volume.
 * @param name Construction name.
 */
void Verify(const std::optional<HeldBody>& item, double volume, const char* name) {
    Require(
        item && item->Check() && std::abs(item->Native().Volume() - volume) < 1.e-7 * (1. + volume),
        name);
    auto imported = K::Import(item->Export());
    Require(bool(imported), name);
    Compare(*item, *imported);
}

/**
 * @brief Exercises all retained paths and malformed records.
 */
void Check() {
    const Point  z{0., 0., 1.};
    const Region base{
        {{0., 0.}, {10., 0.}, {10., 10.}, {0., 10.}},
        {},
        {}
    };
    auto top           = base;
    top.frame_.origin_ = 6. * z;
    const auto  bottom = Lines(base);
    const Point apex{5., 5., 6.};
    const auto  pair = std::array{base, top};
    Verify(K::LoftRegions(pair), 600., "region loft");
    Verify(K::Loft(std::array{bottom, Lines(top)}), 600., "curve loft");
    Verify(K::LoftToPoint(base, apex), 200., "loft to point");
    Verify(K::LoftToPointTangent(base, apex), 400., "loft tangent");
    Verify(K::ExtrudeCurves(bottom, z, 6.), 600., "curve extrusion");
    Verify(K::Sweep(base, std::array{Curve::Line({}, 6. * z).value()}), 600., "sweep");
    const std::array path{Point{}, 6. * z};
    Verify(K::SweepPoints(base, std::array{PointPiece{path}}), 600., "point sweep");
    Verify(K::ExtrudeTapered(base, 6., std::atan(.5)), 312., "draft");
    Region meridian{
        {{5., 0.}, {5., 1.}, {6., 1.}, {6., 0.}},
        {},
        {}
    };
    meridian.frame_.dv_ = z;
    constexpr double pi = std::numbers::pi;
    Verify(K::SweepHelix(meridian, {.pitch_ = 2., .turns_ = 2.}), 22. * pi, "helix");
    Verify(K::RevolveCurves(Lines(meridian), {}, pi), 5.5 * pi, "curve turn");
    const auto turn = K::Revolve(std::array{meridian}, {}, {0., 1.}, pi);
    Require(turn && turn->size() == 1, "batch turn");
    Verify(turn->front(), 5.5 * pi, "turn");
    for (double sign : {-1., 1.}) {
        auto quarter = K::Revolve(std::array{meridian}, {}, {0., sign}, .5 * pi);
        auto back    = K::Revolve(std::array{meridian}, {}, {0., sign}, -.5 * pi);
        Require(
            quarter && back && quarter->front().Native().Centroid().y < 0. &&
                back->front().Native().Centroid().y > 0.,
            "angle orientation");
    }
    auto snapped   = meridian;
    snapped.outer_ = {
        {-.00001, 0.},
        {     0., .5},
        { .00001, 1.},
        {     6., 1.},
        {     6., 0.}
    };
    auto cylinder = K::Revolve(std::array{snapped}, {}, {0., 1.}, pi);
    Require(
        cylinder && std::abs(cylinder->front().Native().Volume() - 18. * pi) < 1.e-8, "axis snap");
    snapped.outer_[0].x = -.1;
    Require(!K::Revolve(std::array{snapped}, {}, {0., 1.}, pi), "cross axis");
    auto other = base;
    for (auto& p : other.outer_) {
        p.x += 20.;
    }
    const auto solids = K::Extrude(std::array{other, base}, 4., -2.);
    Require(solids && solids->size() == 2 && solids->front().Native().Centroid().x == 25., "order");
    Verify(solids->back(), 600., "batch extrusion");
    Require(K::MirrorSymmetric(*solids, {15., 0., 0.}, {1., 0., 0.}).value_or(false), "mirror");
    const auto parts = K::ExtrudeMaterial(std::array{other, base}, -2., 4.);
    Require(parts && parts->Pieces().size() == 2, "two islands");
    for (auto& p : other.outer_) {
        p.x -= 15.;
    }
    const auto united = K::ExtrudeMaterial(std::array{other, base}, -2., 4.);
    Require(
        united && united->Pieces().size() == 1 &&
            std::abs(united->Pieces()[0].Volume() - 900.) < 1.e-9,
        "unite");
    Verify(K::Ball({}, 3.), 36. * pi, "ball");
    auto duct   = base;
    duct.holes_ = {
        {{1., 1.}, {1., 2.}, {2., 2.}, {2., 1.}}
    };
    Verify(K::Hold(Extrude(duct, 3.)), 297., "inner loop");
    Require(
        !K::Extrude(std::array{base, Region{}}, 0., 1.) && !K::Extrude(pair, 1., 1.) &&
            !K::Revolve(pair, {}, {}, pi) && !K::Ball({}, -2.) && !K::Hold({}),
        "invalid batch");

    auto        erased = solids->back().AsAny();
    const auto& own    = std::any_cast<const HeldBody&>(erased);
    Require(
        &own.Native().Shell() == &solids->back().Native().Shell() && own.Backend() == K::Backend(),
        "owner");
    Require(!own.Check(std::array<std::uint64_t, 1>{99}), "unknown face");
    auto record                       = own.Export();
    record.vertex_tolerances_.front() = .125;
    const auto initial                = K::Import(record);
    std::swap(record.shell_.edges_[0], record.shell_.edges_[1]);
    for (auto& use : record.shell_.uses_) {
        if (use.edge_ < 2) {
            use.edge_ = 1 - use.edge_;
        }
    }
    auto changed = K::Import(record);
    Require(
        initial && changed && changed->edges_[0] == initial->edges_[1] &&
            changed->edges_[1] == initial->edges_[0],
        "permuted edges");
    Require(
        changed && changed->body_.VertexTolerance(0) == .125 && own.VertexTolerance(0) != .125,
        "record tolerance");
    for (std::size_t i = 0; i < record.shell_.uses_.size(); ++i) {
        for (unsigned j = 0; j < 5; ++j) {
            auto             broken = record;
            auto&            u      = broken.shell_.uses_[i];
            const std::array fields{&u.vertex_, &u.edge_, &u.loop_, &u.next_, &u.twin_};
            *fields[j] = UINT32_MAX;
            Require(!K::Import(broken), "out of range incidence");
        }
    }
    for (double invalid :
         {-1.,
          0.,
          std::numeric_limits<double>::denorm_min(),
          std::nextafter(1., 2.),
          std::numeric_limits<double>::quiet_NaN()}) {
        record.vertex_tolerances_.front() = invalid;
        Require(!K::Import(record), "invalid tolerance");
    }
    record                       = own.Export();
    record.shell_.uses_[0].twin_ = 0;
    Require(!K::Import(record), "invalid twin");
    record                     = own.Export();
    record.shell_.vertices_[0] = record.shell_.vertices_[1];
    Require(!K::Import(record), "pinched corner");
    record                       = own.Export();
    record.shell_.vertices_[1].x = std::numeric_limits<double>::infinity();
    Require(!K::Import(record) && own.Check(), "nonfinite copy");
    record                  = K::Hold(Cylinder(2., 3.))->Export();
    auto geometry           = std::make_shared<TrimGeometry>(*record.shell_.geometry_);
    record.shell_.geometry_ = geometry;
    geometry->surfaces_[0]  = {};
    Require(!K::Import(record), "missing support");
}

/**
 * @brief Creates one retained analytic solid or a polygonal extrusion.
 * @param kind Test family from zero through five.
 * @param p Base point or sphere center.
 * @param a Width or first radius.
 * @param b Depth or second radius.
 * @param h Height.
 * @return Verified snapshot.
 */
HeldBody Make(int kind, Point p, double a, double b, double h) {
    PlaneForm plane;
    plane.origin_ = p;
    switch (kind) {
    case 0:  return K::Hold(Box({a, b, h}, p)).value();
    case 1:  return K::Hold(Cylinder(a, h, plane)).value();
    case 2:  return K::Hold(Frustum(a, b, h, plane)).value();
    case 3:  return K::Ball(p, a).value();
    default: break;
    }
    Region r;
    r.outer_ = {
        {    p.x,     p.y},
        {p.x + a,     p.y},
        {p.x + a, p.y + b},
        {    p.x, p.y + b}
    };
    if (kind == 5) {
        r.holes_.push_back({
            {p.x + .25 * a, p.y + .25 * b},
            {p.x + .25 * a, p.y + .75 * b},
            {p.x + .75 * a, p.y + .75 * b},
            {p.x + .75 * a, p.y + .25 * b}
        });
    }
    return K::Extrude(std::array{r}, p.z + h, p.z).value().front();
}

}

/**
 * @brief Replays one checked record conversion per input.
 * @param argc Number of command arguments.
 * @param argv Optional timing flag.
 * @return Zero after complete validation.
 */
int main(int argc, char** argv) {
    Check();
    std::cout << std::setprecision(17);
    int             kind;
    Point           p;
    double          a, b, h;
    Clock::duration elapsed{};
    while (std::cin >> kind >> p.x >> p.y >> p.z >> a >> b >> h) {
        auto       body     = Make(kind, p, a, b, h);
        const auto begin    = Clock::now();
        const auto record   = body.Export();
        const auto restored = K::Import(record);
        elapsed += Clock::now() - begin;
        Require(bool(restored), "restore");
        Compare(body, *restored);
        const auto& result = restored->body_.Native();
        const auto& shell  = result.Shell();
        const auto  c      = result.Centroid();
        std::cout << shell.faces_.size() << ' ' << shell.edges_.size() << ' '
                  << shell.vertices_.size() << ' ' << result.Volume() << ' ' << result.Area() << ' '
                  << c.x << ' ' << c.y << ' ' << c.z;
        for (std::size_t i = 0; i < shell.vertices_.size(); ++i) {
            const auto v = shell.vertices_[i];
            std::cout << ' ' << v.x << ' ' << v.y << ' ' << v.z << ' '
                      << restored->body_.VertexTolerance(i).value();
        }
        std::cout << '\n';
    }
    if (argc == 2 && std::string_view(argv[1]) == "--timing") {
        std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    }
}
