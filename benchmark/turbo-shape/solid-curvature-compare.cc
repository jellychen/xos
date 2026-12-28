/**
 * @file solid-curvature-compare.cc
 * @brief Checks contact geometry, topology and native controls of straight edge blends.
 */

#include "solid/held/held-kernel.h"
#include "solid/io/geometry.h"
#include "solid/offset/offset.h"
#include "solid/split/split.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Checks a condition independently of assertions in release builds.
 * @param pass Required condition.
 * @param message Name of the failed invariant.
 */
void Require(bool pass, const char* message) {
    if (!pass) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verifies exact shell incidence and differentiates every new patch on both contact rails.
 * @param body Checked box with one or more independent rounds.
 * @param g2 Whether the contact is curvature-continuous.
 * @param count Number of selected edges.
 */
void Inspect(const Body& body, bool g2, std::size_t count) {
    const auto& shell = body.Shell();
    Require(
        shell.IsClosedManifold() && body.Check(CheckLevel::ALL) && shell.geometry_ &&
            body.Volume() > 0.,
        "shell");
    const auto planes = shell.faces_.size() - count;
    Require(
        planes >= 4 && planes <= 6 && shell.vertices_.size() == 2 * (planes + count - 2) &&
            shell.edges_.size() == 3 * (planes + count - 2),
        "incidence");
    const auto& curves = shell.geometry_->curves_;
    const auto  nonlinear =
        std::count_if(curves.begin(), curves.end(), [](const auto& c) { return c.has_value(); });
    Require(std::size_t(nonlinear) == 2 * count, "shared sections");
    for (std::size_t i = planes; i < shell.faces_.size(); ++i) {
        const auto& s   = shell.geometry_->surfaces_[i];
        const auto* net = s.ControlNet();
        Require(
            net && net->basis_[0].Degree() == (g2 ? 3u : 1u) &&
                net->basis_[1].Degree() == (g2 ? 5u : 2u),
            "degrees");
        for (double u : {0., .25, .5, .75, 1.}) {
            for (double v : {0., 1.}) {
                const auto jet = s.Jet(u, v);
                Require(jet.has_value(), "contact jet");
                const auto normal = glm::normalize(glm::cross(jet->du_, jet->dv_));
                Require(
                    std::max({std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)}) >
                        1. - 1.e-12,
                    "tangent plane");
                if (g2) {
                    Require(glm::length(jet->dvv_) < 1.e-9, "contact curvature");
                }
            }
        }
    }
}

/**
 * @brief Checks box volumes against the integrated quintic and quarter ellipse.
 * @param stock Original block.
 * @param pick Point on the selected edge.
 * @param length Length of that edge.
 */
void Single(const HeldBody& stock, Point pick, double length) {
    const auto picks  = std::span(&pick, 1);
    const auto source = stock.Native().Volume();
    for (const auto radius : {.125, 1., 1.25}) {
        const auto g = HeldKernel::FilletG2(stock, picks, radius);
        Require(g.has_value(), "G2 rejection");
        Inspect(g->Native(), true, 1);

        // Integral of y dx for the normalized quintic Bernstein section.
        const double h    = .6 * (2. - std::sqrt(2.));
        const double loss = length * radius * radius * (.5 - 55. * h / 42. + 65. * h * h / 84.);
        Require(std::abs(source - g->Native().Volume() - loss) < 1.e-8, "quintic volume");
        for (bool flip : {false, true}) {
            const auto t = HeldKernel::FilletTwoDistances(stock, picks, {radius, 1.5}, flip);
            Require(t.has_value(), "conic rejection");
            Inspect(t->Native(), false, 1);
            const double removed = length * radius * 1.5 * (1. - std::numbers::pi / 4.);
            Require(std::abs(source - t->Native().Volume() - removed) < 1.e-8, "ellipse volume");
        }
    }
    Require(
        stock.Native().Volume() == source && !stock.Native().Shell().geometry_, "input mutation");
}

/**
 * @brief Checks multiple selections, invalid dimensions, missed picks and cancellation.
 * @param stock Immutable block.
 */
