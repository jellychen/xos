/**
 * @file solid-operation-compare.cc
 * @brief Checks retained edits and reports topology and physical properties.
 */

#include <solid/query/face-integrals.h>
#include <solid/solid.h>
#include <solid/topo/fillet-chart.h>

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
#include <utility>
#include <vector>

namespace {
using namespace XOS::TS::Solid;
using K     = HeldKernel;
using Point = glm::dvec3;
using Clock = std::chrono::steady_clock;

/**
 * @brief Enforces a release-mode assertion.
 * @param valid Test result.
 * @param reason Failure label.
 * @throws std::runtime_error On regression.
 */
void Require(bool valid, const char* reason) {
    if (!valid) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Exercises per-edge radii, refused picks and cancellation on an immutable box.
 */
void CheckRadii() {
    using Pick              = std::pair<Point, double>;
    const auto       box    = K::Hold(Box(Point(20.))).value();
    const auto&      source = box.Native().Shell();
    const Point      a(20., 10., 20.), b(10., 0., 20.), c(20., 10., 0.);
    const std::array picks{a, c};
    const std::array radii{1., 2.};
    const std::array pairs{
        Pick{a, 1.},
        Pick{c, 2.}
    };
    const auto first  = K::FilletRadii(box, pairs);
    const auto second = K::FilletEach(box, picks, radii);
    Require(
        first && second && first->Native().Check() && first->Native().Shell().IsClosedManifold() &&
            first->Native().Volume() == second->Native().Volume() &&
            first->Native().Shell().vertices_ == second->Native().Shell().vertices_,
        "paired radii");
    const double expected = 8000. - 20. * 5. * (1. - std::numbers::pi / 4.);
    Require(std::abs(first->Native().Volume() - expected) < 1.e-7, "independent strips");
    const std::array meeting{
        Pick{a, 1.},
        Pick{b, 1.}
    };
    const auto joint = K::FilletRadii(box, meeting);
    Require(
        joint && joint->Native().Check() && joint->Native().Shell().IsClosedManifold(),
        "equal mitre");
    const std::array duplicates{
        Pick{a, 1.},
        Pick{a, 2.}
    };
    const std::vector<Pick> excess(1001, {a, 1.});
    Require(
        !K::FilletRadii(box, {}) && !K::FilletRadii(box, duplicates) &&
            !K::FilletRadii(box, excess),
        "invalid selection");
    for (const auto& edge : {
             Pick{          a,       0.},
             Pick{          a,    1.e-6},
             Pick{          a,     1.e6},
             Pick{          a,      -1.},
             Pick{          a,      NAN},
             Pick{          a, INFINITY},
             Pick{ Point(NAN),       1.},
             Pick{Point(500.),       1.}
    }) {
        Require(!K::FilletRadii(box, std::span(&edge, 1)), "invalid radius or point");
    }
    {
        const auto      token = CancelToken::AfterPolls(0);
        const WorkScope scope(token);
        Require(!K::FilletRadii(box, pairs), "cancelled fillet");
    }
    Require(
        &source == &box.Native().Shell() && box.Native().Volume() == 8000. &&
            source.vertices_.size() == 8 && source.edges_.size() == 12 && box.Native().Check(),
        "changed stock");
}

/**
 * @brief Checks normalized display coordinates, shared trim orientation and record lifetimes.
 * @param original Edited periodic solid.
 */
void CheckTurn(const Body& original) {
    const auto& s = original.Shell();
    Require(original && original.Check() && s.IsClosedManifold(), "periodic shell");
    Require(original.Bounds() && original.Inertia(), "periodic moments");
    const auto mesh = original.Triangulate(.035);
    Require(mesh && mesh.triangle_faces_.size() == mesh.triangles_.size(), "periodic mesh");
    const auto&           g = *s.geometry_;
    std::vector<unsigned> seen(s.faces_.size());
    unsigned              seams = 0, rings = 0;
    for (std::size_t i = 0; i < s.edges_.size(); ++i) {
        const auto v = original.EdgeVertices(i).value(), f = original.EdgeFaces(i).value();
        if (f.x == f.y) {
            ++seams;
            Require(
                v.x != v.y && g.sides_[s.edges_[i].x] + g.sides_[s.edges_[i].y] == 5,
                "paired seam");
        } else {
            ++rings;
            Require(
                v.x == v.y && glm::distance(*s.EdgePoint(i, 0.), *s.EdgePoint(i, .5)) > 1.e-6,
                "closed circle");
        }
        for (unsigned j = 0; j <= 32; ++j) {
            const double x = j / 32.;
            const auto   p = s.EdgePoint(i, x).value();
            for (auto h : {s.edges_[i].x, s.edges_[i].y}) {
                const auto uv = s.TrimPoint(h, h == s.edges_[i].x ? x : 1. - x).value();
                const auto q  = s.FacePoint(s.loops_[s.uses_[h].loop_].face_, uv).value();
                Require(glm::distance(p, q) < 1.e-9, "periodic trim agreement");
            }
        }
    }
    Require(seams + 2 == s.faces_.size() && rings == s.vertices_.size(), "wall and rim count");
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto face = mesh.triangle_faces_[i];
        ++seen.at(face);
        const auto* net = g.surfaces_[face].ControlNet();
        if (!net) {
            continue;
        }
        const auto tri = mesh.triangles_[i];
        for (auto j : {tri.x, tri.y, tri.z}) {
            const auto uv = mesh.uvs_.at(j);
            const auto v  = net->basis_[1].Range();
            const auto p =
                s.FacePoint(face, {4. * uv.x, std::lerp(v.x, v.y, double(uv.y))}).value();
            Require(glm::distance(p, Point(mesh.positions_[j])) < 1.e-5, "periodic display UV");
        }
    }
    double area = 0.;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        Require(seen[i] > 0, "missing periodic face");
        area += original.FaceArea(i).value();
    }
    Require(std::abs(area - original.Area()) < 1.e-8, "periodic area");
    const auto held   = K::Hold(original).value();
    const auto record = held.Export();
    auto       bad    = record;
    bad.shell_.uses_[0].next_ ^= 1;
    Require(!K::Import(bad), "changed ring");
    bad = record;
    bad.shell_.vertices_[0].y += .001;
    Require(!K::Import(bad), "changed station");
    bad                  = record;
    auto geometry        = std::make_shared<TrimGeometry>(g);
    bad.shell_.geometry_ = geometry;
    Require(bool(K::Import(bad)), "detached immutable tables");
    geometry->reversed_.front() ^= 1;
    Require(!K::Import(bad), "reversed periodic face");
    geometry->reversed_.front() ^= 1;
    geometry->surfaces_[0] = {};
    Require(!K::Import(bad), "missing support");
    const auto restored = K::Import(record);
    Require(
        restored && restored->body_.Native().Shell().edges_ == s.edges_ &&
            &restored->body_.Native().Shell() != &s &&
            restored->body_.Native().Volume() == original.Volume(),
        "restored periodic shell");
}

