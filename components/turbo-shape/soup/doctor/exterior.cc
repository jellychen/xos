/**
 * @file exterior.cc
 * @brief Extracts visible polygon patches from locally intersecting closed shells.
 */

#include "repair.h"
#include "components.h"
#include "material.h"
#include "base/math/nearest.h"

#include <algorithm>
#include <limits>
#include <map>
#include <set>

namespace XOS::TS::SoupDoctor::Detail {
/**
 * @brief Traces the only simple perimeter left after cancelling internal fragment edges.
 * @param fragments Oriented polygons that use the same indices along shared sides.
 * @return Empty for competing successors, holes, open chains or multiple loops.
 */
Ring TracePerimeter(std::span<const Ring> fragments) {
    Arena               scratch;
    std::pmr::set<Edge> boundary{scratch.Resource()};
    for (const auto& piece : fragments) {
        if (piece.size() < 3) {
            return {};
        }
        auto a = piece.back();
        for (auto b : piece) {
            if (!boundary.erase({b, a}) && !boundary.insert({a, b}).second) {
                return {};
            }
            a = b;
        }
    }
    if (boundary.size() < 3) {
        return {};
    }
    std::pmr::map<uint32_t, uint32_t> next{scratch.Resource()};
    for (const auto& [a, b] : boundary) {
        if (!next.emplace(a, b).second) {
            return {};
        }
    }
    Ring ring;
    auto v = next.begin()->first;
    do {
        const auto it = next.find(v);
        if (it == next.end()) {
            return {};
        }
        ring.push_back(v);
        v = it->second;
        next.erase(it);
    } while (v != ring.front());
    return next.empty() ? ring : Ring{};
}

namespace {

using Cell = std::vector<Point>;

/**
 * @brief Subdivides convex cells only across a true sign change, sharing the cut point.
 * @param cells Temporary fragments of one source triangle.
 * @param origin Pivot on a cutting plane.
 * @param normal Unit normal of that plane.
 * @param epsilon Arithmetic uncertainty in model units.
 * @return False if the arrangement exceeds the per-triangle work budget.
 */
bool Partition(std::vector<Cell>& cells, Point origin, Point normal, double epsilon) {
    const auto n = cells.size();
    for (size_t i = 0; i < n; ++i) {
        auto&      cell     = cells[i];
        const auto distance = [&](Point p) {
            const double d = glm::dot(p - origin, normal);
            return std::abs(d) <= epsilon ? 0. : d;
        };
        bool below = false, above = false;
        for (auto p : cell) {
            const auto d = distance(p);
            below |= d < 0;
            above |= d > 0;
        }
        if (!below || !above) {
            continue;
        }
        if (cells.size() >= 4096) {
            return false;
        }
        Cell left, right;
        auto a = cell.back();
        auto x = distance(a);
        for (const auto& b : cell) {
            const auto y = distance(b);
            if (x * y < 0) {
                const auto p = a + (b - a) * (x / (x - y));
                left.push_back(p);
                right.push_back(p);
            }
            if (y <= 0) {
                left.push_back(b);
            }
            if (y >= 0) {
                right.push_back(b);
            }
            a = b;
            x = y;
        }
        cell = std::move(left);
        cells.push_back(std::move(right));
    }
    return true;
}

/**
 * @brief Cancels internal subdivision edges only within one planar source face.
 * @param fragments Oriented fragments whose boundaries share identical vertex numbers.
 * @param points Candidate positions.
 * @param epsilon Maximum distance to the original plane.
 * @param normal Initial oriented face normal.
 * @return One simple contour or an empty ring for multiple cycles, holes or folds.
 */
Ring Rejoin(
    const std::vector<Ring>&  fragments,
    const std::vector<Point>& points,
    double                    epsilon,
    Point                     normal) {
    const auto start = points[fragments.front().front()];
    for (const auto& piece : fragments) {
        for (auto v : piece) {
            if (std::abs(glm::dot(points[v] - start, normal)) > epsilon) {
                return {};
            }
        }
    }
    return TracePerimeter(fragments);
}

/**
 * @brief Inserts matching edge samples before canceling internal cuts.
 * @param ring One retained polygon fragment.
 * @param points Shared coordinates.
 * @param tree Search tree of seam vertices.
 * @param seam Point id per tree entry.
 * @param epsilon Maximum arithmetic gap to the edge.
 */
void Conform(
    Ring&                     ring,
    const std::vector<Point>& points,
    const BoxTree&            tree,
    const Ring&               seam,
    double                    epsilon) {
    Ring result(ring.get_allocator());
    result.reserve(ring.size());
    std::vector<std::pair<double, uint32_t>> interior;
    for (size_t i = 0; i < ring.size(); ++i) {
        const auto a = ring[i], b = ring[(i + 1) % ring.size()];
        result.push_back(a);
        const auto   d      = points[b] - points[a];
        const double length = glm::dot(d, d);
        Bounds       box;
        box.Extend(points[a]);
        box.Extend(points[b]);
        interior.clear();
        tree.Overlap(box, epsilon, [&](uint32_t entry) {
            const auto v = seam[entry];
            if (v == a || v == b) {
                return;
            }
            const auto r = points[v] - points[a];
            const auto t = glm::dot(r, d);
            if (t > 0 && t < length && glm::length(r - d * (t / length)) <= epsilon) {
                interior.emplace_back(t, v);
            }
        });
        std::ranges::sort(interior);
        for (auto entry : interior) {
            result.push_back(entry.second);
        }
    }
    ring.swap(result);
}

/**
 * @brief Drops a construction point only if all incident faces continue straight through it.
 * @param polygons Candidate loops.
 * @param points Double precision working coordinates.
 * @param original Count of protected preexisting vertex slots.
 * @param epsilon Distance to the supporting segment.
 */
void Simplify(
    std::vector<Polygon>&     polygons,
    const std::vector<Point>& points,
    size_t                    original,
    double                    epsilon) {
    std::vector<bool> keep(points.size());
    for (const auto& polygon : polygons) {
        const auto& ring = polygon.ring_;
        for (size_t i = 0; i < ring.size(); ++i) {
            const auto v = ring[i];
            if (v >= original && !keep[v]) {
                const auto a = points[ring[(i + ring.size() - 1) % ring.size()]];
                const auto b = points[ring[(i + 1) % ring.size()]];
                keep[v] =
                    ring.size() == 3 ||
                    glm::length(points[v] - Math::Nearest::OnSegment(points[v], a, b)) > epsilon;
            }
        }
    }
    for (auto& polygon : polygons) {
        std::erase_if(polygon.ring_, [&](auto v) { return v >= original && !keep[v]; });
    }
}

}

/**
 * @brief Removes internal cuts exposed by the contraction of short generated edges.
 * @param map Clipped surface with original source ids still in face order.
 * @param original Points predating the intersection.
 */
void RejoinCuts(PolygonMap& map, size_t original) {
    std::vector<Point> points;
    std::vector<Ring>  pieces;
    bool               changed = false;
    for (size_t begin = 0, end = 0; begin < map.polygons_.size(); begin = end) {
        const auto owner = map.polygons_[begin].owner_;
        end              = begin + 1;
        if (owner == UINT32_MAX) {
            continue;
        }
        while (end < map.polygons_.size() && map.polygons_[end].owner_ == owner) {
            ++end;
        }
        if (end == begin + 1) {
            continue;
        }
        Point normal(0);
        bool  thin = false;
        for (size_t i = begin; i < end; ++i) {
            const auto& loop = map.polygons_[i].ring_;
            const Point a    = map.points_[loop.front()];
            Point       area(0);
            double      longest = 0;
            for (size_t j = 0; j < loop.size(); ++j) {
                const Point p = map.points_[loop[j]], q = map.points_[loop[(j + 1) % loop.size()]];
                area += glm::cross(p - a, q - a);
                longest = std::max(longest, Math::Nearest::Squared(p - q));
            }
            if (Math::Nearest::Squared(area) > Math::Nearest::Squared(normal)) {
                normal = area;
            }
            thin |= Math::Nearest::Squared(area) <=
                    std::max(4 * map.area_ * map.area_, map.length_ * map.length_ * longest);
        }
        if (!thin || !(glm::length(normal) > 0)) {
            continue;
        }
        if (points.empty()) {
            points.assign(map.points_.begin(), map.points_.end());
        }
        pieces.clear();
        for (size_t i = begin; i < end; ++i) {
            pieces.push_back(map.polygons_[i].ring_);
        }
        auto joined = Rejoin(pieces, points, map.length_, glm::normalize(normal));
        if (joined.empty()) {
            continue;
        }
        map.polygons_[begin].ring_ = std::move(joined);
        for (size_t i = begin + 1; i < end; ++i) {
            map.polygons_[i].ring_.clear();
        }
        changed = true;
    }
    if (changed) {
        std::erase_if(map.polygons_, [](const auto& polygon) { return polygon.ring_.empty(); });
        Simplify(map.polygons_, points, original, map.length_);
    }
}

/**
 * @brief Partitions contact faces and classifies visible cells against crossing components.
 * @param map Unpublished polygon buffers.
 * @param geometry Complete contact pairs, triangle positions and shell labels.
 * @param options Optional shell role hints from the original input.
 * @param details Receives ambiguous shell representatives on classification failure.
 * @return False for an unresolved polygon fold, ambiguous fragment or empty result.
 */
bool Exterior(
    PolygonMap&     map,
    const Geometry& geometry,
    const Options&  options,
    RepairDetails&  details) {
    const auto        count = map.polygons_.size();
    Components        components(geometry.volumes_.size());
    std::vector<bool> active(geometry.volumes_.size());
    std::vector<bool> folded(geometry.volumes_.size());
    std::vector<Ring> cutters(count);
    for (const auto& [a, b] : geometry.pairs_) {
        const auto x = geometry.triangles_[a].owner_, y = geometry.triangles_[b].owner_;
        const auto u = geometry.shells_[x], v = geometry.shells_[y];
        if (u == v) {
            if (x == y || !std::isfinite(geometry.volumes_[u]) || geometry.volumes_[u] == 0.) {
                return false;
            }
            folded[u] = true;
        }
        active[u] = active[v] = true;
        components.Join(u, v);
        cutters[x].push_back(b);
        cutters[y].push_back(a);
    }
    /*
     * Shared cut points must survive the tolerance of the merged shell.
     * Unrelated, potentially much larger components never set this floor.
     */
    if (!map.lengths_.empty()) {
        for (size_t face = 0; face < count; ++face) {
            if (active[geometry.shells_[face]]) {
                map.length_ = std::max(map.length_, map.Length(map.polygons_[face].ring_.front()));
            }
        }
    }
    Material material;
    if (!material.Build(geometry, map, options, details)) {
        return false;
    }

    Ring   labels(active.size());
    Bounds bounds;
    for (uint32_t i = 0; i < labels.size(); ++i) {
        labels[i] = components.Find(i);
        bounds.Extend(geometry.bounds_[i]);
    }

    /*
     * Keep each source point in its original coordinates. A shared intersection can
     * round to neighboring bins when computed from opposite sides. Query every bin
     * touched by the tolerance box and verify distance before sharing a vertex.
     */
    const auto   extent  = bounds.high_ - bounds.low_;
    const double epsilon = std::max(
        glm::length(extent) * 1.e-11,
        16 * std::numeric_limits<double>::epsilon() *
            std::max(glm::length(bounds.high_), glm::length(bounds.low_)));
    if (!(epsilon > 0)) {
        return false;
    }

    /*
     * Avoid traversing every repeated crossing along a long extrusion.
     * A cyclic projection keeps the winding convention identical on each axis.
     */
    const unsigned shortest = extent.y < extent.z ? 1 : 2;
    const unsigned axis     = extent.x > 2 * extent[shortest] ? shortest : 0;
    const auto     inside   = [&](Point point, uint32_t shell) {
        if (material.nested_) {
            return material.Contains(geometry, point, axis);
        }
        return geometry.Inside(point, shell, labels, folded[shell], axis);
    };

    using Bin = std::array<int64_t, 3>;
    std::vector<Point>                points(map.points_.begin(), map.points_.end());
    Arena                             scratch;
    std::pmr::multimap<Bin, uint32_t> ids{scratch.Resource()};
    const double                      inverseWidth = 1. / (16 * epsilon);
    const auto                        bin          = [&](const Point& point) {
        const auto cell = glm::floor((point - bounds.low_) * inverseWidth);
        return Bin{int64_t(cell.x), int64_t(cell.y), int64_t(cell.z)};
    };

    const auto intern = [&](Point point, uint32_t source = UINT32_MAX) {
        const auto low  = bin(point - epsilon);
        const auto high = bin(point + epsilon);
        for (auto x = low[0]; x <= high[0]; ++x) {
            for (auto y = low[1]; y <= high[1]; ++y) {
                auto entry = ids.lower_bound({x, y, low[2]});
                while (entry != ids.end() && entry->first[0] == x && entry->first[1] == y &&
                       entry->first[2] <= high[2]) {
                    const auto index = entry->second;
                    if (Math::Nearest::Squared(points[index] - point) <= epsilon * epsilon) {
                        return index;
                    }
                    ++entry;
                }
            }
        }

        if (source == UINT32_MAX) {
            source = points.size();
            points.push_back(point);
        }
        ids.emplace(bin(point), source);
        return source;
    };

    for (uint32_t faceIndex = 0; faceIndex < count; ++faceIndex) {
        if (!cutters[faceIndex].empty()) {
            for (auto vertex : map.polygons_[faceIndex].ring_) {
                intern(points[vertex], vertex);
            }
        }
    }

    std::vector<std::vector<Ring>> retained(count);
    std::vector<Point>             normals(count);
    for (uint32_t faceIndex = 0; faceIndex < count; ++faceIndex) {
        const auto  shell    = geometry.shells_[faceIndex];
        const auto& original = map.polygons_[faceIndex].ring_;
        if (!active[shell]) {
            retained[faceIndex].push_back(original);
            continue;
        }
        const auto start = geometry.offsets_[faceIndex], end = geometry.offsets_[faceIndex + 1];
        const bool inward    = (geometry.volumes_[shell] < 0) != material.IsCavity(shell);
        const bool probeBoth = folded[shell] || material.nested_;
        if (cutters[faceIndex].empty()) {
            const auto p      = geometry.Get(start);
            const auto center = p[0] + ((p[1] - p[0]) + (p[2] - p[0])) / 3.;
            bool       buried = false;
            if (probeBoth) {
                const auto normal = glm::normalize(glm::cross(p[1] - p[0], p[2] - p[0]));
                const auto offset = normal * (inward ? -4 * epsilon : 4 * epsilon);
                buried = inside(center + offset, shell) || !inside(center - offset, shell);
            } else {
                buried = inside(center, shell);
            }
            if (!buried) {
                retained[faceIndex].push_back(original);
                auto& ring = retained[faceIndex].back();
                if (inward) {
                    std::reverse(ring.begin() + 1, ring.end());
                }
            }
            continue;
        }
        auto& cuts = cutters[faceIndex];
        std::ranges::sort(cuts);
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        for (auto i = start; i < end; ++i) {
            auto t = geometry.Get(i);
            if (inward) {
                std::swap(t[1], t[2]);
            }
            const auto normal  = glm::normalize(glm::cross(t[1] - t[0], t[2] - t[0]));
            normals[faceIndex] = normal;
            std::vector<Cell> cells{Cell(t.begin(), t.end())};
            Ring              coplanar;
            for (auto j : cuts) {
                const auto q     = geometry.Get(j);
                const auto plane = glm::normalize(glm::cross(q[1] - q[0], q[2] - q[0]));
                if (glm::length(glm::cross(normal, plane)) > 1.e-12) {
                    if (!Partition(cells, q[0], plane, epsilon)) {
                        return false;
                    }
                } else if (std::abs(glm::dot(q[0] - t[0], normal)) <= epsilon) {
                    coplanar.push_back(j);
                    for (unsigned k = 0; k < 3; ++k) {
                        const auto axis = glm::normalize(glm::cross(plane, q[(k + 1) % 3] - q[k]));
                        if (!Partition(cells, q[k], axis, epsilon)) {
                            return false;
                        }
                    }
                }
            }
            for (const auto& cell : cells) {
                const auto origin = cell.front();
                Point      center(0);
                for (auto p : cell) {
                    center += p - origin;
                }
                center = origin + center / double(cell.size());
                /*
                 * A continuous folded shell cannot be omitted from its own
                 * winding sum. Keep only transitions from material to air.
                 */
                const auto offset = normal * (4 * epsilon);
                if (inside(center + offset, shell) ||
                    (probeBoth && !inside(center - offset, shell))) {
                    continue;
                }

                /*
                 * Two coplanar owners must emit the common region only once.
                 */
                const bool duplicate = std::ranges::any_of(coplanar, [&](auto j) {
                    const auto q     = geometry.Get(j);
                    const auto other = geometry.shells_[geometry.triangles_[j].owner_];
                    return (other < shell || (other == shell && j < i)) &&
                           glm::length(
                               center - Math::Nearest::OnTriangle(center, q[0], q[1], q[2])) <=
                               epsilon;
                });
                if (!duplicate) {
                    auto& ring = retained[faceIndex].emplace_back();
                    ring.reserve(cell.size());
                    for (auto p : cell) {
                        const auto vertex = intern(p);
                        ring.push_back(vertex);
                        if (vertex >= map.points_.size() &&
                            map.polygons_[faceIndex].owner_ == UINT32_MAX) {
                            map.cap_samples_.try_emplace(vertex, geometry.triangles_[i].vertices_);
                        }
                    }
                }
            }
        }
    }

    /*
     * Propagate T-junction samples to both neighboring outlines, then dissolve only
     * construction diagonals whose two sides have the very same original owner.
     */
    Ring                seam;
    std::vector<Bounds> boxes;
    for (const auto& entry : ids) {
        seam.push_back(entry.second);
        boxes.emplace_back().Extend(points[entry.second]);
    }
    BoxTree tree;
    tree.Build(boxes);
    /*
     * A cut across a triangulated planar source may pass arbitrarily close to
     * an internal diagonal endpoint. Assemble all pieces of that source before
     * simplification so the diagonal cannot create a short physical edge.
     * Rejoin still requires one simple coplanar contour. Warped faces retain
     * their original triangles, and neighboring polygon owners never merge.
     */
    for (uint32_t begin = 0; begin < count;) {
        const auto owner = map.polygons_[begin].owner_;
        uint32_t   end   = begin + 1;
        if (owner != UINT32_MAX) {
            while (end < count && map.polygons_[end].owner_ == owner) {
                ++end;
            }
        }
        if (end > begin + 1) {
            for (auto face = begin; face < end; ++face) {
                if (cutters[face].empty()) {
                    continue;
                }
                normals[begin] = normals[face];
                for (auto source = begin + 1; source < end; ++source) {
                    for (auto& piece : retained[source]) {
                        retained[begin].push_back(std::move(piece));
                    }
                    retained[source].clear();
                }
                break;
            }
        }
        begin = end;
    }

    std::vector<Polygon> result;
    result.reserve(count);
    for (uint32_t faceIndex = 0; faceIndex < count; ++faceIndex) {
        auto& pieces = retained[faceIndex];
        if (pieces.empty()) {
            continue;
        }
        if (active[geometry.shells_[faceIndex]]) {
            for (auto& ring : pieces) {
                Conform(ring, points, tree, seam, epsilon);
            }
        }
        if (pieces.size() > 1) {
            auto ring = Rejoin(pieces, points, std::max(epsilon, map.length_), normals[faceIndex]);
            if (!ring.empty()) {
                pieces.clear();
                pieces.push_back(std::move(ring));
            }
        }
        for (auto& ring : pieces) {
            /*
             * A neighboring cut can introduce extra points on a cap after
             * clipping. Recover their actual parent before releasing the index.
             */
            if (map.polygons_[faceIndex].owner_ == UINT32_MAX) {
                for (auto v : ring) {
                    if (v < map.points_.size() || map.cap_samples_.contains(v)) {
                        continue;
                    }
                    for (auto i = geometry.offsets_[faceIndex];
                         i < geometry.offsets_[faceIndex + 1];
                         ++i) {
                        const auto t = geometry.Get(i);
                        const auto q = Math::Nearest::OnTriangle(points[v], t[0], t[1], t[2]);
                        if (glm::length(points[v] - q) <= epsilon) {
                            map.cap_samples_.emplace(v, geometry.triangles_[i].vertices_);
                            break;
                        }
                    }
                }
            }
            const auto start = std::ranges::find(ring, map.polygons_[faceIndex].ring_.front());
            if (start != ring.end()) {
                std::rotate(ring.begin(), start, ring.end());
            }
            result.push_back({map.polygons_[faceIndex].owner_, std::move(ring)});
        }
    }
    Simplify(result, points, map.points_.size(), epsilon);
    for (size_t i = map.points_.size(); i < points.size(); ++i) {
        map.points_.push_back(glm::vec3(points[i]));
        map.source_vertices_.push_back(UINT32_MAX);
    }
    map.polygons_ = std::move(result);
    return !map.polygons_.empty();
}

}