void Selections(const HeldBody& stock) {
    const std::array<Point, 2> pair{
        {{10, 0, 5}, {10, 10, 0}}
    };
    const auto g = HeldKernel::FilletG2(stock, pair, 1.);
    const auto t = HeldKernel::FilletTwoDistances(stock, pair, {1., 2.});
    Require(g && t, "independent picks");
    Inspect(g->Native(), true, 2);
    Inspect(t->Native(), false, 2);
    const auto pick = std::span(pair).first(1);
    const auto nan  = std::numeric_limits<double>::quiet_NaN();
    for (double value : {nan, std::numeric_limits<double>::infinity(), -1., 0., 1.e-6, 21., 1.e6}) {
        Require(!HeldKernel::FilletG2(stock, pick, value), "bad radius");
        Require(!HeldKernel::FilletTwoDistances(stock, pick, {1., value}), "bad setback");
        Require(!HeldKernel::FilletTwoDistances(stock, pick, {value, 1.}), "bad first setback");
    }
    Require(
        !HeldKernel::FilletG2(stock, {}, 1.) &&
            !HeldKernel::FilletTwoDistances(stock, {}, {1., 1.}),
        "no picks");
    for (Point p : {
             pair[0], Point{20.,  5.,  5.},
              Point{99., 99., 99.},
              Point{nan,  0.,  5.}
    }) {
        const std::array<Point, 2> bad{pair[0], p};
        Require(
            !HeldKernel::FilletG2(stock, bad, 1.) &&
                !HeldKernel::FilletTwoDistances(stock, bad, {1., 2.}),
            "bad selection");
    }
    CancelToken token;
    token.Cancel();
    const WorkScope scope(token);
    Require(
        !HeldKernel::FilletG2(stock, pick, 1.) &&
            !HeldKernel::FilletTwoDistances(stock, pick, {1., 2.}),
        "cancel");
}

/**
 * @brief Checks the exact cylinder and the quadratic boundary curves of a cut piece.
 * @param body Closed candidate.
 * @param radius Radius of the input roll.
 * @param curved Whether the piece retains an arc.
 */
void CheckRollPiece(const Body& body, double radius, bool curved) {
    const auto& shell = body.Shell();
    Require(shell.IsClosedManifold() && body.Check(CheckLevel::ALL), "roll cut incidence");
    if (!shell.geometry_) {
        Require(!curved, "missing cylinder");
        return;
    }
    unsigned walls = 0, arcs = 0;
    for (const auto& surface : shell.geometry_->surfaces_) {
        if (const auto* wall = surface.CylinderSupport()) {
            ++walls;
            Require(wall->radius_ == radius, "cylinder radius");
        }
    }
    for (const auto& curve : shell.geometry_->curves_) {
        if (curve) {
            ++arcs;
            Require(curve->Space().Degree() == 2 && curve->Controls().size() == 3, "exact cut rim");
        }
    }
    Require(walls == unsigned(curved) && arcs == 2 * walls, "roll cut support count");
}

/**
 * @brief Checks both orientations of every longitudinal split against a circular segment.
 * @param size Box dimensions.
 * @param low Minimum coordinates.
 * @param radius Radius of the single fillet.
 */