/**
 * @brief Exercises both meridian directions, bore walls and detached record reconstruction.
 */
void CheckTurns() {
    const auto                       shaft = Cylinder(4., 7.);
    const std::array<std::size_t, 2> ends{0, 2};
    CheckTurn(Fillet(shaft, ends, .375));
    CheckTurn(Chamfer(shaft, ends, .375));
    CheckTurn(Chamfer(Tube(4., 2., 6.), 2, .25));
    CheckTurn(Fillet(Tube(4., 2., 6.), 2, .25));
    const auto      z = glm::normalize(Point(1., 2., 3.));
    const auto      u = glm::normalize(Point(-2., 1., 0.));
    const PlaneForm frame{
        {5., -7., 3.},
        u, glm::cross(z, u)
    };
    CheckTurn(Chamfer(Frustum(3., 4., 6., frame), 0, .25));
    CheckTurn(Fillet(Cylinder(4., 6., frame), 0, .25));
    const auto record   = K::Hold(Fillet(shaft, 0, .75)).value().Export();
    const auto restored = K::Import(record);
    Require(restored && restored->body_.Check(), "record after owner release");
}

/**
 * @brief Checks open strings, picked exclusions, duplicate seeds and terminal closed rings.
 */
void CheckChains() {
    const auto      box     = K::Hold(Box(Point(8.))).value();
    const auto      rounded = K::Fillet(box, std::array{Point(0., 0., 4.)}, 1.).value();
    const auto&     b       = rounded.Native();
    const auto      count   = b.Counts().edges_;
    const BodyQuery query(b);
    const auto      nan = std::numeric_limits<double>::quiet_NaN();
    Require(
        !query.TangentEdgeString(count, .5) && !query.TangentEdgeString(0, nan) &&
            !query.TangentEdgeString(0, 90.) && !rounded.EdgeChain({}) &&
            !rounded.EdgeChain(std::array{count}) &&
            !rounded.EdgeChain(std::array<std::size_t, 1>{0}, std::array{count}) &&
            !rounded.EdgeChain(std::array<std::size_t, 1>{0}, {}, {0., .01, true}),
        "invalid chain input");
    unsigned expanded = 0;
    for (std::size_t seed = 0; seed < count; ++seed) {
        const auto path = query.TangentEdgeString(seed, .5).value();
        if (path.size() == 1) {
            continue;
        }
        ++expanded;
        Require(path.size() == 3, "open chain size");
        const auto a = path[0].first, m = path[1].first, c = path[2].first;
        const auto blocked = rounded.EdgeChain(std::array{a, a}, std::array{m});
        Require(blocked && *blocked == std::vector<std::size_t>{a}, "passed-over edge");
        const auto batch = rounded.EdgeChain(std::array{a, c, a}, {}, {.01, .01, true});
        Require(batch && *batch == std::vector<std::size_t>{a, c, m}, "seed order");
        const auto backwards = rounded.EdgeChain(std::array{c});
        Require(
            backwards && *backwards == std::vector<std::size_t>{c, m, a}, "walk from last edge");
    }
    Require(expanded == 6, "both ends");
    const auto      periodic = Fillet(Cylinder(4., 6.), 0, .5);
    const BodyQuery closed(periodic);
    for (std::size_t e = 0; e < periodic.Counts().edges_; ++e) {
        const auto ends = periodic.EdgeVertices(e).value();
        if (ends.x == ends.y) {
            const auto path = closed.TangentEdgeString(e, .5);
            Require(
                path && path->size() == 1 && path->front() == OrientedEdge(e, true), "closed seed");
        }
    }
}

