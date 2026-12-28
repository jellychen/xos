/**
 * @file extrusion.cc
 * @brief Recognizes bounded planar extrusions and circular walls from two matching sections.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "profile.h"
#include "supports.h"

#include "solid/topo/periodic-turn.h"

#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <numbers>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
using XY    = glm::dvec2;
using Key   = std::array<std::int64_t, 2>;
using Ring  = std::vector<XY>;
using Graph = std::map<Key, std::vector<Key>>;

/**
 * @brief Measures signed double area in the section frame.
 * @param a First vector.
 * @param b Second vector.
 * @return Oriented determinant.
 */
double Turn(XY a, XY b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Finds the distance to the bounded segment on a cap.
 * @param p Projected point.
 * @param a Segment start.
 * @param b Segment end.
 * @return Distance in mm.
 */
double Gap(XY p, XY a, XY b) {
    const auto d   = b - a;
    const auto dot = glm::dot(d, d);
    return glm::length(
        (p - a) - d * (dot > 0. ? std::clamp(glm::dot(p - a, d) / dot, 0., 1.) : 0.));
}

/**
 * @brief Removes subdivisions of straight sides before comparing the two caps.
 * @param graph Undirected boundary graph with sorted neighbors.
 * @param points Projected representative per cell.
 * @param epsilon Source weld distance.
 * @return True for simple cycles within the fitting budget.
 */
bool Simplify(Graph& graph, const std::map<Key, XY>& points, double epsilon) {
    if (graph.size() > 8192 || graph.empty()) {
        return false;
    }
    std::deque<Key> todo;
    for (auto& [k, adj] : graph) {
        if (adj.size() != 2 || adj[0] == adj[1]) {
            return false;
        }
        std::sort(adj.begin(), adj.end());
        todo.push_back(k);
    }
    while (!todo.empty()) {
        const auto key = todo.front();
        todo.pop_front();
        const auto it = graph.find(key);
        if (it == graph.end()) {
            continue;
        }
        const auto a = it->second[0], b = it->second[1];
        if (Gap(points.at(key), points.at(a), points.at(b)) > 3. * epsilon) {
            continue;
        }
        auto& adj = graph.at(a);
        if (adj[0] == b || adj[1] == b) {
            continue;
        }
        graph.erase(it);
        for (auto from : {a, b}) {
            auto& side = graph.at(from);
            std::replace(side.begin(), side.end(), key, from == a ? b : a);
            std::sort(side.begin(), side.end());
            todo.push_back(from);
        }
    }
    return true;
}

/**
 * @brief Collects oriented cap edges and proves that all other facets are vertical.
 * @param mesh Input component.
 * @param frame Lower section plane.
 * @param axis Unit extrusion direction.
 * @param low Minimum axial height.
 * @param high Maximum axial height.
 * @param epsilon Geometric weld tolerance.
 * @return Simplified cap loops, empty if certification fails.
 */
std::vector<Ring> Sections(
    const MeshRepair& mesh,
    const PlaneForm&  frame,
    Point             axis,
    double            low,
    double            high,
    double            epsilon) {
    const auto&      p = mesh.positions_;
    std::vector<XY>  coords;
    std::vector<int> level;
    coords.reserve(p.size());
    level.reserve(p.size());
    for (auto v : p) {
        const auto offset = v - frame.origin_;
        coords.emplace_back(glm::dot(offset, frame.du_), glm::dot(offset, frame.dv_));
        const auto h = glm::dot(v, axis);
        level.push_back(std::abs(h - low) <= epsilon ? 0 : std::abs(h - high) <= epsilon ? 1 : 2);
    }
    std::array<std::map<Pair, Index>, 2> caps;
    for (auto t : mesh.triangles_) {
        const auto end = level[t.x];
        if (end < 2 && end == level[t.y] && end == level[t.z]) {
            for (int i = 0; i < 3; ++i) {
                ++caps[end][Edge(t[i], t[(i + 1) % 3])];
            }
        } else {
            const auto a = coords[t.x], b = coords[t.y], c = coords[t.z];
            const auto length =
                std::max({glm::distance(a, b), glm::distance(b, c), glm::distance(c, a)});
            if (std::abs(Turn(b - a, c - a)) > epsilon * 3. * length) {
                return {};
            }
        }
    }
    if (caps[0].empty() || caps[1].empty()) {
        return {};
    }
    std::map<Key, XY> points;
    std::vector<Key>  remap;
    remap.reserve(coords.size());
    for (auto v : coords) {
        const Key key{
            std::int64_t(std::floor(v.x / epsilon)), std::int64_t(std::floor(v.y / epsilon))};
        auto canonical = key;
        for (int i = -1; i <= 1; ++i) {
            for (int j = -1; j <= 1; ++j) {
                const auto found = points.find({key[0] + i, key[1] + j});
                if (found != points.end() && glm::distance(found->second, v) <= epsilon) {
                    canonical = found->first;
                }
            }
        }
        points.emplace(canonical, v);
        remap.push_back(canonical);
    }
    Graph graph[2];
    for (int end = 0; end < 2; ++end) {
        for (auto [edge, count] : caps[end]) {
            if (count == 2) {
                continue;
            }
            const auto a = remap[Index(edge >> 32)], b = remap[Index(edge)];
            if (count != 1 || a == b) {
                return {};
            }
            graph[end][a].push_back(b);
            graph[end][b].push_back(a);
        }
        if (!Simplify(graph[end], points, epsilon)) {
            return {};
        }
    }
    auto& active = graph[0];
    if (active != graph[1] || coords.size() * active.size() > 32000000u) {
        return {};
    }
    std::vector<Ring> loops;
    while (!active.empty()) {
        if (loops.size() >= 50) {
            return {};
        }
        auto&      loop    = loops.emplace_back();
        const auto start   = active.begin()->first;
        auto       current = start, previous = start;
        do {
            const auto it = active.find(current);
            if (it == active.end()) {
                return {};
            }
            loop.push_back(points.at(current));
            const auto next = it->second[it->second.front() == previous ? 1 : 0];
            active.erase(it);
            previous = current;
            current  = next;
        } while (current != start);
        if (loop.size() < 3) {
            return {};
        }
    }
    for (std::size_t i = 0; i < level.size(); ++i) {
        if (level[i] != 2) {
            continue;
        }
        bool found = false;
        for (const auto& ring : loops) {
            for (std::size_t j = 0; j < ring.size(); ++j) {
                if (Gap(coords[i], ring[j], ring[(j + 1) % ring.size()]) <= 3. * epsilon) {
                    found = true;
                    break;
                }
            }
            if (found) {
                break;
            }
        }
        if (!found) {
            return {};
        }
    }
    return loops;
}

/**
 * @brief Extracts a complete fitted circle when the loop has exactly one arc.
 * @param loop Ordered result from FitContour, empty for a polygon.
 * @return Borrowed circular data or null.
 */
const CircularArc* Full(std::span<const SketchSegment> loop) {
    if (loop.size() != 1) {
        return nullptr;
    }
    const auto* arc = std::get_if<CircularArc>(&loop.front());
    return arc && arc->sweep_ == 2. * std::numbers::pi ? arc : nullptr;
}

/**
 * @brief Constructs one candidate body and checks the signed volume allowance.
 * @param mesh Source triangles.
 * @param axis Dominant normal.
 * @param size Component diagonal.
 * @param tolerance Sagitta budget.
 * @param allowRound Whether there is room to change a polygonal wall to a circle.
 * @param walls Full-turn representation requested by the caller.
 * @return Checked analytic body or an empty handle.
 */
Body TryAxis(
    const MeshRepair& mesh,
    Point             axis,
    double            size,
    double            tolerance,
    bool              allowRound,
    RoundWalls        walls) {
    double low = std::numeric_limits<double>::infinity(), high = -low;
    for (auto p : mesh.positions_) {
        low  = std::min(low, glm::dot(p, axis));
        high = std::max(high, glm::dot(p, axis));
    }
    const auto height  = high - low,
               epsilon = std::max(1.e-9, std::min(tolerance * .01, std::max(1., size) * 1.e-7));
    if (height <= epsilon) {
        return {};
    }
    const auto normal = Unit(axis);
    const auto seed =
        std::abs(normal.z) > .9 ? Point(1., 0., 0.) : glm::cross(Point(0., 0., 1.), normal);
    const auto u = Unit(seed - normal * glm::dot(seed, normal)), v = glm::cross(normal, u);
    const auto x = Unit(u);
    PlaneForm  frame{axis * low, x, Unit(glm::cross(Unit(glm::cross(x, v)), x))};
    auto       rings = Sections(mesh, frame, axis, low, high, epsilon);
    if (rings.empty()) {
        return {};
    }
    const auto area = [](const Ring& loop) {
        double sum = 0.;
        for (std::size_t i = 0; i < loop.size(); ++i) {
            sum += Turn(loop[i], loop[(i + 1) % loop.size()]);
        }
        return std::abs(sum);
    };
    std::swap(
        rings.front(),
        *std::max_element(rings.begin(), rings.end(), [&](const Ring& a, const Ring& b) {
            return area(a) < area(b);
        }));
    Body                                    body;
    double                                  perimeter = 0.;
    std::vector<std::vector<SketchSegment>> fitted;
    if (allowRound) {
        for (std::size_t i = 0; i < rings.size(); ++i) {
            auto segments = FitContour(rings[i], tolerance, epsilon);
            if (!segments.empty()) {
                if (fitted.empty()) {
                    fitted.resize(rings.size());
                }
                fitted[i] = std::move(segments);
            }
        }
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    const auto* outer = fitted.empty() ? nullptr : Full(fitted.front());
    const auto* bore  = outer && rings.size() == 2 ? Full(fitted.back()) : nullptr;
    if (outer && (rings.size() == 1 || (bore && bore->radius_ < outer->radius_ &&
                                        glm::distance(bore->center_, outer->center_) <= epsilon))) {
        const auto radius = outer->radius_, inner = bore ? bore->radius_ : 0.;
        frame.origin_ += outer->center_.x * frame.du_ + outer->center_.y * frame.dv_;
        perimeter = 2. * std::numbers::pi * (radius + inner);
        if (walls == RoundWalls::PERIODIC) {
            const std::array meridian{
                XY(inner, 0.), XY(radius, 0.), XY(radius, height), XY(inner, height)};
            body = PeriodicTurn::Create(meridian, frame);
        } else {
            body = bore ? Tube(radius, inner, height, frame) : Cylinder(radius, height, frame);
        }
    } else if (!fitted.empty()) {
        body = SweepLoops(rings, fitted, frame, height, walls == RoundWalls::PERIODIC, perimeter);
    } else {
        for (const auto& ring : rings) {
            for (std::size_t j = 0; j < ring.size(); ++j) {
                perimeter += glm::distance(ring[j], ring[(j + 1) % ring.size()]);
            }
        }
        Region region;
        region.frame_ = frame;
        region.outer_ = std::move(rings.front());
        for (std::size_t i = 1; i < rings.size(); ++i) {
            region.holes_.push_back(std::move(rings[i]));
        }
        body = Extrude(region, height);
    }
    if (!body) {
        return {};
    }
    const auto& p      = mesh.positions_;
    const auto  o      = p.front();
    double      volume = 0.;
    for (auto t : mesh.triangles_) {
        volume += glm::dot(p[t.x] - o, glm::cross(p[t.y] - o, p[t.z] - o)) / 6.;
    }
    if (!(volume > 0.) ||
        std::abs(body.Volume() - volume) > perimeter * height * tolerance + epsilon * size * size) {
        return {};
    }
    return body;
}
}

/**
 * @brief Ranks quantized canonical normals by the sum of their double areas.
 * @param mesh Single oriented component.
 * @param tolerance User-specified deviation.
 * @param allowRound Whether circular fitting can preserve separation.
 * @param walls Full-turn representation requested by the caller.
 * @return First accepted axis in deterministic rank order.
 */
Body Analytic(const MeshRepair& mesh, double tolerance, bool allowRound, RoundWalls walls) {
    if (mesh.triangles_.size() > 50000) {
        return {};
    }
    std::map<std::array<int, 3>, std::pair<Point, double>> axes;
    auto low = mesh.positions_.front(), high = low;
    for (auto p : mesh.positions_) {
        low  = glm::min(low, p);
        high = glm::max(high, p);
    }
    for (auto t : mesh.triangles_) {
        const auto area = Cross(mesh, t);
        auto       n    = Unit(area);
        if (n.x < -1.e-8 ||
            (std::abs(n.x) <= 1.e-8 && (n.y < -1.e-8 || (std::abs(n.y) <= 1.e-8 && n.z < 0.)))) {
            n = -n;
        }
        const std::array key{
            int(std::round(n.x * 1.e7)), int(std::round(n.y * 1.e7)), int(std::round(n.z * 1.e7))};
        axes.try_emplace(key, n, 0.).first->second.second += glm::length(area);
    }
    std::vector<std::pair<Point, double>> ranked;
    for (const auto& [key, entry] : axes) {
        ranked.push_back(entry);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        return a.second > b.second;
    });
    for (std::size_t i = 0; i < std::min<std::size_t>(ranked.size(), 16); ++i) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        if (auto body = TryAxis(
                mesh, ranked[i].first, glm::distance(low, high), tolerance, allowRound, walls)) {
            return body;
        }
    }
    return {};
}

}
