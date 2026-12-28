/**
 * @file mesh-round-verify.cc
 * @brief Audits reconstructed shells, source distances, periodic walls and rendered incidence.
 */

#include "solid/construct/extrude.h"
#include "solid/mesh/fit.h"
#include "solid/query/body-query.h"
#include "solid/query/sweep-profile.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <map>
#include <numbers>
#include <numeric>
#include <set>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace XOS::TS::Solid;
using Point    = glm::dvec3;
using Triangle = glm::uvec3;

/**
 * @brief Preserves all regression checks in release builds.
 * @param condition Invariant to test.
 * @param where Location of the failed invariant.
 */
void Check(bool condition, std::source_location where = std::source_location::current()) {
    if (!condition) {
        throw std::runtime_error("round wall check at line " + std::to_string(where.line()));
    }
}

/**
 * @brief Checks the rendered edge uses and links of welded vertices independently.
 * @param body Source solid with one closed shell.
 * @param chi Euler characteristic from its trimmed faces.
 * @return Relative signed volume error of the display tessellation.
 */
double Render(const Body& body, int chi) {
    const auto mesh = body.Triangulate(.005, body.Centroid());
    Check(
        mesh && mesh.weld_.size() == mesh.positions_.size() && mesh.deviation_ >= 0. &&
        mesh.deviation_ <= .005 && !mesh.triangles_.empty());
    const auto labels = body.Shell().geometry_ ? std::span<const unsigned>(mesh.triangle_faces_)
                                               : body.TriangleFaces();
    Check(mesh.triangles_.size() == labels.size());
    std::map<unsigned, std::map<unsigned, unsigned>> links;
    double                                           volume = 0.;
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        Check(labels[i] < body.Shell().faces_.size());
        auto t = mesh.triangles_[i];
        for (unsigned j = 0; j < 3; ++j) {
            Check(t[j] < mesh.positions_.size());
        }
        const Point a = mesh.positions_[t.x], b = mesh.positions_[t.y], c = mesh.positions_[t.z];
        Check(glm::length(glm::cross(b - a, c - a)) > 0.);
        volume += glm::dot(a, glm::cross(b, c)) / 6.;
        for (unsigned j = 0; j < 3; ++j) {
            t[j] = mesh.weld_[t[j]];
            Check(t[j] < mesh.positions_.size());
        }
        Check(t.x != t.y && t.x != t.z && t.y != t.z);
        for (unsigned j = 0; j < 3; ++j) {
            Check(links[t[j]].emplace(t[(j + 1) % 3], t[(j + 2) % 3]).second);
        }
    }
    for (const auto& [vertex, cycle] : links) {
        Check(cycle.size() >= 3);
        auto        next = cycle.begin()->first;
        std::size_t seen = 0;
        do {
            Check(++seen <= cycle.size());
            Check(links.at(next).contains(vertex));
            next = cycle.at(next);
        } while (next != cycle.begin()->first);
        Check(seen == cycle.size());
    }
    // Closed links alone also admit several disjoint closed components.
    std::set<unsigned>    connected;
    std::vector<unsigned> pending{links.begin()->first};
    while (!pending.empty()) {
        const auto v = pending.back();
        pending.pop_back();
        if (connected.insert(v).second) {
            for (const auto& edge : links.at(v)) {
                pending.push_back(edge.first);
            }
        }
    }
    Check(connected.size() == links.size());
    Check(2 * int(links.size()) - int(mesh.triangles_.size()) == 2 * chi);
    const auto error = std::abs(volume / body.Volume() - 1.);
    Check(error < .01);
    return error;
}

/**
 * @brief Verifies wall geometry, trim membership, ray intersections and material side.
 * @param body Reconstructed circular extrusion.
 * @param outer Radius of the exterior.
 * @param inner Radius of the bore or zero.
 * @param height Total length between planar caps.
 * @param frame Known generating frame.
 * @return Largest positional error of the probed sections.
 */