void RollCuts(Point size, Point low, double radius) {
    const auto box = Box(size, low);
    for (unsigned edge = 0; edge < 12; ++edge) {
        const auto a    = box.Shell().EdgePoint(edge, 0.).value();
        const auto b    = box.Shell().EdgePoint(edge, 1.).value();
        const auto body = Fillet(box, edge, radius);
        Require(bool(body), "roll cut input");
        const auto volume = body.Volume();
        const auto center = body.Centroid();
        for (int i = 0; i < 3; ++i) {
            if (a[i] != b[i]) {
                continue;
            }
            const int    axis  = a[(i + 1) % 3] != b[(i + 1) % 3] ? (i + 1) % 3 : (i + 2) % 3;
            const int    other = 3 - i - axis;
            const double sign  = a[i] == low[i] ? -1. : 1.;
            Point        u{}, v{}, origin{};
            u[(i + 1) % 3] = v[(i + 2) % 3] = 1.;
            origin[i]                       = a[i];
            Require(!SplitBody(body, {origin, u, v}), "outer contact has no volume");
            for (double factor : {.1, .4, .9, 1., 1.2}) {
                const double depth   = radius * factor;
                origin[i]            = a[i] - sign * depth;
                const double x       = std::max(0., radius - depth);
                const double segment = .5 * (radius * radius * std::acos(x / radius) -
                                             x * std::sqrt(radius * radius - x * x));
                const double expected =
                    size[axis] * (size[other] * depth - radius * (radius - x) + segment);
                for (double direction : {-1., 1.}) {
                    const auto parts = SplitBody(body, {origin, u, direction * v});
                    Require(
                        parts && parts->back_.size() == 1 && parts->front_.size() == 1,
                        "roll cut count");
                    const auto& back       = parts->back_.front();
                    const auto& front      = parts->front_.front();
                    const bool  stripFront = sign == direction;
                    CheckRollPiece(back, radius, !stripFront || factor < 1.);
                    CheckRollPiece(front, radius, stripFront || factor < 1.);
                    Require(
                        direction * (back.Centroid()[i] - origin[i]) < 0. &&
                            direction * (front.Centroid()[i] - origin[i]) > 0.,
                        "roll cut orientation");
                    const auto moment = back.Volume() * (back.Centroid() - center) +
                                        front.Volume() * (front.Centroid() - center);
                    Require(
                        std::abs((stripFront ? front : back).Volume() - expected) <
                                1.e-9 * expected &&
                            std::abs((stripFront ? back : front).Volume() - (volume - expected)) <
                                1.e-9 * volume &&
                            glm::length(moment) < 1.e-9 * volume * glm::length(size),
                        "roll cut mass");
                }
            }
        }
        Require(
            body.Volume() == volume && body.Centroid() == center && body.Check(CheckLevel::ALL),
            "roll cut mutated source");
    }
}

/**
 * @brief Confirms the cut conic belongs to both the cylinder and the tool plane.
 * @param piece One side of a transverse oblique split.
 * @param origin Point on the tool.
 * @param normal Unit normal of the tool.
 * @param center Point on the roll axis.
 * @param axis Unit generator.
 * @param degree Expected degree of both exact trims.
 */
void CheckEllipse(
    const Body& piece,
    Point       origin,
    Point       normal,
    Point       center,
    Point       axis,
    unsigned    degree = 2) {
    const auto& shell = piece.Shell();
    Require(
        shell.IsClosedManifold() && piece.Check(CheckLevel::ALL) && shell.geometry_,
        "oblique roll closure");
    unsigned arcs = 0, sections = 0;
    for (const auto& curve : shell.geometry_->curves_) {
        if (!curve) {
            continue;
        }
        ++arcs;
        const auto range = curve->Space().Range();
        Require(
            curve->Space().Degree() == degree && curve->Controls().size() == degree + 1 &&
                curve->Controls()[1].w != curve->Controls()[0].w,
            "rational oblique rim");
        bool section = true;
        for (unsigned i = 0; i <= 32; ++i) {
            const auto p = curve->Point(std::lerp(range.x, range.y, i / 32.)).value();
            Require(
                std::abs(glm::length(glm::cross(p - center, axis)) - 5.) < 1.e-10,
                "ellipse cylinder residual");
            section &= std::abs(glm::dot(normal, p - origin)) < 1.e-10;
        }
        sections += section;
    }
    Require(arcs == 2 && sections == 1, "one section conic per half");
}

/**
 * @brief Checks diagonal cuts and the integral of an affine cut height over the base.
 */
