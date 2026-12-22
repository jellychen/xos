/**
 * @file geometry.cc
 * @brief Finds contact regions, degenerate elements and material winding in polygon buffers.
 */

#include "geometry.h"
#include "components.h"
#include "base/math/nearest.h"
#include "base/math/spatial/triangle-contact.h"
#include "base/parallel/parallel.h"
#include "face-split.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Joins contact pairs through touching polygons without combining distinct penetrations.
 * @param map Polygon connectivity.
 * @param faces Ordered working polygon pairs.
 * @param report Receives one selection for each connected contact.
 */
void Groups(const PolygonMap& map, std::vector<Edge>& faces, Report& report) {
    std::ranges::sort(faces);
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    Components                                  regions(faces.size());
    Arena                                       scratch;
    std::pmr::unordered_map<uint64_t, uint32_t> incident{scratch.Resource()};
    for (uint32_t i = 0; i < faces.size(); ++i) {
        for (auto k : {0, 1}) {
            const uint64_t other = faces[i][1 - k];
            for (auto v : map.polygons_[faces[i][k]].ring_) {
                const auto [it, inserted] = incident.emplace((other << 32) | v, i);
                if (!inserted) {
                    regions.Join(i, it->second);
                }
            }
        }
    }
    Ring slot(faces.size());
    for (uint32_t i = 0; i < faces.size(); ++i) {
        const auto root = regions.Find(i);
        if (root == i) {
            slot[root] = report.intersections_.size();
            report.intersections_.emplace_back();
        }
        auto& group = report.intersections_[slot[root]];
        group.pairs_.push_back(faces[i]);
        group.faces_.insert(group.faces_.end(), faces[i].begin(), faces[i].end());
    }
    for (auto& group : report.intersections_) {
        auto& ids = group.faces_;
        std::ranges::sort(ids);
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }
}

/**
 * @brief Locates proper crossings between nonadjacent segments of an unresolved polygon.
 * @param points Candidate positions.
 * @param ring Original outline.
 * @return True when two segment interiors cross in the same plane.
 */
bool Crossed(std::span<const glm::vec3> points, const Ring& ring) {
    const auto p = [&](size_t i) { return Point(points[ring[i % ring.size()]]); };
    for (size_t i = 0; i + 2 < ring.size(); ++i) {
        for (size_t j = i + 2; j < ring.size(); ++j) {
            if (!i && j + 1 == ring.size()) {
                continue;
            }
            const auto a = p(i + 1) - p(i), b = p(j + 1) - p(j), d = p(j) - p(i),
                       n      = glm::cross(a, b);
            const double area = glm::dot(n, n);
            const auto   u = glm::dot(glm::cross(d, b), n), v = glm::dot(glm::cross(d, a), n);
            if (u > 0 && u < area && v > 0 && v < area && glm::dot(d, n) == 0) {
                return true;
            }
        }
    }
    return false;
}

}

/**
 * @brief Returns a triangle in model coordinates.
 * @param id Triangle number.
 * @return Positions in winding order.
 */
Positions Geometry::Get(uint32_t id) const {
    const auto& corners = triangles_[id].vertices_;
    return {points_[corners[0]], points_[corners[1]], points_[corners[2]]};
}

/**
 * @brief Triangulates temporary search primitives and indexes only genuine polygon sides.
 * @param map Original polygons.
 * @param report Working selections.
 * @param query Stop early, retain raw pairs or also assemble source face groups.
 * @return True if every source polygon yielded a complete decomposition.
 */
