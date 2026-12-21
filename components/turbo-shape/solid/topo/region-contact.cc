/**
 * @file region-contact.cc
 * @brief Classifies material contacts by incidence and exact copies of boundary records.
 * @details C++20 adaptation of SolidCore cad-values brep/part.rs. See solid/NOTICE.
 */

#include "region-contact.h"
#include "body.h"
#include "topology.h"

#include <algorithm>
#include <bit>
#include <map>

namespace XOS::TS::Solid {
namespace {

using Index = Topology::Index;
using Point = std::array<std::uint64_t, 3>;
using Edge  = std::array<std::uint64_t, 8>;
using Use   = std::pair<std::size_t, Index>;
using Pairs = std::map<std::array<std::size_t, 2>, ContactKind>;

template <class Key>
using Occurrences = std::vector<std::pair<Key, Use>>;

/**
 * @brief Preserves signed zero and every other coordinate bit in copy keys.
 * @param p Stored vertex position.
 * @return Independent coordinate bits without vector padding.
 */
Point Bits(const glm::dvec3& p) {
    return {
        std::bit_cast<std::uint64_t>(p.x),
        std::bit_cast<std::uint64_t>(p.y),
        std::bit_cast<std::uint64_t>(p.z)};
}

/**
 * @brief Keeps the orientation of an edge, independently of the sense of a face use.
 * @param a First endpoint.
 * @param b Last endpoint.
 * @param range Parameter interval on the stored curve.
 * @return Ordered point and parameter bits.
 */
Edge KeyOf(const glm::dvec3& a, const glm::dvec3& b, glm::dvec2 range) {
    const auto x = Bits(a), y = Bits(b);
    return {
        x[0],
        x[1],
        x[2],
        y[0],
        y[1],
        y[2],
        std::bit_cast<std::uint64_t>(range.x),
        std::bit_cast<std::uint64_t>(range.y)};
}

/**
 * @brief Joins owner lists in key order, retaining the largest contact dimension per pair.
 * @param records Boundary key followed by material ordinal and local entity index.
 * @param kind Dimension of the current table.
 * @param same Exact curve comparison for candidate edges, unconditional for faces and points.
 * @param pairs Sorted material pairs accumulated across dimensions.
 */
template <class Key, class Match>
void Merge(Occurrences<Key>& records, ContactKind kind, Match same, Pairs& pairs) {
    std::sort(records.begin(), records.end());

    /*
     * Within each key, group matching curves once before enumerating pairs. Reuse owner
     * lists between groups and avoid allocating for the common singleton case.
     */
    std::vector<std::pair<Use, std::vector<std::size_t>>> groups;
    for (std::size_t i = 0; i < records.size();) {
        const auto first = i++;
        while (i < records.size() && records[i].first == records[first].first) {
            ++i;
        }
        if (records[first].second.first == records[i - 1].second.first) {
            continue;
        }
        std::size_t count = 0;
        for (auto j = first; j < i; ++j) {
            const auto& use = records[j].second;
            std::size_t g   = 0;
            while (g < count && !same(groups[g].first, use)) {
                ++g;
            }
            if (g == count) {
                if (count == groups.size()) {
                    groups.emplace_back();
                }
                groups[g].first = use;
                groups[g].second.clear();
                ++count;
            }

            /*
             * Sorting places prior owners first, with repeated copies adjacent.
             */
            auto& owners = groups[g].second;
            if (!owners.empty() && owners.back() == use.first) {
                continue;
            }
            for (auto owner : owners) {
                auto& best = pairs[{owner, use.first}];
                best       = std::max(best, kind);
            }
            owners.push_back(use.first);
        }
    }
}

/**
 * @brief Combines shared topology and copy groups into one ordered record per material pair.
 * @param faces Shared face indices.
 * @param edges Ordered endpoint and interval keys.
 * @param vertices Exact point keys.
 * @param same Curve and optional NURBS comparison for matching edge keys.
 * @return Contacts in material order.
 */
template <class Match>
std::vector<RegionContact> Collect(
    Occurrences<Index>& faces,
    Occurrences<Edge>&  edges,
    Occurrences<Point>& vertices,
    Match               same) {
    Pairs      pairs;
    const auto equal = [](Use, Use) { return true; };
    Merge(faces, ContactKind::FACE, equal, pairs);
    Merge(edges, ContactKind::EDGE, same, pairs);
    Merge(vertices, ContactKind::VERTEX, equal, pairs);
    std::vector<RegionContact> result;
    result.reserve(pairs.size());
    for (const auto& [pair, kind] : pairs) {
        result.push_back({pair, kind});
    }
    return result;
}

/**
 * @brief Borrows a native spline while keeping endpoint-defined lines distinct.
 * @param shell Validated closed boundary.
 * @param edge Local edge index.
 * @return Stored curve or null for a straight segment.
 */
const Curve* Spline(const Boundary& shell, Index edge) {
    if (!shell.geometry_) {
        return nullptr;
    }
    const auto& curve = shell.geometry_->curves_[edge];
    return curve ? &*curve : nullptr;
}

}

/**
 * @brief Marks each boundary once per material, including wires and collapsed loops.
 * @param topology Canonical incidence.
 * @param points Canonical vertex table.
 * @param intervals Canonical parameter intervals.
 * @param sameCurve Compares distinct edge descriptions at identical keys.
 * @return Strongest contacts or no value for missing geometry.
 */
std::optional<std::vector<RegionContact>> RegionContacts(
    const Topology&                          topology,
    std::span<const glm::dvec3>              points,
    std::span<const glm::dvec2>              intervals,
    const std::function<bool(Index, Index)>& sameCurve) {
    if (points.size() != topology.Vertices().Ids().size() ||
        intervals.size() != topology.Edges().Ids().size() || (!intervals.empty() && !sameCurve)) {
        return {};
    }
    if (topology.MaterialRegions() < 2) {
        return std::vector<RegionContact>{};
    }

    /*
     * One-based stamps suppress duplicate uses without clearing tables between regions.
     */
    std::vector<std::size_t> seenFaces(topology.Faces().Ids().size()), seenEdges(intervals.size()),
        seenPoints(points.size());
    Occurrences<Index> faces;
    Occurrences<Edge>  edges;
    Occurrences<Point> vertices;
    faces.reserve(seenFaces.size());
    edges.reserve(intervals.size());
    vertices.reserve(points.size());
    std::size_t stamp  = 0;
    const auto  vertex = [&](Index v) {
        if (seenPoints[v] != stamp) {
            seenPoints[v] = stamp;
            vertices.emplace_back(Bits(points[v]), Use{stamp - 1, v});
        }
    };
    const auto edge = [&](Index e) {
        if (seenEdges[e] == stamp) {
            return;
        }
        seenEdges[e]      = stamp;
        const auto [a, b] = topology.EdgeVertices(e).value();
        edges.emplace_back(KeyOf(points[a], points[b], intervals[e]), Use{stamp - 1, e});
        vertex(a);
        vertex(b);
    };

    /*
     * Region zero is infinite. A cavity consumes no material ordinal.
     */
    for (std::size_t r = 1; r < topology.Regions().size(); ++r) {
        const auto& region = topology.Regions()[r];
        if (region.void_) {
            continue;
        }
        ++stamp;
        for (auto s : region.shells_) {
            const auto& shell = topology.Shells()[s];
            if (const auto* v = std::get_if<Index>(&shell)) {
                vertex(*v);
                continue;
            }
            const auto* surface = std::get_if<FaceShell<Index>>(&shell);
            for (auto e : surface ? surface->wires_ : std::get<1>(shell)) {
                edge(e);
            }
            if (!surface) {
                continue;
            }
            for (const auto& [f, forward] : surface->faces_) {
                if (seenFaces[f] == stamp) {
                    continue;
                }
                seenFaces[f] = stamp;
                faces.emplace_back(f, Use{stamp - 1, f});
                const auto loops = topology.FaceLoops(f).value();
                for (const auto& loop : loops) {
                    if (const auto* v = std::get_if<Index>(&loop)) {
                        vertex(*v);
                    } else {
                        for (const auto& use : std::get<0>(loop)) {
                            edge(use.first);
                        }
                    }
                }
            }
        }
    }
    return Collect(faces, edges, vertices, [&](Use a, Use b) {
        return a.second == b.second || sameCurve(a.second, b.second);
    });
}

/**
 * @brief Classifies independent shells without copying their topology or spline payloads.
 * @param bodies Validated snapshots in material order.
 * @return Exact copy contacts or no value if any handle is invalid.
 */
std::optional<std::vector<RegionContact>> RegionContacts(std::span<const Body> bodies) {
    std::size_t edgeCount = 0, vertexCount = 0;
    for (const auto& body : bodies) {
        if (!body) {
            return {};
        }
        edgeCount += body.Shell().edges_.size();
        vertexCount += body.Shell().vertices_.size();
    }
    if (bodies.size() < 2) {
        return std::vector<RegionContact>{};
    }

    /*
     * Independent snapshots never share a face record, even when their surfaces coincide.
     */
    Occurrences<Index> faces;
    Occurrences<Edge>  edges;
    Occurrences<Point> vertices;
    edges.reserve(edgeCount);
    vertices.reserve(vertexCount);
    for (std::size_t owner = 0; owner < bodies.size(); ++owner) {
        const auto& shell  = bodies[owner].Shell();
        const auto& points = shell.vertices_;
        for (std::size_t v = 0; v < points.size(); ++v) {
            vertices.emplace_back(Bits(points[v]), Use{owner, Index(v)});
        }
        for (std::size_t e = 0; e < shell.edges_.size(); ++e) {
            const auto  endpoints = bodies[owner].EdgeVertices(e).value();
            const auto* curve     = Spline(shell, Index(e));
            const auto  range     = curve ? curve->Space().Range() : glm::dvec2(0., 1.);
            edges.emplace_back(
                KeyOf(points[endpoints.x], points[endpoints.y], range), Use{owner, Index(e)});
        }
    }
    return Collect(faces, edges, vertices, [&](Use a, Use b) {
        const auto* x = Spline(bodies[a.first].Shell(), a.second);
        const auto* y = Spline(bodies[b.first].Shell(), b.second);
        return x == y || (x && y && x->Space().Degree() == y->Space().Degree() &&
                          std::ranges::equal(x->Space().Knots(), y->Space().Knots()) &&
                          std::ranges::equal(x->Controls(), y->Controls()));
    });
}

}