/**
 * @brief Exercises contact rejection, retained identity and both ends of a bore.
 */
void Check() {
    const auto       source = K::Hold(Box(Point(1.))).value();
    const auto*      shell  = &source.Native().Shell();
    const std::array picks{Point(0., 0., .5)};
    const auto       nan = std::numeric_limits<double>::quiet_NaN();
    Require(
        !K::UnionAll({}) && !K::Fillet(source, {}, .1) && !K::Fillet(source, picks, nan) &&
            !K::FilletEach(source, picks, {}) && !K::Chamfer(source, std::array{Point(10.)}, .1) &&
            !K::Chamfer(source, std::array{Point(nan)}, .1) &&
            !K::Fillet(source, std::array{picks[0], picks[0]}, .1) &&
            !K::ChamferSides(source, picks, .1, BlendKind::ROUND, .1),
        "invalid edits");
    const auto empty = K::Boolean(source, source, BoolOp::CUT);
    Require(empty && empty->empty(), "empty difference");
    for (double z : {0., 1.}) {
        const auto other = K::Hold(Box(Point(1.), {1., 1., z})).value();
        Require(
            !K::Boolean(source, other, BoolOp::UNION) && !K::UnionAll(std::array{source, other}),
            "point or edge contact");
    }
    const auto       block = K::Hold(Box(Point(10.))).value();
    const std::array corner{Point(5., 0., 0.), Point(0., 5., 0.), Point(0., 0., 5.)};
    const auto       capped = K::Chamfer(block, corner, 1.);
    Require(
        capped && capped->Native().Shell().faces_.size() == 10 &&
            std::abs(capped->Native().Volume() - (1000. - 3. * 9. * .5 - 5. / 6.)) < 1.e-10 &&
            capped->Native().Triangulate(.02),
        "three chamfers share one planar cap");
    BodyHistory history;
    Require(
        history.Commit(block.Native()) && history.Commit(capped->Native()) && history.Undo() &&
            &history.Current().Shell() == &block.Native().Shell() &&
            !K::Chamfer(block, corner, nan) && history.Redo() &&
            &history.Current().Shell() == &capped->Native().Shell(),
        "chamfer history");
    const auto apart = K::Hold(Box(Point(1.), {4., 1., 0.})).value();
    auto       pair  = K::UnionAll(std::array{apart, source});
    Require(
        pair && pair->size() == 2 && &pair->front().Native().Shell() == &apart.Native().Shell() &&
            &pair->back().Native().Shell() == shell,
        "retained order");
    const auto tube = K::Hold(Tube(4., 2., 6.)).value();
    for (bool bore : {false, true}) {
        for (double sign : {-1., 1.}) {
            const auto r = bore ? 2. : 4.;
            EndChamfer end{
                {0., 0., sign > 0. ? 6. : 0.},
                {0., 0.,                sign},
                r, .5, .75, bore, 6.
            };
            auto         edit = K::ChamferEnd(tube, end);
            const double loss = std::numbers::pi * .5 * .75 * (r + (bore ? 1. : -1.) / 6.);
            Require(
                edit && std::abs(tube.Native().Volume() - edit->Native().Volume() - loss) < 1.e-8 &&
                    edit->Native().Triangulate(.05),
                "tube end");
            CheckTurn(edit->Native());
            end.axis_.z = -sign;
            Require(!K::ChamferEnd(tube, end), "wrong end");
        }
    }
    Require(
        &source.Native().Shell() == shell && source.Native().Volume() == 1. &&
            source.Native().Check(),
        "source unchanged");
}