void ObliqueRollCuts() {
    const auto box  = Box(Point(40.), Point(-20.));
    const auto area = 1600. - 25. * (1. - std::numbers::pi / 4.);
    for (unsigned edge = 0; edge < 12; ++edge) {
        const auto mid    = box.Shell().EdgePoint(edge, .5).value();
        const auto z      = glm::abs(glm::normalize(box.Shell().EdgePoint(edge, 1.).value() - mid));
        const auto diag   = glm::normalize(mid);
        const auto across = glm::cross(z, diag);
        const auto body   = Fillet(box, edge, 5.);
        const auto center = body.Centroid();
        const auto volume = body.Volume();
        for (int kind : {0, 1, 2, 3}) {
            const auto   n = kind == 0
                                 ? across
                                 : glm::normalize(z + .25 * diag + (kind == 3 ? .1 : 0.) * across);
            const auto   u = kind == 0 ? z : glm::normalize(glm::cross(n, diag));
            const double offset = kind == 2 ? 6. : kind == 3 ? -4. : 0.;
            const auto   origin = center + offset * z;
            for (double sign : {-1., 1.}) {
                const auto parts = SplitBody(body, {origin, u, sign * glm::cross(n, u)});
                Require(
                    parts && parts->back_.size() == 1 && parts->front_.size() == 1,
                    "oblique count");
                const auto& back  = parts->back_.front();
                const auto& front = parts->front_.front();
                Require(
                    sign * glm::dot(n, back.Centroid() - origin) < 0. &&
                        sign * glm::dot(n, front.Centroid() - origin) > 0.,
                    "oblique orientation");
                Require(
                    std::abs(back.Volume() - area * (20. + sign * offset)) < 1.e-5 &&
                        std::abs(front.Volume() - area * (20. - sign * offset)) < 1.e-5 &&
                        glm::length(
                            back.Volume() * (back.Centroid() - center) +
                            front.Volume() * (front.Centroid() - center)) < 1.e-7 * volume,
                    "oblique mass");
                for (const auto* piece : {&back, &front}) {
                    if (kind) {
                        CheckEllipse(*piece, origin, n, .75 * mid, z);
                    } else {
                        CheckRollPiece(*piece, 5., true);
                    }
                }
            }
        }
        Require(
            !SplitBody(body, {center + 40. * z, across, glm::cross(z + .25 * diag, across)}) &&
                body.Volume() == volume && body.Centroid() == center && body.Check(CheckLevel::ALL),
            "oblique miss or source mutation");
    }
}

/**
 * @brief Reimports a slanted roll and slices a strip with two parallel elliptical trims.
 */
void ReopenedCuts() {
    const auto box  = Box(Point(40.), Point(-20.));
    const auto area = 1600. - 25. * (1. - std::numbers::pi / 4.);
    for (unsigned edge = 0; edge < 12; ++edge) {
        const auto   mid  = box.Shell().EdgePoint(edge, .5).value();
        const auto   z    = glm::abs(glm::normalize(box.Shell().EdgePoint(edge, 1.).value() - mid));
        const auto   body = Fillet(box, edge, 5.);
        const bool   tight = mid.x > 19. && mid.y > 19.;
        const double x = glm::radians(15.), y = glm::radians(27.);
        const auto   n =
            tight ? Point{-std::sin(y) * std::cos(x), -std::sin(x), std::cos(y) * std::cos(x)}
                  : glm::normalize(z + .25 * glm::normalize(mid));
        const auto u = glm::normalize(glm::cross(n, mid)), v = glm::cross(n, u);
        const auto origin = body.Centroid() + n;
        const auto parts  = SplitBody(body, {origin, u, v});
        Require(
            parts && parts->back_.size() == 1 && parts->front_.size() == 1, "first ruled split");
        for (double side : {-1., 1.}) {
            const auto& piece = side > 0. ? parts->front_[0] : parts->back_[0];
            std::string step;
            Require(SaveGeometry(piece, GeometryFormat::STEP, step), "save ruled STEP");
            const auto data = LoadGeometry(step, GeometryFormat::STEP);
            Require(data.bodies_.size() == 1, "load ruled STEP");
            const auto& source = data.bodies_[0];
            const auto  volume = source.Volume();
            const auto  center = source.Centroid();
            for (double width : {2., 3.}) {
                if (width == 3. && (!tight || side < 0.)) {
                    continue;
                }
                const auto level = origin + side * width * n;
                for (double sign : {-1., 1.}) {
                    const auto pair = SplitBody(source, {level, u, sign * v});
                    Require(
                        pair && pair->back_.size() == 1 && pair->front_.size() == 1, "recut count");
                    const auto&  a        = pair->back_[0];
                    const auto&  b        = pair->front_[0];
                    const auto&  strip    = side * sign > 0. ? a : b;
                    const double expected = width * area / glm::dot(z, n);
                    Require(
                        sign * glm::dot(a.Centroid() - level, n) < 0. &&
                            sign * glm::dot(b.Centroid() - level, n) > 0. &&
                            std::abs(strip.Volume() - expected) < 1.e-5 &&
                            std::abs(a.Volume() + b.Volume() - volume) < 1.e-5 &&
                            glm::length(
                                a.Volume() * (a.Centroid() - center) +
                                b.Volume() * (b.Centroid() - center)) < 1.e-7 * volume,
                        "recut mass");
                    const unsigned degree = width == 3. ? 8 : 2;
                    CheckEllipse(a, level, n, .75 * mid, z, degree);
                    CheckEllipse(b, level, n, .75 * mid, z, degree);
                    CheckEllipse(strip, origin, n, .75 * mid, z, degree);
                }
            }
            Require(
                source.Volume() == volume && source.Centroid() == center &&
                    source.Check(CheckLevel::ALL),
                "recut source");
        }
    }
}