double
Sections(const Body& body, double outer, double inner, double height, const PlaneForm& frame) {
    const BodyQuery query(body);
    const auto&     shell = body.Shell();
    const auto      z     = glm::cross(frame.du_, frame.dv_);
    double          gap   = 0.;
    for (int level = 1; level < 4; ++level) {
        const auto center = frame.origin_ + z * (height * level * .25);
        for (int i = 0; i < 32; ++i) {
            const auto angle  = i * std::numbers::pi / 16.;
            const auto radial = frame.du_ * std::cos(angle) + frame.dv_ * std::sin(angle);
            const auto hits   = query.Ray(center + (outer + 1.) * radial, -radial, 1e-8);
            Check(hits && !hits->empty());
            std::vector<double> distances;
            for (const auto& hit : *hits) {
                if (!distances.empty() && std::abs(hit.distance_ - distances.back()) < 1e-8) {
                    continue;
                }
                distances.push_back(hit.distance_);
                const double r    = glm::distance(hit.point_, center);
                const bool   bore = inner > 0. && r < .5 * (outer + inner);
                gap               = std::max(gap, std::abs(r - (bore ? inner : outer)));
                const auto uv     = query.FaceUV(hit.face_, hit.point_, 1e-8);
                Check(uv.has_value());
                const auto point = query.FaceSurface(hit.face_).Point(uv->x, uv->y);
                Check(point.has_value());
                gap               = std::max(gap, glm::distance(*point, hit.point_));
                const auto normal = query.FaceNormal(hit.face_, *uv);
                Check(
                    normal &&
                    glm::dot(*normal, hit.point_ - center) * (bore ? -1. : 1.) > r * (1. - 1e-9));
                Check(query.Contains(hit.face_, hit.point_, 1e-8).value());
            }
            Check(distances.size() == (inner > 0. ? 4u : 2u));
            Check(
                std::abs(distances.front() - 1.) < 1e-8 &&
                std::abs(distances.back() - (1. + 2. * outer)) < 1e-8);
            if (inner > 0.) {
                Check(
                    std::abs(distances[1] - (1. + outer - inner)) < 1e-8 &&
                    std::abs(distances[2] - (1. + outer + inner)) < 1e-8);
            }
            for (auto radius : {outer + .01, outer - .01, inner + .01, inner - .01}) {
                const auto test   = query.Classify(center + radius * radial);
                const bool inside = std::abs(radius) < outer && std::abs(radius) > inner;
                Check(
                    test && test->location_ == (inside ? PointClass::INSIDE : PointClass::OUTSIDE));
            }
        }
    }
    unsigned rims = 0, seams = 0;
    for (std::size_t edge = 0; edge < shell.edges_.size(); ++edge) {
        const auto ends  = body.EdgeVertices(edge).value();
        const auto faces = body.EdgeFaces(edge).value();
        rims += ends.x == ends.y;
        seams += faces.x == faces.y;
        Check(ends.x != ends.y || faces.x != faces.y);
    }
    if (shell.geometry_->turn_) {
        Check(seams == (inner > 0. ? 2u : 1u) && rims == 2 * seams);
    } else {
        Check(!seams && !rims);
    }
    Check(gap < 1e-8);
    return gap;
}

/**
 * @brief Also exercises the regular sectors and verified periodic turns away from world Z.
 */
void Tilted() {
    const auto frame = PlaneForm{
        { 12., -17., 4.},
        {  .6,   .8, 0.},
        {-.64,  .48, .6}
    };
    for (double r : {0., 2.}) {
        const std::array profile{
            glm::dvec2{ r,  0.},
            glm::dvec2{4.,  0.},
            glm::dvec2{4., 15.},
            glm::dvec2{ r, 15.}
        };
        for (const auto& body :
             {Detail::PeriodicTurn::Create(profile, frame),
              r > 0. ? Tube(4., r, 15., frame) : Cylinder(4., 15., frame)}) {
            Check(body && body.Check(CheckLevel::ALL));
            Sections(body, 4., r, 15., frame);
            Render(body, r > 0. ? 0 : 2);
        }
    }
    const std::array taper{
        glm::dvec2{0.,  0.},
        glm::dvec2{4.,  0.},
        glm::dvec2{3., 15.},
        glm::dvec2{0., 15.}
    };
    const auto cone = Detail::PeriodicTurn::Create(taper, frame);
    Check(cone && !Detail::ReadCompleteRoundProfile(cone) && !Detail::SweepQuery::Read(cone));

    const Point      x{2., 0., 0.}, z{0., 0., 1.};
    const std::array arc{
        Curve::Arc({}, x, z, std::numbers::pi).value(), Curve::Line(-x, x).value()};
    const auto oblique = Extrude(arc, Point{1., 0., 4.});
    Check(oblique && !Detail::SweepQuery::Read(oblique));
}

/**
 * @brief Checks both material sides and the nearest face of every retained curved wall.
 * @param body One closed component of an analytic sweep.
 */
void ProbeWalls(const Body& body) {
    const BodyQuery query(body);
    for (std::size_t f = 0; f < body.Shell().faces_.size(); ++f) {
        const auto surface = query.FaceSurface(f);
        if (!surface.ControlNet()) {
            continue;
        }
        const auto&      range = surface.Domain().range_;
        const auto       u = range[0].value(), v = range[1].value();
        const std::array selected{f};
        for (int i = 1; i < 16; ++i) {
            const glm::dvec2 uv{std::lerp(u.x, u.y, i / 16.), std::lerp(v.x, v.y, .5)};
            const auto       p      = surface.Point(uv.x, uv.y).value();
            const auto       normal = query.FaceNormal(f, uv).value();
            const auto       at     = query.Classify(p).value();
            Check(at.location_ == PointClass::ON_BOUNDARY && at.face_ == f);
            for (double offset : {-.001, .001}) {
                const auto q              = p + normal * offset;
                const auto classification = query.Classify(q).value();
                Check(
                    classification.location_ ==
                    (offset > 0. ? PointClass::OUTSIDE : PointClass::INSIDE));
                const auto nearest = query.ClosestToPoint(q, selected).value();
                Check(
                    glm::distance(nearest.first, p) < 1e-8 &&
                    std::abs(nearest.second - std::abs(offset)) < 1e-8);
            }
        }
    }
}