/**
 * @brief Reads a bounded spline space from the isolated input stream.
 * @param degree Degree of the emitted support or trim.
 * @param count Number of basis functions.
 * @return Original knot vector without reparameterization.
 */
Basis ReadSpace(unsigned degree, unsigned count) {
    Require(
        degree <= Basis::MaxDegree() && count > degree && count <= Basis::MaxKnots(),
        "invalid space size");
    std::vector<double> knots(count + degree + 1);
    for (auto& t : knots) {
        Require(bool(std::cin >> t), "short knot vector");
    }
    auto space = Basis::Adopt(degree, std::move(knots));
    Require(bool(space), "invalid spline space");
    return std::move(*space);
}

/**
 * @brief Reads weighted control points in their original storage order.
 * @param count Number of controls from the validated spline space.
 * @return Homogeneous coordinates without projection or normalization.
 */
std::vector<glm::dvec4> ReadControls(unsigned count) {
    std::vector<glm::dvec4> controls(count);
    for (auto& p : controls) {
        Require(bool(std::cin >> p.x >> p.y >> p.z >> p.w), "short control polygon");
    }
    return controls;
}

/**
 * @brief Integrates an exported reference face without invoking any local fillet operation.
 * @param count Number of oriented trim curves on this support.
 * @param groups Replay all valid selections and invalid mask controls.
 */
void IntegrateSupport(unsigned count, bool groups) {
    bool   reversed;
    double minimum, estimate, distance;
    Require(
        (count == 4 || count == 5) && bool(std::cin >> reversed >> minimum >> estimate >> distance),
        "expected one quarter cylinder");
    Tensor net{
        {ReadSpace(2, 3), ReadSpace(1, 2)},
        ReadControls(6)
    };
    const auto support = Surface::Nurbs(std::move(net));
    Require(bool(support), "bad cylinder support");
    std::vector<Curve> loop;
    loop.reserve(count);
    for (unsigned j = 0; j < count; ++j) {
        unsigned degree, n;
        Require(bool(std::cin >> degree >> n), "missing curve size");
        auto space = ReadSpace(degree, n);
        auto curve = Curve::Adopt(std::move(space), ReadControls(n));
        Require(bool(curve), "bad native trim");
        loop.push_back(std::move(*curve));
    }
    const auto write = [](const std::optional<FaceIntegrals>& face) {
        std::cout << int(bool(face)) << ' ';
        if (!face) {
            return;
        }
        std::cout << face->area_ << ' ' << face->volume_;
        for (const auto& m : face->moments_) {
            std::cout << ' ' << m.x << ' ' << m.y << ' ' << m.z;
        }
        std::cout << ' ';
    };
    std::cout << count << ' ';
    if (!groups) {
        write(FaceIntegrals::Compute(support, loop, minimum, estimate, {}, distance, reversed));
        return;
    }
    for (unsigned mask = 0; mask <= 65; ++mask) {
        std::cout << mask << ' ';
        write(FaceIntegrals::ComputeSelected(
            static_cast<FaceProperty>(mask),
            support,
            loop,
            minimum,
            estimate,
            {},
            distance,
            reversed));
    }
}