/**
 * @brief Checks both cap motions and plane orientations, including cuts into the roll.
 */
void RoundedEdits() {
    const auto box  = Box(Point(40.), Point(-20.));
    const auto area = 1600. - 25. * (1. - std::numbers::pi / 4.);
    for (unsigned edge = 0; edge < 12; ++edge) {
        const auto body = Fillet(box, edge, 5.);
        Require(body && body.Shell().IsClosedManifold(), "rounded stock");
        unsigned caps = 0;
        for (std::size_t face = 0; face < body.Shell().faces_.size(); ++face) {
            const auto selection = std::array{face};
            const auto moved     = OffsetFaces(body, selection, -5.);
            if (moved) {
                ++caps;
                Require(
                    moved.Shell().IsClosedManifold() && moved.Check(CheckLevel::ALL) &&
                        std::abs(moved.Volume() - 35. * area) < 1.e-5,
                    "shortened cap");
                Require(!OffsetFaces(body, selection, -40.), "collapsed cap");
            }
        }
        Require(caps == 2, "cap count");
        for (int i = 0; i < 3; ++i) {
            Point u{}, v{}, origin{};
            u[(i + 1) % 3]   = 1.;
            v[(i + 2) % 3]   = -1.;
            origin[i]        = 3.;
            const auto split = SplitBody(body, {origin, u, v});
            Require(
                split && split->front_.size() == 1 && split->back_.size() == 1, "reverse split");
            const auto& front = split->front_.front();
            const auto& back  = split->back_.front();
            Require(
                front.Centroid()[i] < 3. && back.Centroid()[i] > 3. &&
                    front.Shell().IsClosedManifold() && back.Shell().IsClosedManifold() &&
                    std::abs(front.Volume() + back.Volume() - body.Volume()) < 1.e-5,
                "reverse orientation");
        }
        Require(std::abs(body.Volume() - 40. * area) < 1.e-5, "unchanged stock");
    }
}

/**
 * @brief Checks quarter ellipses with a 5000 to 1 axis ratio against analytic volume.
 */
void EccentricContacts() {
    for (double scale : {.1, 1., 10., 100.}) {
        const auto box   = Box(Point(40. * scale), Point(-20. * scale));
        const auto stock = HeldKernel::Hold(box).value();
        const auto pick  = std::array{box.Shell().EdgePoint(0, .5).value()};
        const auto exact = 64000. - .2 * (1. - std::numbers::pi / 4.);
        for (auto pair : {
                 glm::dvec2{  5., .001},
                 glm::dvec2{.001,   5.}
        }) {
            for (bool flip : {false, true}) {
                const auto result = HeldKernel::FilletTwoDistances(stock, pick, pair * scale, flip);
                Require(result && result->Native().Shell().IsClosedManifold(), "thin conic shell");
                const auto volume = result->Native().Volume() / (scale * scale * scale);
                Require(std::abs(volume - exact) < 1.e-5, "thin conic volume");
            }
        }
        Require(stock.Native().Volume() == box.Volume(), "source volume");
    }
}

/**
 * @brief Checks the disappearance of one or two complete side faces.
 */
void VanishingSides() {
    const std::array<Point, 1> pick{{{10., 0., 5.}}};
    for (double width : {10., 5.}) {
        const auto stock = HeldKernel::Hold(Box({20., width, 5.})).value();
        const auto g     = HeldKernel::FilletG2(stock, pick, 5.);
        const auto t     = HeldKernel::FilletTwoDistances(stock, pick, {5., 5.});
        Require(g && t, "coincident rail");
        Inspect(g->Native(), true, 1);
        Inspect(t->Native(), false, 1);
        const unsigned faces = width == 5. ? 5 : 6;
        Require(
            g->Native().Shell().faces_.size() == faces &&
                t->Native().Shell().faces_.size() == faces,
            "disappearing faces");
        Require(
            std::abs(
                t->Native().Volume() - stock.Native().Volume() +
                500. * (1. - std::numbers::pi / 4.)) < 1.e-8,
            "coincident contact area");
    }
}