bool Geometry::Build(const PolygonMap& map, Report& report, ContactQuery query) {
    const bool first = query == ContactQuery::FIRST;
    points_          = map.points_;
    Components          shells(points_.size());
    Ring                local, ids;
    FaceSplit           clip;
    std::vector<Edge>   contacts;
    std::vector<Bounds> boxes;
    const auto          position = [&](uint32_t v) { return Point(points_[v]); };
    /*
     * A ring with n corners contributes n - 2 triangles. Reserve both parallel
     * streams once so no triangle record is copied during the broad phase.
     */
    size_t expected = 0;
    for (const auto& polygon : map.polygons_) {
        if (polygon.ring_.size() < 3) {
            return false;
        }
        expected += polygon.ring_.size() - 2;
    }
    if (expected > map.polygons_.size()) {
        local.resize(points_.size());
    }
    triangles_.reserve(expected);
    boxes.reserve(expected);
    shells_.reserve(map.polygons_.size());
    offsets_.reserve(map.polygons_.size() + 1);
    offsets_.push_back(0);
    for (uint32_t faceIndex = 0; faceIndex < map.polygons_.size(); ++faceIndex) {
        const auto&  loop        = map.polygons_[faceIndex].ring_;
        const auto   n           = loop.size();
        const double floor       = map.Length(loop.front());
        const double length      = floor * floor;
        const double minimumArea = std::max(map.area_, .5 * length);
        Point        area(0);
        double       longest = 0;
        const auto   origin  = position(loop[0]);
        for (uint32_t i = 0; i < n; ++i) {
            const auto a = loop[i], b = loop[i + 1 == n ? 0 : i + 1];
            if (i + 1 < n) {
                shells.Join(a, b);
            }
            if (n > 3) {
                local[a] = i;
            }
            const auto d = Math::Nearest::Squared(position(a) - position(b));
            if (d <= length) {
                report.degenerate_edges_.push_back({std::min(a, b), std::max(a, b)});
            }
            longest = std::max(longest, d);
            area += glm::cross(position(a) - origin, position(b) - origin);
        }
        const auto areaSquared = glm::dot(area, area);
        if (areaSquared <= std::max(4 * minimumArea * minimumArea, length * longest)) {
            report.degenerate_faces_.push_back(faceIndex);
        }

        /*
         * A nonzero triangle already has its final order. All three sides
         * belong to the original face, even when it is below the area limit.
         * Zero-area triangles still go through the unresolved-face path.
         */
        if (n == 3 && areaSquared > 0) {
            triangles_.push_back({
                {loop[0], loop[1], loop[2]},
                faceIndex, 7
            });
            auto& box = boxes.emplace_back();
            box.Extend(origin);
            box.Extend(position(loop[1]));
            box.Extend(position(loop[2]));
            offsets_.push_back(triangles_.size());
            continue;
        }

        /*
         * A diagonal shared by distinct polygons is an unintended contact. Preserve its
         * identity when emitting the triangle opposite each boundary side.
         */
        ids.clear();
        if (n != 3) {
            clip.Split(points_, loop, ids);
        }
        if (ids.size() != 3 * (n - 2)) {
            report.unresolved_faces_.push_back(faceIndex);
            if (Crossed(points_, loop)) {
                contacts.push_back({faceIndex, faceIndex});
            }
        } else {
            for (size_t i = 0; i < ids.size(); i += 3) {
                Triangle triangle{
                    {ids[i], ids[i + 1], ids[i + 2]},
                    faceIndex, 0
                };
                auto& box = boxes.emplace_back();
                for (unsigned j = 0; j < 3; ++j) {
                    box.Extend(position(ids[i + j]));
                    const auto a = local[ids[i + (j + 1) % 3]], b = local[ids[i + (j + 2) % 3]];
                    const auto gap = std::max(a, b) - std::min(a, b);
                    if (gap == 1 || gap == n - 1) {
                        triangle.edges_ |= 1u << j;
                    }
                }
                triangles_.push_back(triangle);
            }
        }
        offsets_.push_back(triangles_.size());
    }
    Ring labels = std::move(local);
    labels.assign(points_.size(), UINT32_MAX);
    for (const auto& poly : map.polygons_) {
        auto& label = labels[shells.Find(poly.ring_.front())];
        if (label == UINT32_MAX) {
            label = bounds_.size();
            bounds_.emplace_back();
            volumes_.push_back(0.);
        }
        shells_.push_back(label);
        for (auto v : poly.ring_) {
            bounds_[label].Extend(position(v));
        }
    }
    for (uint32_t i = 0; i < triangles_.size(); ++i) {
        const auto shell = shells_[triangles_[i].owner_];
        const auto o     = bounds_[shell].low_;
        const auto t     = Get(i);
        volumes_[shell] += glm::dot(t[0] - o, glm::cross(t[1] - o, t[2] - o)) / 6.;
    }
    tree_.BuildForOverlap(boxes);
    /*
     * Partition the same read-only tree traversal into disjoint query ranges.
     * FIRST must keep its serial early exit, including unresolved contacts.
     * Reentrant calls on a pool worker also stay serial.
     */
    const auto       queries        = tree_.PairQueryCount();
    constexpr size_t kQueriesPerJob = 256;
    const size_t     jobs           = first || queries < 2 * kQueriesPerJob
                                          ? 1
                                          : std::min<size_t>(Base::Concurrency(), queries / kQueriesPerJob);
    const auto       scan           = [&](size_t begin, size_t end, std::vector<Edge>& hits) {
        for (size_t q = begin; q < end; ++q) {
            tree_.OverlapPairs(boxes, q, [&](uint32_t a, uint32_t b) {
                if (first && (!hits.empty() || !contacts.empty())) {
                    return;
                }
                if (XOS::TS::Detail::TriangleContact::InvalidContact(
                        triangles_[a], triangles_[b], position)) {
                    hits.push_back({a, b});
                }
            });
            if (first && (!hits.empty() || !contacts.empty())) {
                break;
            }
        }
    };
    if (jobs == 1) {
        scan(0, queries, pairs_);
    } else {
        /*
         * Each worker owns its output. Concatenation in query order preserves
         * the first contact and all later decisions even when jobs finish out of order.
         */
        std::vector<std::vector<Edge>> groups(jobs);
        Base::ParallelFor(jobs, 1, [&](size_t job) {
            /*
             * Keep the growing size and capacity on the worker stack. Adjacent
             * vector headers would otherwise contend on every detected contact.
             */
            std::vector<Edge> localHits;
            scan(queries * job / jobs, queries * (job + 1) / jobs, localHits);
            groups[job] = std::move(localHits);
        });
        size_t count = 0;
        for (const auto& group : groups) {
            count += group.size();
        }
        pairs_.reserve(count);
        for (const auto& group : groups) {
            pairs_.insert(pairs_.end(), group.begin(), group.end());
        }
    }
    if (query != ContactQuery::PAIRS && !pairs_.empty()) {
        contacts.reserve(contacts.size() + pairs_.size());
        for (const auto& [a, b] : pairs_) {
            const auto left = triangles_[a].owner_, right = triangles_[b].owner_;
            contacts.push_back({std::min(left, right), std::max(left, right)});
        }
    }
    if (!contacts.empty()) {
        Groups(map, contacts, report);
    }
    auto& edges = report.degenerate_edges_;
    std::ranges::sort(edges);
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    return report.unresolved_faces_.empty() && !triangles_.empty();
}