/**
 * @brief Emits the two rational supports, their directed UV cubics and individual moments.
 * @param body Finished fillet pair on an axis-aligned stock box.
 */
void MitreCharts(const Body& body) {
    const auto& shell = body.Shell();
    Require(body.Check() && shell.IsClosedManifold(), "invalid mitre");
    auto lo = shell.vertices_.front(), hi = lo;
    for (auto p : shell.vertices_) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const auto   extent = hi - lo;
    const double side   = std::max({extent.x, extent.y, extent.z});
    const double epsilon =
        std::max(1.e-11 * glm::length(extent), 2.e-14 * std::max(glm::length(lo), glm::length(hi)));
    Require(lo == Point(0.), "expected world-zero stock");
    unsigned count = 0;
    for (unsigned i = 0; i < shell.faces_.size(); ++i) {
        const auto shared = Detail::FilletChart::SharedUse(shell, i, epsilon);
        if (!shared) {
            continue;
        }
        const auto chart = Detail::FilletChart::Create(shell, *shared);
        Require(bool(chart), "failed UV drop");
        const auto& net   = *chart->support_.ControlNet();
        const auto& curve = chart->boundary_.front();
        Require(net.controls_.size() == 6 && curve.Space().Degree() == 3, "invalid fillet chart");
        std::cout << chart->boundary_.size() << ' ' << chart->minimum_v_ << ' '
                  << net.basis_[1].Range().y;
        const auto write = [](auto p) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
        };
        for (auto p : net.controls_) {
            write(p);
        }
        std::cout << ' ' << curve.Controls().size();
        for (double t : curve.Space().Knots()) {
            std::cout << ' ' << t;
        }
        for (auto p : curve.Controls()) {
            write(p);
        }
        const auto face = FaceIntegrals::Compute(
            chart->support_, chart->boundary_, chart->minimum_v_, side * side / 100.);
        Require(face && body.FaceArea(i) == face->area_, "cached fillet area mismatch");
        std::cout << ' ' << face->area_ << ' ' << face->volume_;
        for (auto m : face->moments_) {
            std::cout << ' ' << m.x << ' ' << m.y << ' ' << m.z;
        }
        std::cout << ' ';
        ++count;
    }
    Require(count == 2, "expected two fillet charts");
    std::cout << '\n';
}

/**
 * @brief Prints aggregate incidence and first moments across detached components.
 * @param parts Validated output handles.
 * @param kind Fixture family for additional edge and loop measurements.
 * @param mitre Include the full directed graph and cubic intersection.
 */
void Print(std::span<const HeldBody> parts, int kind = -1, bool mitre = false) {
    if (parts.empty()) {
        std::cout << "empty\n";
        return;
    }
    Point       moment{};
    double      area = 0., volume = 0.;
    std::size_t v = 0, e = 0, f = 0;
    for (const auto& held : parts) {
        const auto& b = held.Native();
        const auto& s = b.Shell();
        Require(s.IsClosedManifold() && b.Check() && b.Volume() > 0., "invalid output");
        v += s.vertices_.size();
        e += s.edges_.size();
        f += s.faces_.size();
        area += b.Area();
        volume += b.Volume();
        moment += b.Centroid() * b.Volume();
    }
    const auto c = moment / volume;
    std::cout << v << ' ' << e << ' ' << f << ' ' << area << ' ' << volume << ' ' << c.x << ' '
              << c.y << ' ' << c.z << ' ' << parts.size();
    if (mitre || kind == 6 || kind == 7) {
        const auto& shell = parts.front().Native().Shell();
        for (auto p : shell.vertices_) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        for (auto edge : shell.edges_) {
            std::cout << ' ' << shell.uses_[edge.x].vertex_ << ' ' << shell.uses_[edge.y].vertex_;
        }
        for (const auto& loop : shell.loops_) {
            std::cout << ' ' << loop.size_;
            for (auto h = loop.first_; h < loop.first_ + loop.size_; ++h) {
                const auto e = shell.uses_[h].edge_;
                std::cout << ' ' << (shell.edges_[e].x == h ? 1 : -1) * (int(e) + 1);
            }
        }
        if (mitre) {
            unsigned count = 0;
            for (const auto& curve : shell.geometry_->curves_) {
                if (curve && curve->Space().Degree() == 3) {
                    ++count;
                    std::cout << ' ' << curve->Controls().size();
                    for (double t : curve->Space().Knots()) {
                        std::cout << ' ' << t;
                    }
                    for (auto p : curve->Controls()) {
                        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
                    }
                }
            }
            Require(count == 1, "expected one cubic mitre");
        }
    }
    if (kind == 0) {
        for (const auto& held : parts) {
            const auto& shell = held.Native().Shell();
            for (auto edge : shell.edges_) {
                for (auto h : {edge.x, edge.y}) {
                    const auto p = shell.vertices_[shell.uses_[h].vertex_];
                    std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
                }
            }
        }
    }
    std::cout << '\n';
}