/**
 * @brief Verifies that the general clipping path works on a nonrectangular prism.
 */
void Prism() {
    Region region;
    region.outer_ = {
        { 0.,  0.},
        {10.,  0.},
        {14.,  5.},
        { 7., 10.},
        { 0.,  6.}
    };
    const auto                 stock = HeldKernel::Hold(Extrude(region, 8.)).value();
    const std::array<Point, 1> pick{{{0., 0., 4.}}};
    const auto                 g = HeldKernel::FilletG2(stock, pick, 1.);
    const auto                 t = HeldKernel::FilletTwoDistances(stock, pick, {1., 2.});
    Require(g && t && g->Native().Check() && t->Native().Check(), "pentagonal prism");
    const double loss = 16. * (1. - std::numbers::pi / 4.);
    Require(
        std::abs(t->Native().Volume() - stock.Native().Volume() + loss) < 1.e-8,
        "prism conic volume");
}

/**
 * @brief Exports topology, volume, vertices and all tensor controls in U-major order.
 * @param body Successful native edit.
 */
void Emit(const Body& body) {
    const auto& shell = body.Shell();
    std::cout << "ok " << shell.vertices_.size() << ' ' << shell.edges_.size() << ' '
              << shell.faces_.size() << ' ' << body.Volume();
    for (auto p : shell.vertices_) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    for (const auto& s : shell.geometry_->surfaces_) {
        const auto* net = s.ControlNet();
        if (!net) {
            continue;
        }
        const auto& u = net->basis_[0];
        const auto& v = net->basis_[1];
        std::cout << ' ' << u.Degree() << ' ' << v.Degree() << ' ' << u.Count() << ' ' << v.Count();
        for (std::size_t i = 0; i < u.Count(); ++i) {
            for (std::size_t j = 0; j < v.Count(); ++j) {
                const auto& p = net->controls_[j * u.Count() + i];
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
            }
        }
    }
    std::cout << '\n';
}

/**
 * @brief Replays the request stream consumed by the independent native reference.
 * @return Zero when every input was complete.
 */
int Compare() {
    std::cout << std::setprecision(17);
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream row(line);
        char               kind;
        Point              size, p;
        double             a, b;
        int                flip;
        if (!(row >> kind >> size.x >> size.y >> size.z >> a >> b >> flip) ||
            (kind != 'G' && kind != 'T')) {
            return 1;
        }
        std::vector<Point> picks;
        while (row >> p.x) {
            if (!(row >> p.y >> p.z)) {
                return 1;
            }
            picks.push_back(p);
        }
        const auto stock = HeldKernel::Hold(Box(size)).value();
        const auto out   = kind == 'G'
                               ? HeldKernel::FilletG2(stock, picks, a)
                               : HeldKernel::FilletTwoDistances(stock, picks, {a, b}, flip != 0);
        if (out) {
            Inspect(out->Native(), kind == 'G', picks.size());
            Emit(out->Native());
        } else {
            std::cout << "rejected\n";
        }
    }
    return std::cin.eof() ? 0 : 1;
}
}

/**
 * @brief Runs closed-form checks and optionally replays an independent comparison stream.
 * @param argc Number of arguments.
 * @param argv Optional comparison mode.
 * @return Zero when all requested checks pass.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        return Compare();
    }
    const Point size{20., 10., 5.};
    const auto  stock = HeldKernel::Hold(Box(size)).value();
    for (int i = 0; i < 3; ++i) {
        for (int mask = 0; mask < 4; ++mask) {
            Point p{};
            p[i]           = .5 * size[i];
            p[(i + 1) % 3] = (mask & 1) ? size[(i + 1) % 3] : 0.;
            p[(i + 2) % 3] = (mask & 2) ? size[(i + 2) % 3] : 0.;
            Single(stock, p, size[i]);
        }
    }
    Selections(stock);
    RoundedEdits();
    ObliqueRollCuts();
    ReopenedCuts();
    RollCuts(Point(40.), Point(-20.), 5.);
    RollCuts({32., 48., 23.}, {11., -76., 8.}, 3.);
    EccentricContacts();
    VanishingSides();
    Prism();
    std::cout << "curvature fillets passed\n";
}
