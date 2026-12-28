/**
 * @file face-edgenet.cc
 * @brief Face edgenet for halfedge mesh.
 */

#include "face-edgenet.h"

#include "knife-plan.h"

#include "surface/algorithms/normals.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Surface::FaceOps {
namespace {

/**
 * @brief Epsilon.
 */
constexpr double kEpsilon = 1.0e-10;

/**
 * @brief Arc for face editing.
 */
struct Arc final {
    /**
     * @brief From.
     */
    std::uint32_t from_ = 0U;

    /**
     * @brief Component TO.
     */
    std::uint32_t to_ = 0U;

    /**
     * @brief Cut.
     */
    std::size_t cut_ = std::numeric_limits<std::size_t>::max();

    /**
     * @brief Boundary.
     */
    Halfedge boundary_;

    /**
     * @brief Angular extent in radians.
     */
    double angle_ = 0.0;
};

using Cycle = std::vector<std::uint32_t>;

/**
 * @brief Prove that replacing a disk keeps exactly one fan at each affected vertex.
 * Each boundary vertex must contribute one open chain between its original sides.
 * Each new interior vertex must contribute one cycle. Walk the planned corners
 * before allocating any halfedges, including for bridges added to closed cuts.
 */
bool DiskFans(const Mesh& mesh, const std::vector<Vertex>& nodes, std::size_t rim,
              const std::vector<Arc>& arcs, const std::vector<Cycle>& cycles) {
    const auto end = arcs.size();
    std::vector<std::size_t> turn(end, end), first(nodes.size(), end), stamp(nodes.size());
    std::vector<bool> used(end);
    for (std::size_t i = 0; i < rim; ++i) {
        const auto v = arcs[i].from_;
        if (first[v] != end) return false;
        first[v] = i;
    }
    for (std::size_t i = 0; i < cycles.size(); ++i) {
        const auto& ring = cycles[i];
        if (ring.size() < 3) return false;
        auto incoming = ring.back();
        for (const auto side : ring) {
            const auto v = arcs[side].from_;
            if (used[side] || arcs[incoming].to_ != v || stamp[v] == i + 1) return false;
            used[side] = true;
            stamp[v] = i + 1;
            if (first[v] == end) {
                if (!mesh.IsIsolated(nodes[v])) return false;
                first[v] = side;
            }
            // Active cuts are appended in consecutive forward/reverse pairs after the rim.
            if (incoming >= rim) turn[side] = rim + ((incoming - rim) ^ 1U);
            incoming = side;
        }
    }
    std::size_t count = 0;
    for (const auto start : first) {
        if (start == end) continue;
        auto side = start;
        do {
            if (!used[side]) return false;
            used[side] = false;
            ++count;
            side = turn[side];
        } while (side != end && side != start);
        if ((start < rim) != (side == end)) return false;
    }
    return count == end;
}

/**
 * @brief Converts the input to vector.
 * @param point Point in model coordinates.
 * @return Vector.
 */
[[nodiscard]] glm::dvec3 ToVector(const Point& point) noexcept {
    return {
        static_cast<double>(point[0]),
        static_cast<double>(point[1]),
        static_cast<double>(point[2])};
}

/**
 * @brief Packs the two endpoint indices into one undirected edge identifier.
 * @param first First element or initial index.
 * @param second Second element or index.
 * @return Edge key.
 */
[[nodiscard]] std::uint64_t EdgeKey(std::uint32_t first, std::uint32_t second) noexcept {
    const auto minimum = std::min(first, second);
    const auto maximum = std::max(first, second);
    return (static_cast<std::uint64_t>(minimum) << 32U) | maximum;
}

/**
 * @brief Applies the signed area operation to the current selection.
 * @param cycle Cycle.
 * @param arcs Arcs.
 * @param coordinates Coordinates.
 * @return Signed area.
 */
[[nodiscard]] double SignedArea(
    const Cycle&                   cycle,
    const std::vector<Arc>&        arcs,
    const std::vector<glm::dvec2>& coordinates) noexcept {
    double area = 0.0;
    for (const std::uint32_t arcIndex : cycle) {
        const Arc&        arc = arcs[arcIndex];
        const glm::dvec2& a   = coordinates[arc.from_];
        const glm::dvec2& b   = coordinates[arc.to_];
        area += a.x * b.y - a.y * b.x;
    }

    return area;
}

/**
 * @brief Applies the segments intersect operation to the current selection.
 * @param firstStart First start.
 * @param firstEnd First end.
 * @param secondStart Second start.
 * @param secondEnd Second end.
 * @return True if the requested operation succeeds.
 */
[[nodiscard]] bool SegmentsIntersect(
    const glm::dvec2& firstStart,
    const glm::dvec2& firstEnd,
    const glm::dvec2& secondStart,
    const glm::dvec2& secondEnd) noexcept {
    const auto cross = [](const glm::dvec2& first, const glm::dvec2& second) {
        return first.x * second.y - first.y * second.x;
    };
    const glm::dvec2 firstDelta  = firstEnd - firstStart;
    const glm::dvec2 secondDelta = secondEnd - secondStart;
    const double     denominator = cross(firstDelta, secondDelta);
    const glm::dvec2 offset      = secondStart - firstStart;
    if (std::abs(denominator) <= kEpsilon) {
        if (std::abs(cross(offset, firstDelta)) > kEpsilon) {
            return false;
        }
        const std::size_t axis      = std::abs(firstDelta.x) >= std::abs(firstDelta.y) ? 0U : 1U;
        const double      firstMin  = std::min(firstStart[axis], firstEnd[axis]);
        const double      firstMax  = std::max(firstStart[axis], firstEnd[axis]);
        const double      secondMin = std::min(secondStart[axis], secondEnd[axis]);
        const double      secondMax = std::max(secondStart[axis], secondEnd[axis]);
        return std::max(firstMin, secondMin) <= std::min(firstMax, secondMax) + kEpsilon;
    }
    const double firstParameter  = cross(offset, secondDelta) / denominator;
    const double secondParameter = cross(offset, firstDelta) / denominator;
    return firstParameter >= -kEpsilon && firstParameter <= 1.0 + kEpsilon &&
           secondParameter >= -kEpsilon && secondParameter <= 1.0 + kEpsilon;
}

/**
 * @brief Applies the point in polygon operation to the current selection.
 * @param point Point in model coordinates.
 * @param boundary Boundary.
 * @param coordinates Coordinates.
 * @return True if the requested operation succeeds.
 */
[[nodiscard]] bool PointInPolygon(
    const glm::dvec2&              point,
    std::span<const std::uint32_t> boundary,
    const std::vector<glm::dvec2>& coordinates) noexcept {
    bool inside = false;
    for (std::size_t index = 0U, prior = boundary.size() - 1U; index < boundary.size();
         prior = index++) {
        const glm::dvec2& first  = coordinates[boundary[prior]];
        const glm::dvec2& second = coordinates[boundary[index]];
        const glm::dvec2  edge   = second - first;
        const glm::dvec2  offset = point - first;
        const double      cross  = edge.x * offset.y - edge.y * offset.x;
        if (std::abs(cross) <= kEpsilon && glm::dot(offset, point - second) <= kEpsilon) {
            return true;
        }
        if ((first.y > point.y) != (second.y > point.y) &&
            point.x < first.x + (point.y - first.y) * edge.x / edge.y) {
            inside = !inside;
        }
    }

    return inside;
}

}