/**
 * @brief Counts one half-open ray hit normalized to the shell's outward orientation.
 * @param id Triangle in the indexed candidate.
 * @param point Ray origin away from the tested boundary.
 * @param axis Positive coordinate ray direction.
 * @return One for an exit, minus one for an entry or zero for a miss.
 */
int Geometry::Crossing(uint32_t id, const Point& point, unsigned axis) const {
    auto t = Get(id);
    for (auto& p : t) {
        p -= point;
        if (axis == 1) {
            p = Point(p.y, p.z, p.x);
        }
        if (axis == 2) {
            p = Point(p.z, p.x, p.y);
        }
    }
    const auto normal = glm::cross(t[1] - t[0], t[2] - t[0]);
    if (normal.x == 0 || glm::dot(normal, t[0]) / normal.x <= 0) {
        return 0;
    }
    if (normal.x < 0) {
        std::swap(t[1], t[2]);
    }

    /*
     * Evaluate shared projected edges in the same order on both incident triangles.
     * Otherwise fused multiply-add can round the two determinants to the same sign.
     */
    for (unsigned side = 0; side < 3; ++side) {
        const auto   from       = t[side];
        const auto   to         = t[(side + 1) % 3];
        const bool   forward    = from.y < to.y || (from.y == to.y && from.z < to.z);
        const auto   low        = forward ? from : to;
        const auto   high       = forward ? to : from;
        const double signedArea = low.y * high.z - low.z * high.y;
        if (forward ? signedArea < 0 : signedArea >= 0) {
            return 0;
        }
    }
    const auto label = shells_[triangles_[id].owner_];
    return (normal.x > 0) == (volumes_[label] > 0) ? 1 : -1;
}