/**
 * @brief Audits source vertices and face interiors against all reconstructed trimmed faces.
 * @param fit Final material shells.
 * @param points Source vertices.
 * @param triangles Source triangles.
 * @param tol Absolute tolerance of reconstruction.
 */
void Audit(
    const MeshReconstruction& fit,
    std::span<const Point>    points,
    std::span<const Triangle> triangles,
    double                    tol) {
    Check(!points.empty() && !triangles.empty() && !fit.shells_.empty());
    Check(fit.shells_.size() == fit.depth_.size());
    std::vector<double> distances(points.size() + 4 * triangles.size(), 1e100);
    std::size_t         vertices = 0, edges = 0, faces = 0, walls = 0;
    double              area = 0., display = 0., section = 0.;
    int                 euler = 0;
    for (const auto& body : fit.shells_) {
        const auto& shell = body.Shell();
        Check(body.Check(CheckLevel::ALL) && shell.IsClosedManifold());
        const int chi = int(shell.vertices_.size()) - int(shell.edges_.size()) +
                        2 * int(shell.faces_.size()) - int(shell.loops_.size());
        euler += chi;
        display = std::max(display, Render(body, chi));
        area += body.Area();
        vertices += shell.vertices_.size();
        edges += shell.edges_.size();
        faces += shell.faces_.size();
        const BodyQuery          query(body);
        std::vector<std::size_t> ids(shell.faces_.size());
        std::iota(ids.begin(), ids.end(), 0);
        std::size_t counter = 0;
        const auto  measure = [&](Point p) {
            const auto hit = query.ClosestToPoint(p, ids);
            Check(
                hit && hit->second >= 0. &&
                std::abs(glm::distance(hit->first, p) - hit->second) < 1e-11);
            auto& best = distances[counter++];
            best       = std::min(best, hit->second);
        };
        for (auto p : points) {
            measure(p);
        }
        for (auto t : triangles) {
            for (int j = 0; j < 3; ++j) {
                measure(.5 * (points[t[j]] + points[t[(j + 1) % 3]]));
            }
            measure((points[t.x] + points[t.y] + points[t.z]) / 3.);
        }
        if (shell.geometry_) {
            ProbeWalls(body);
            const auto before = walls;
            for (auto f : ids) {
                if (query.FaceSurface(f).CylinderSupport()) {
                    ++walls;
                }
            }
            if (walls > before) {
                Check(Detail::ReadCompleteRoundProfile(body).has_value());
                const auto h = std::max_element(points.begin(), points.end(), [](Point a, Point b) {
                                   return a.z < b.z;
                               })->z;
                section      = std::max(section, Sections(body, 4., chi == 0 ? 2. : 0., h, {}));
                Check(body.Triangles().empty() && body.TriangleFaces().empty());
            }
        }
    }
    const auto   middle   = distances.begin() + points.size();
    const double vertex   = *std::max_element(distances.begin(), middle);
    const double interior = *std::max_element(middle, distances.end());
    Check(std::max(vertex, interior) <= tol + 1e-9);
    std::cout << ' ' << vertices << ' ' << edges << ' ' << faces << ' ' << euler << ' ' << walls
              << ' ' << area << ' ' << fit.Volume() << ' ' << vertex << ' ' << interior << ' '
              << display << ' ' << section << ' ' << fit.depth_.size();
    for (const auto d : fit.depth_) {
        std::cout << ' ' << d;
    }
    for (const auto& body : fit.shells_) {
        for (auto p : body.Shell().vertices_) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    std::cout << '\n';
}
}

/**
 * @brief Reads reconstruction requests in the shared mesh-fit format.
 * @return Zero only if all published shells pass.
 */
int main() {
    Tilted();
    std::cout << std::setprecision(17);
    std::size_t id, n, m;
    char        op;
    double      tolerance;
    while (std::cin >> id) {
        Check(bool(std::cin >> op >> tolerance >> n >> m));
        Check(op == 'C' && std::isfinite(tolerance) && tolerance > 0.);
        Check(n > 0 && n <= 600000 && m > 0 && m <= 200000);
        std::vector<Point>    points(n);
        std::vector<Triangle> triangles(m);
        for (auto& p : points) {
            Check(bool(std::cin >> p.x >> p.y >> p.z));
            Check(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        }
        for (auto& t : triangles) {
            Check(bool(std::cin >> t.x >> t.y >> t.z));
            Check(t.x < n && t.y < n && t.z < n);
        }
        const auto fit = ReconstructMesh(points, triangles, tolerance);
        std::cout << id << std::flush;
        Check(fit.has_value());
        Audit(*fit, points, triangles, tolerance);
        if (fit->Single() && fit->Single()->Shell().geometry_) {
            const auto split = ReconstructMesh(points, triangles, tolerance, RoundWalls::SPLIT);
            Check(split && split->Single());
            Check(std::abs(split->Volume() / fit->Volume() - 1.) < 1e-9);
            ProbeWalls(*split->Single());
        }
    }
    Check(std::cin.eof());
}