/**
 * @brief Splits the face edge net.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @param edges Edges participating in the operation.
 * @return True if the requested operation succeeds.
 */
bool SplitFaceEdgeNet(Mesh* mesh, Face face, std::span<const FaceEdgeNetEdge> edges) {
    if (mesh == nullptr || !mesh->Available(face) || edges.empty()) {
        return false;
    }
    auto candidate = mesh->MakeSnapshot();
    if (!Detail::StageNet(candidate.get(), face, edges) || !RefreshEditNormals(*candidate)) {
        return false;
    }
    *mesh = *candidate;
    return true;
}

/**
 * @brief Builds directed cycles in the caller's private edit version.
 * @param mesh Private mesh with the required vertices.
 * @param face Existing polygon to split.
 * @param edges Candidate network.
 * @return True when the polygon was split into consistent cycles.
 */
bool Detail::StageNet(Mesh* mesh, Face face, std::span<const FaceEdgeNetEdge> edges) {
    std::vector<Vertex>                              nodes;
    std::vector<Halfedge>                            boundary;
    std::unordered_map<std::uint32_t, std::uint32_t> nodeByVertex;
    const auto                                       addNode = [&](Vertex vertex) -> std::uint32_t {
        const auto found = nodeByVertex.find(vertex.Index());
        if (found != nodeByVertex.end()) {
            return found->second;
        }
        const auto index = static_cast<std::uint32_t>(nodes.size());
        nodes.push_back(vertex);
        nodeByVertex.emplace(vertex.Index(), index);
        return index;
    };

    for (const Halfedge halfedge : mesh->Halfedges(face)) {
        boundary.push_back(halfedge);
        (void)addNode(mesh->FromVertex(halfedge));
        (void)addNode(mesh->ToVertex(halfedge));
    }
    if (boundary.size() < 3U) {
        return false;
    }

    std::vector<std::pair<std::uint32_t, std::uint32_t>> cuts;
    cuts.reserve(edges.size());
    std::unordered_map<std::uint64_t, std::size_t> uniqueCuts;
    for (const FaceEdgeNetEdge& edge : edges) {
        if (!mesh->Available(edge.first_) || !mesh->Available(edge.second_) ||
            edge.first_ == edge.second_) {
            return false;
        }
        const std::uint32_t first  = addNode(edge.first_);
        const std::uint32_t second = addNode(edge.second_);
        if (mesh->FindHalfedge(edge.first_, edge.second_).IsValid() ||
            mesh->FindHalfedge(edge.second_, edge.first_).IsValid()) {
            continue;
        }
        const std::uint64_t key = EdgeKey(first, second);
        if (uniqueCuts.emplace(key, cuts.size()).second) {
            cuts.emplace_back(first, second);
        }
    }
    if (cuts.empty()) {
        return false;
    }

    glm::dvec3 normal(0.0);
    glm::dvec3 origin = ToVector(mesh->GetPosition(nodes.front()));
    for (std::size_t index = 0U; index < boundary.size(); ++index) {
        const glm::dvec3 current = ToVector(mesh->GetPosition(mesh->FromVertex(boundary[index])));
        const glm::dvec3 next    = ToVector(mesh->GetPosition(mesh->ToVertex(boundary[index])));
        normal.x += (current.y - next.y) * (current.z + next.z);
        normal.y += (current.z - next.z) * (current.x + next.x);
        normal.z += (current.x - next.x) * (current.y + next.y);
    }
    const double normalLength = glm::length(normal);
    if (!std::isfinite(normalLength) || normalLength <= kEpsilon) {
        return false;
    }
    normal /= normalLength;

    glm::dvec3 basisU(0.0);
    double     longest = 0.0;
    for (const Halfedge halfedge : boundary) {
        const glm::dvec3 delta = ToVector(mesh->ToVertexPosition(halfedge)) -
                                 ToVector(mesh->FromVertexPosition(halfedge));
        const double length = glm::dot(delta, delta);
        if (length > longest) {
            longest = length;
            basisU  = delta;
        }
    }
    if (longest <= kEpsilon) {
        return false;
    }
    basisU            = glm::normalize(basisU);
    glm::dvec3 basisV = glm::normalize(glm::cross(normal, basisU));

    std::vector<glm::dvec2> coordinates(nodes.size());
    for (std::size_t index = 0U; index < nodes.size(); ++index) {
        const glm::dvec3 delta = ToVector(mesh->GetPosition(nodes[index])) - origin;
        coordinates[index]     = {glm::dot(delta, basisU), glm::dot(delta, basisV)};
    }

    double boundaryArea = 0.0;
    for (const Halfedge halfedge : boundary) {
        const auto first  = nodeByVertex.at(mesh->FromVertex(halfedge).Index());
        const auto second = nodeByVertex.at(mesh->ToVertex(halfedge).Index());
        boundaryArea += coordinates[first].x * coordinates[second].y -
                        coordinates[first].y * coordinates[second].x;
    }
    if (std::abs(boundaryArea) <= kEpsilon) {
        return false;
    }
    if (boundaryArea < 0.0) {
        for (glm::dvec2& coordinate : coordinates) {
            coordinate.y = -coordinate.y;
        }
    }
    std::vector<std::uint32_t> boundaryNodes;
    boundaryNodes.reserve(boundary.size());
    for (const Halfedge halfedge : boundary) {
        boundaryNodes.push_back(nodeByVertex.at(mesh->FromVertex(halfedge).Index()));
    }

    std::vector<std::vector<std::size_t>> incidentCuts(nodes.size());
    std::vector<std::uint8_t>             boundaryNode(nodes.size(), 0U);
    for (const Halfedge halfedge : boundary) {
        boundaryNode[nodeByVertex.at(mesh->FromVertex(halfedge).Index())] = 1U;
        boundaryNode[nodeByVertex.at(mesh->ToVertex(halfedge).Index())]   = 1U;
    }

    for (std::size_t index = 0U; index < cuts.size(); ++index) {
        incidentCuts[cuts[index].first].push_back(index);
        incidentCuts[cuts[index].second].push_back(index);
    }

    std::vector<std::uint8_t>  active(cuts.size(), 1U);
    std::vector<std::uint32_t> degree(nodes.size(), 0U);
    for (std::size_t index = 0U; index < nodes.size(); ++index) {
        degree[index] = static_cast<std::uint32_t>(incidentCuts[index].size());
    }
    std::vector<std::uint32_t> prune;
    for (std::size_t index = 0U; index < nodes.size(); ++index) {
        if (boundaryNode[index] == 0U && degree[index] <= 1U) {
            prune.push_back(static_cast<std::uint32_t>(index));
        }
    }

    while (!prune.empty()) {
        const std::uint32_t node = prune.back();
        prune.pop_back();
        if (boundaryNode[node] != 0U || degree[node] > 1U) {
            continue;
        }

        for (const std::size_t cut : incidentCuts[node]) {
            if (active[cut] == 0U) {
                continue;
            }
            active[cut]                = 0U;
            const auto [first, second] = cuts[cut];
            const std::uint32_t other  = first == node ? second : first;
            if (degree[node] > 0U) {
                --degree[node];
            }
            if (degree[other] > 0U) {
                --degree[other];
            }
            if (boundaryNode[other] == 0U && degree[other] <= 1U) {
                prune.push_back(other);
            }
        }
    }

    std::vector<std::uint8_t>  reachable(nodes.size(), 0U);
    std::vector<std::uint32_t> stack;
    for (std::size_t index = 0U; index < nodes.size(); ++index) {
        if (boundaryNode[index] != 0U) {
            reachable[index] = 1U;
            stack.push_back(static_cast<std::uint32_t>(index));
        }
    }

    while (!stack.empty()) {
        const std::uint32_t node = stack.back();
        stack.pop_back();
        for (const std::size_t cut : incidentCuts[node]) {
            if (active[cut] == 0U) {
                continue;
            }
            const auto [first, second] = cuts[cut];
            const std::uint32_t other  = first == node ? second : first;
            if (reachable[other] == 0U) {
                reachable[other] = 1U;
                stack.push_back(other);
            }
        }
    }

    while (true) {
        std::uint32_t seed = std::numeric_limits<std::uint32_t>::max();
        for (std::uint32_t index = 0U; index < nodes.size(); ++index) {
            if (reachable[index] == 0U && degree[index] > 0U) {
                seed = index;
                break;
            }
        }
        if (seed == std::numeric_limits<std::uint32_t>::max()) {
            break;
        }

        std::vector<std::uint8_t> component(nodes.size(), 0U);
        stack.push_back(seed);
        component[seed] = 1U;
        while (!stack.empty()) {
            const std::uint32_t node = stack.back();
            stack.pop_back();
            for (const std::size_t cut : incidentCuts[node]) {
                if (active[cut] == 0U) {
                    continue;
                }
                const auto [first, second] = cuts[cut];
                const std::uint32_t other  = first == node ? second : first;
                if (component[other] == 0U) {
                    component[other] = 1U;
                    stack.push_back(other);
                }
            }
        }

        std::uint32_t bridgeFirst    = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t bridgeSecond   = std::numeric_limits<std::uint32_t>::max();
        double        bridgeDistance = std::numeric_limits<double>::max();

        /*
         * Ponytail: quadratic only for rare isolated closed nets; use a planar index if profiling
         * shows artist strokes with many disconnected islands dominate commit time.
         */
        for (std::uint32_t first = 0U; first < nodes.size(); ++first) {
            if (component[first] == 0U) {
                continue;
            }

            for (std::uint32_t second = 0U; second < nodes.size(); ++second) {
                if (reachable[second] == 0U || first == second) {
                    continue;
                }
                const glm::dvec2 delta    = coordinates[second] - coordinates[first];
                const double     distance = glm::dot(delta, delta);
                if (distance >= bridgeDistance || distance <= kEpsilon) {
                    continue;
                }
                if (!PointInPolygon(
                        (coordinates[first] + coordinates[second]) * 0.5,
                        boundaryNodes,
                        coordinates)) {
                    continue;
                }
                bool blocked = false;
                for (const Halfedge halfedge : boundary) {
                    const std::uint32_t boundaryFirst =
                        nodeByVertex.at(mesh->FromVertex(halfedge).Index());
                    const std::uint32_t boundarySecond =
                        nodeByVertex.at(mesh->ToVertex(halfedge).Index());
                    if (first == boundaryFirst || first == boundarySecond ||
                        second == boundaryFirst || second == boundarySecond) {
                        continue;
                    }
                    if (SegmentsIntersect(
                            coordinates[first],
                            coordinates[second],
                            coordinates[boundaryFirst],
                            coordinates[boundarySecond])) {
                        blocked = true;
                        break;
                    }
                }

                for (std::size_t cut = 0U; !blocked && cut < cuts.size(); ++cut) {
                    if (active[cut] == 0U) {
                        continue;
                    }
                    const auto [cut_first, cut_second] = cuts[cut];
                    if (first == cut_first || first == cut_second || second == cut_first ||
                        second == cut_second) {
                        continue;
                    }
                    blocked = SegmentsIntersect(
                        coordinates[first],
                        coordinates[second],
                        coordinates[cut_first],
                        coordinates[cut_second]);
                }
                if (!blocked) {
                    bridgeFirst    = first;
                    bridgeSecond   = second;
                    bridgeDistance = distance;
                }
            }
        }
        if (bridgeFirst == std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        const std::size_t bridge = cuts.size();
        cuts.emplace_back(bridgeFirst, bridgeSecond);
        active.push_back(1U);
        incidentCuts[bridgeFirst].push_back(bridge);
        incidentCuts[bridgeSecond].push_back(bridge);
        ++degree[bridgeFirst];
        ++degree[bridgeSecond];
        for (std::size_t index = 0U; index < component.size(); ++index) {
            if (component[index] != 0U) {
                reachable[index] = 1U;
            }
        }
    }

    for (std::size_t index = 0U; index < cuts.size(); ++index) {
        if (active[index] != 0U &&
            (reachable[cuts[index].first] == 0U || reachable[cuts[index].second] == 0U)) {
            active[index] = 0U;
        }
    }
    if (std::none_of(
            active.begin(), active.end(), [](std::uint8_t value) { return value != 0U; })) {
        return false;
    }

    std::vector<Arc> arcs;
    arcs.reserve(boundary.size() + 2U * cuts.size());
    std::vector<std::vector<std::uint32_t>> outgoing(nodes.size());
    const auto                              addArc =
        [&](std::uint32_t from, std::uint32_t to, std::size_t cut, Halfedge halfedge) {
            const glm::dvec2 delta = coordinates[to] - coordinates[from];
            double           angle = std::atan2(delta.y, delta.x);
            if (angle < 0.0) {
                angle += 2.0 * std::numbers::pi;
            }
            const auto index = static_cast<std::uint32_t>(arcs.size());
            arcs.push_back(Arc{from, to, cut, halfedge, angle});
            outgoing[from].push_back(index);
        };
    for (const Halfedge halfedge : boundary) {
        addArc(
            nodeByVertex.at(mesh->FromVertex(halfedge).Index()),
            nodeByVertex.at(mesh->ToVertex(halfedge).Index()),
            std::numeric_limits<std::size_t>::max(),
            halfedge);
    }

    for (std::size_t index = 0U; index < cuts.size(); ++index) {
        if (active[index] == 0U) {
            continue;
        }
        addArc(cuts[index].first, cuts[index].second, index, {});
        addArc(cuts[index].second, cuts[index].first, index, {});
    }

    for (auto& nodeArcs : outgoing) {
        std::sort(nodeArcs.begin(), nodeArcs.end(), [&](std::uint32_t lhs, std::uint32_t rhs) {
            return arcs[lhs].angle_ < arcs[rhs].angle_;
        });
    }

    std::vector<std::uint32_t> next(arcs.size(), std::numeric_limits<std::uint32_t>::max());
    for (std::size_t index = 0U; index < arcs.size(); ++index) {
        const Arc&  incoming = arcs[index];
        const auto& choices  = outgoing[incoming.to_];
        if (choices.empty()) {
            return false;
        }
        double reverse = incoming.angle_ + std::numbers::pi;
        if (reverse >= 2.0 * std::numbers::pi) {
            reverse -= 2.0 * std::numbers::pi;
        }
        auto choice = std::lower_bound(
            choices.begin(), choices.end(), reverse, [&](std::uint32_t arc, double angle) {
                return arcs[arc].angle_ < angle - kEpsilon;
            });
        if (choice == choices.begin()) {
            choice = choices.end();
        }
        --choice;
        next[index] = *choice;
    }

    std::vector<std::uint8_t> visited(arcs.size(), 0U);
    std::vector<Cycle>        cycles;
    for (std::uint32_t start = 0U; start < arcs.size(); ++start) {
        if (visited[start] != 0U) {
            continue;
        }
        Cycle         cycle;
        std::uint32_t current = start;
        do {
            if (current >= arcs.size() || visited[current] != 0U) {
                cycle.clear();
                break;
            }
            visited[current] = 1U;
            cycle.push_back(current);
            current = next[current];
        } while (current != start && cycle.size() <= arcs.size());

        if (cycle.size() >= 3U && current == start &&
            SignedArea(cycle, arcs, coordinates) > kEpsilon) {
            cycles.push_back(std::move(cycle));
        }
    }
    if (cycles.size() < 2U) {
        return false;
    }

    /*
     * A closed cut can touch the boundary at just one vertex. Its exterior walk then visits that
     * vertex twice, which is not a valid Surface polygon. Split such annular/pinched walks with a
     * visible chord before allocating faces. ponytail: rare pinched walks use an O(V^2 E)
     * visibility scan; spatially index their segments only if high-valence closed cuts make this
     * measurable.
     */
    for (std::size_t cycleIndex = 0; cycleIndex < cycles.size();) {
        const Cycle                                    cycle = cycles[cycleIndex];
        std::unordered_map<std::uint32_t, std::size_t> seen;
        std::size_t                firstRepeat = cycle.size(), secondRepeat = cycle.size();
        std::vector<std::uint32_t> cycleNodes;
        for (std::size_t index = 0; index < cycle.size(); ++index) {
            const auto node = arcs[cycle[index]].from_;
            cycleNodes.push_back(node);
            const auto [entry, inserted] = seen.emplace(node, index);
            if (!inserted && firstRepeat == cycle.size()) {
                firstRepeat  = entry->second;
                secondRepeat = index;
            }
        }
        if (firstRepeat == cycle.size()) {
            ++cycleIndex;
            continue;
        }
        std::size_t bridgeFirst = cycle.size(), bridgeSecond = cycle.size();
        double      shortest = std::numeric_limits<double>::max();
        for (std::size_t first = firstRepeat + 1; first < secondRepeat; ++first) {
            for (std::size_t second = 0; second < cycle.size(); ++second) {
                if (second >= firstRepeat && second <= secondRepeat) {
                    continue;
                }
                const auto a = cycleNodes[first], b = cycleNodes[second];
                const auto delta    = coordinates[b] - coordinates[a];
                const auto distance = glm::dot(delta, delta);
                if (a == b || distance <= kEpsilon || distance >= shortest ||
                    !PointInPolygon(
                        (coordinates[a] + coordinates[b]) * 0.5, cycleNodes, coordinates)) {
                    continue;
                }
                bool blocked = false;
                for (const Arc& arc : arcs) {
                    if (arc.from_ == a || arc.to_ == a || arc.from_ == b || arc.to_ == b) {
                        continue;
                    }
                    if (SegmentsIntersect(
                            coordinates[a],
                            coordinates[b],
                            coordinates[arc.from_],
                            coordinates[arc.to_])) {
                        blocked = true;
                        break;
                    }
                }
                if (!blocked) {
                    bridgeFirst  = first;
                    bridgeSecond = second;
                    shortest     = distance;
                }
            }
        }
        if (bridgeFirst == cycle.size()) {
            return false;
        }
        if (bridgeFirst > bridgeSecond) {
            std::swap(bridgeFirst, bridgeSecond);
        }
        const auto first = cycleNodes[bridgeFirst], second = cycleNodes[bridgeSecond];
        const auto cut = cuts.size();
        cuts.emplace_back(first, second);
        active.push_back(1U);
        const auto forward = static_cast<std::uint32_t>(arcs.size());
        arcs.push_back(Arc{first, second, cut, {}, 0});
        arcs.push_back(Arc{second, first, cut, {}, 0});
        Cycle left(cycle.begin() + bridgeFirst, cycle.begin() + bridgeSecond);
        left.push_back(forward + 1);
        Cycle right(cycle.begin() + bridgeSecond, cycle.end());
        right.insert(right.end(), cycle.begin(), cycle.begin() + bridgeFirst);
        right.push_back(forward);
        if (SignedArea(left, arcs, coordinates) <= kEpsilon ||
            SignedArea(right, arcs, coordinates) <= kEpsilon) {
            return false;
        }
        cycles[cycleIndex] = std::move(left);
        cycles.push_back(std::move(right));
    }

    if (!DiskFans(*mesh, nodes, boundary.size(), arcs, cycles)) {
        return false;
    }
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        const auto [a, b] = cuts[i];
        if (active[i] && mesh->FindEdge(nodes[a], nodes[b]).IsValid()) {
            return false;
        }
    }

    /*
     * A cut ending at an existing corner inherits that face's side of a seam.
     * Interior nodes have no source corner and retain the property's default.
     */
    std::vector<Halfedge> incoming(nodes.size());
    for (const auto side : boundary) {
        incoming[nodeByVertex.at(mesh->ToVertex(side).Index())] = side;
    }

    std::vector<std::pair<Halfedge, Halfedge>> cutHalfedges(cuts.size());
    for (std::size_t index = 0U; index < cuts.size(); ++index) {
        if (active[index] == 0U) {
            continue;
        }
        const auto [first, second] = cuts[index];
        const Halfedge forward     = mesh->NewEdge(nodes[first], nodes[second]);
        const Halfedge reverse     = mesh->OppositeHalfedge(forward);
        cutHalfedges[index]        = {forward, reverse};
        if (incoming[second].IsValid()) {
            mesh->CopyHalfedgeCustomProperties(incoming[second], forward);
        }
        if (incoming[first].IsValid()) {
            mesh->CopyHalfedgeCustomProperties(incoming[first], reverse);
        }
        if (mesh->IsIsolated(nodes[first])) {
            mesh->SetHalfedge(nodes[first], forward);
        }
        if (mesh->IsIsolated(nodes[second])) {
            mesh->SetHalfedge(nodes[second], reverse);
        }
    }

    for (std::size_t cycleIndex = 0U; cycleIndex < cycles.size(); ++cycleIndex) {
        const Face target = cycleIndex == 0U ? face : mesh->NewFace();
        if (target != face) {
            mesh->CopyFaceCustomProperties(face, target);
        }
        std::vector<Halfedge> halfedges;
        halfedges.reserve(cycles[cycleIndex].size());
        for (const std::uint32_t arcIndex : cycles[cycleIndex]) {
            const Arc& arc = arcs[arcIndex];
            if (arc.boundary_.IsValid()) {
                halfedges.push_back(arc.boundary_);
                continue;
            }
            const auto [forward, reverse] = cutHalfedges[arc.cut_];
            halfedges.push_back(mesh->FromVertex(forward) == nodes[arc.from_] ? forward : reverse);
        }

        for (std::size_t index = 0U; index < halfedges.size(); ++index) {
            mesh->SetNextHalfedge(halfedges[index], halfedges[(index + 1U) % halfedges.size()]);
            mesh->SetFace(halfedges[index], target);
        }
        mesh->SetHalfedge(target, halfedges.front());
    }

    for (const Vertex vertex : nodes) {
        mesh->VertexAdjustOutgoingHalfedge(vertex);
    }

    return true;
}

}