/**
 * @brief Counts crossings of a coordinate ray using a half-open projection.
 * @param point Query position off the tested shells.
 * @param shell Ignored source shell.
 * @param cluster Optional component labels. Only shells in the same cluster contribute.
 * @param includeSource Include the source for probes strictly off a self-intersecting shell.
 * @param axis Positive coordinate direction of the ray.
 * @return Odd nesting depth for independent shells, or inclusion in any crossing solid.
 */
bool Geometry::Inside(
    const Point&              point,
    uint32_t                  shell,
    std::span<const uint32_t> cluster,
    bool                      includeSource,
    unsigned                  axis) const {
    Bounds ray;
    ray.Extend(point);
    ray.high_[axis] = std::numeric_limits<double>::infinity();
    int winding     = 0;
    tree_.Overlap(ray, 0, [&](uint32_t i) {
        const auto label = shells_[triangles_[i].owner_];
        if ((!includeSource && label == shell) ||
            (!cluster.empty() && cluster[shell] != cluster[label])) {
            return;
        }
        winding += Crossing(i, point, axis);
    });
    if (includeSource) {
        return winding > 0;
    }
    return cluster.empty() ? winding % 2 != 0 : winding != 0;
}

/**
 * @brief Detects reversed shells and cavities after contact exclusion.
 * @param report Receives representatives and face ids in working order.
 */
void Geometry::Orientation(Report& report) const {
    /*
     * A shell's first polygon determines the ray origin. Keep exactly those
     * origins and emit both diagnostics in face order after the read-only tests.
     */
    std::vector<int8_t> flip(bounds_.size(), -1);
    constexpr size_t    kShellGrain = 32;
    if (bounds_.size() >= 2 * kShellGrain && Base::Concurrency() > 1) {
        Ring first;
        first.reserve(bounds_.size());
        for (uint32_t face = 0; face < shells_.size(); ++face) {
            if (shells_[face] == first.size()) {
                first.push_back(face);
                if (volumes_[shells_[face]] == 0 || !std::isfinite(volumes_[shells_[face]])) {
                    report.zero_volume_shells_.push_back(face);
                }
            }
        }
        Base::ParallelFor(first.size(), kShellGrain, [&](size_t s) {
            flip[s] = (volumes_[s] < 0) != Inside(Get(offsets_[first[s]])[0], s);
        });
    }
    for (uint32_t faceIndex = 0; faceIndex < shells_.size(); ++faceIndex) {
        const auto s = shells_[faceIndex];
        if (flip[s] < 0) {
            if (volumes_[s] == 0 || !std::isfinite(volumes_[s])) {
                report.zero_volume_shells_.push_back(faceIndex);
            }
            flip[s] =
                (volumes_[s] < 0) != (bounds_.size() > 1 && Inside(Get(offsets_[faceIndex])[0], s));
        }
        if (flip[s]) {
            report.reversed_faces_.push_back(faceIndex);
        }
    }
}

}