/**
 * @brief Emits every seed's ordered string and the retained walk by local edge number.
 * @param body Independently constructed test result.
 */
void Chains(const HeldBody& body) {
    const auto&     b     = body.Native();
    const auto&     shell = b.Shell();
    const BodyQuery query(b);
    std::cout << shell.edges_.size();
    for (const auto e : shell.edges_) {
        for (auto h : {e.x, e.y}) {
            const auto p = shell.vertices_[shell.uses_[h].vertex_];
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
        const auto string = query.TangentEdgeString(i, .5);
        Require(string.has_value(), "string evaluation");
        std::cout << ' ' << string->size();
        for (auto [id, same] : *string) {
            std::cout << ' ' << (same ? 1 : -1) * (int(id) + 1);
        }
        const auto members = body.EdgeChain(std::span(&i, 1));
        Require(members.has_value(), "chain evaluation");
        std::cout << ' ' << members->size();
        for (auto id : *members) {
            std::cout << ' ' << id;
        }
    }
    std::cout << '\n';
}

/**
 * @brief Samples each chamfer wall on a unit grid in its native parameter box.
 * @param body Cylindrical stock after one or two end chamfers.
 */
void Profiles(const Body& body) {
    const auto& shell = body.Shell();
    Require(shell.geometry_ && shell.geometry_->turn_, "missing periodic geometry");
    for (std::size_t i = 0; i < shell.faces_.size(); ++i) {
        const auto loop = body.FaceEdges(i);
        if (loop.size() != 4) {
            continue;
        }
        const auto a = shell.vertices_.at(loop[0].vertex_);
        const auto b = shell.vertices_.at(loop[3].vertex_);
        if (std::abs(std::hypot(a.x, a.y) - std::hypot(b.x, b.y)) <= 1.e-8) {
            continue;
        }
        const auto& wall = shell.geometry_->surfaces_.at(i);
        const auto  u    = wall.Domain().range_[0].value();
        const auto  v    = wall.Domain().range_[1].value();
        for (int j = 0; j <= 128; ++j) {
            for (int k = 0; k <= 8; ++k) {
                const auto p =
                    wall.Point(std::lerp(u.x, u.y, j / 128.), std::lerp(v.x, v.y, k / 8.)).value();
                std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ';
            }
        }
    }
    std::cout << '\n';
}

/**
 * @brief Evaluates one retained operation with input construction excluded.
 * @param kind Operation family.
 * @param elapsed Time spent inside the public interface.
 * @param mode Optional paired radii, tangent or chamfer profile comparison.
 */
void Trial(int kind, Clock::duration& elapsed, std::string_view mode) {
    std::size_t n;
    if (kind >= 10 && kind <= 13) {
        std::cin >> n;
        std::vector<HeldBody> boxes;
        boxes.reserve(n);
        for (std::size_t j = 0; j < n; ++j) {
            Point p, s;
            std::cin >> p.x >> p.y >> p.z >> s.x >> s.y >> s.z;
            boxes.push_back(K::Hold(Box(s, p)).value());
        }
        const auto start = Clock::now();
        auto       parts = kind == 10
                               ? K::UnionAll(boxes)
                               : K::Boolean(boxes.at(0), boxes.at(1), static_cast<BoolOp>(kind - 11));
        elapsed += Clock::now() - start;
        if (parts) {
            Print(*parts);
        } else {
            std::cout << "refused\n";
        }
        return;
    }
    std::optional<HeldBody> result;
    if (kind == 14) {
        double r, h, d, t, s;
        std::cin >> r >> h >> d >> t >> s;
        const auto b     = K::Hold(Cylinder(r, h)).value();
        const auto start = Clock::now();
        result           = K::ChamferEnd(
            b,
            {
                {0., 0., s > 0. ? h : 0.},
                {0., 0.,               s},
                r, d, t, false, h
        });
        elapsed += Clock::now() - start;
    } else {
        Point  dims;
        double d, other;
        std::cin >> dims.x >> dims.y >> dims.z >> d >> other >> n;
        std::vector<Point>  points(n);
        std::vector<double> sizes(n);
        for (std::size_t i = 0; i < n; ++i) {
            auto& p = points[i];
            std::cin >> p.x >> p.y >> p.z >> sizes[i];
        }
        const auto b =
            K::Hold(kind == 6 || kind == 7 ? Cylinder(dims.x, dims.z) : Box(dims)).value();
        const auto start = Clock::now();
        switch (kind) {
        case 0: result = K::Chamfer(b, points, d); break;
        case 6:
            if (mode == "--analytic-rims") {
                std::vector<std::size_t> selected;
                for (const auto& p : points) {
                    const auto  count = b.Native().Shell().edges_.size();
                    std::size_t index = count;
                    for (std::size_t i = 0; i < count; ++i) {
                        const auto pair = b.Native().EdgeFaces(i).value();
                        if (std::min(pair.x, pair.y) == (p.z > 0. ? 1u : 0u)) {
                            index = i;
                            break;
                        }
                    }
                    Require(index < count, "missing analytic rim");
                    selected.push_back(index);
                }
                result = K::Hold(Chamfer(b.Native(), selected, d));
            } else {
                result = K::Chamfer(b, points, d);
            }
            break;
        case 1:
        case 7: result = K::Fillet(b, points, d); break;
        case 2: result = K::FilletChord(b, points, d); break;
        case 5:
            if (mode == "--radii" || mode == "--mitres") {
                std::vector<std::pair<Point, double>> pairs;
                pairs.reserve(n);
                for (std::size_t i = 0; i < n; ++i) {
                    pairs.emplace_back(points[i], sizes[i]);
                }
                result = K::FilletRadii(b, pairs);
            } else {
                result = K::FilletEach(b, points, sizes);
            }
            break;
        default:
            result = K::ChamferSides(
                b,
                points,
                d,
                kind == 4 || kind == 8 ? BlendKind::ANGLE : BlendKind::DISTANCES,
                other,
                kind >= 8);
            break;
        }
        elapsed += Clock::now() - start;
    }
    if (result && mode == "--mitre-charts") {
        MitreCharts(result->Native());
    } else if (result && mode == "--profiles") {
        Profiles(result->Native());
    } else if (result && mode == "--chains") {
        Chains(*result);
    } else if (result) {
        Print(
            std::span(&*result, 1),
            kind,
            kind == 5 && (mode == "--mitres" || mode == "--mitres-each"));
    } else {
        std::cout << "refused\n";
    }
}
}

/**
 * @brief Runs fixed safeguards before reading reproducible operation cases.
 * @param argc Argument count.
 * @param argv Optional tangent or chamfer profile comparison.
 * @return Nonzero on truncated input.
 */
int main(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    Check();
    CheckRadii();
    CheckTurns();
    CheckChains();
    std::cout << std::setprecision(17);
    Clock::duration elapsed{};
    int             id, kind;
    while (std::cin >> id >> kind) {
        std::cout << id << ' ';
        if (mode == "--integrate-mitres" || mode == "--integrate-groups") {
            IntegrateSupport(kind, mode == "--integrate-groups");
            Require(bool(std::cin >> kind), "missing second cylinder");
            IntegrateSupport(kind, mode == "--integrate-groups");
            std::cout << '\n';
        } else {
            Trial(kind, elapsed, mode);
        }
        if (!std::cin) {
            return 2;
        }
    }
    std::cerr << "operation_ns "
              << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    return 0;
}
