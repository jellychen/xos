/**
 * @file separate.cc
 * @brief Restricts clearance edits to coincident fans and isolated self-crossing spikes.
 */

#include "repair.h"

#include "base/math/nearest.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Restricts a clearance move by nearby nonincident walls as well as incident edges.
 * @param geometry Original contact index.
 * @param vertex Vertex on a split fan.
 * @param edge Shortest incident side before adding narrow support strips.
 * @param reach Largest useful search radius for this perturbation.
 * @return Local feature size excluding already coincident fan copies.
 */
double FeatureSize(const Geometry& geometry, uint32_t vertex, double edge, double reach) {
    const Point origin = geometry.points_[vertex];
    Bounds      box;
    box.Extend(origin);
    double size = edge;
    geometry.tree_.Overlap(box, std::min(edge, reach), [&](uint32_t id) {
        const auto triangle = geometry.Get(id);
        if (std::ranges::find(triangle, origin) != triangle.end()) {
            return;
        }
        const auto closest =
            Math::Nearest::OnTriangle(origin, triangle[0], triangle[1], triangle[2]);
        const auto distance = glm::distance(origin, closest);
        if (distance > 0.) {
            size = std::min(size, distance);
        }
    });
    return size;
}

/**
 * @brief Marks vertices of protected faces before considering a displacement.
 * @param map Unmodified point and polygon buffers.
 * @param options Face locks in the original numbering.
 * @return One lock per working point.
 */
std::vector<bool> Locks(const PolygonMap& map, const Options& options) {
    std::vector<bool> locked(map.points_.size());
    if (options.protected_faces_.empty()) {
        return locked;
    }

    /*
     * Index locks once. Every output fragment inherits the protection of its source.
     */
    const auto        largest = *std::ranges::max_element(options.protected_faces_);
    std::vector<bool> protectedFaces(size_t(largest) + 1);
    for (auto face : options.protected_faces_) {
        protectedFaces[face] = true;
    }
    for (const auto& polygon : map.polygons_) {
        if (polygon.owner_ == UINT32_MAX) {
            continue;
        }
        const auto source = map.source_faces_[polygon.owner_];
        if (source <= largest && protectedFaces[source]) {
            for (auto vertex : polygon.ring_) {
                locked[vertex] = true;
            }
        }
    }
    return locked;
}

/**
 * @brief Nudges a contact by one representable step along its strongest inward axis.
 * @param position Published coordinates of the contact.
 * @param delta Maximum allowable inward displacement.
 * @return Trial position, subject to the same contact checks as larger movements.
 */
glm::vec3 Nudge(glm::vec3 position, const Point& delta) {
    int axis = 0;
    for (int component = 1; component < 3; ++component) {
        if (std::abs(delta[component]) > std::abs(delta[axis])) {
            axis = component;
        }
    }
    const auto direction =
        std::copysign(std::numeric_limits<float>::infinity(), float(delta[axis]));
    const auto next = std::nextafter(position[axis], direction);
    if (std::abs(double(next) - position[axis]) <= glm::length(delta)) {
        position[axis] = next;
    }
    return position;
}

/**
 * @brief Rechecks all triangles, including neighbors on other components.
 * @param map Candidate with provisional displacements.
 * @param geometry Receives the checked index of the accepted trial.
 * @param touched Moved fan vertices. Empty requires global clearance.
 * @return True if every modified face is clear and all other contacts remain indexed.
 */
bool Clear(const PolygonMap& map, Geometry& geometry, const std::vector<bool>& touched = {}) {
    Report   report;
    Geometry candidate;
    if (!candidate.Build(map, report, ContactQuery::PAIRS) || !report.degenerate_edges_.empty() ||
        !report.degenerate_faces_.empty()) {
        return false;
    }

    /*
     * A remote shell crossing must not undo a valid local clearance. Keep its
     * contact pairs for the next stage, rejecting any involving the moved fan.
     */
    if (!candidate.pairs_.empty()) {
        if (touched.empty() || candidate.pairs_.size() >= geometry.pairs_.size()) {
            return false;
        }
        for (const auto& pair : candidate.pairs_) {
            for (auto triangle : pair) {
                const auto face = candidate.triangles_[triangle].owner_;
                for (auto vertex : map.polygons_[face].ring_) {
                    if (touched[vertex]) {
                        return false;
                    }
                }
            }
        }
    }
    geometry = std::move(candidate);
    return true;
}

}

/**
 * @brief Separates pinched stars and unfolds the most displaced local extremum.
 * @param map Private indexed polygons.
 * @param geometry Contact geometry before any displacement.
 * @param options Upper displacement bound and protected faces.
 * @param triangular Require triangulated output for new clearance strips.
 * @param details Receives accepted local displacement measurements.
 * @return True for a verified local move. Independent crossings remain in the index.
 */
bool Separate(
    PolygonMap&    map,
    Geometry&      geometry,
    const Options& options,
    bool           triangular,
    RepairDetails& details) {
    std::vector<bool> affected(map.points_.size()), touch(map.points_.size());
    Ring              mate;
    constexpr auto    multiple = UINT32_MAX - 1;
    const auto        record   = [&](uint32_t a, uint32_t b) {
        if (mate.empty()) {
            mate.assign(map.points_.size(), UINT32_MAX);
        }
        auto& v = mate[a];
        if (v == UINT32_MAX) {
            v = b;
        } else if (v != b) {
            v = multiple;
        }
    };
    bool coincident = false;
    bool folded     = false;
    for (const auto& pair : geometry.pairs_) {
        const auto& a = geometry.triangles_[pair[0]];
        const auto& b = geometry.triangles_[pair[1]];
        if (geometry.shells_[a.owner_] == geometry.shells_[b.owner_]) {
            folded = true;
            /*
             * Do not displace a distant corner merely because its parent n-gon
             * has one triangle in the contact region.
             */
            for (const auto* triangle : {&a, &b}) {
                for (auto vertex : triangle->vertices_) {
                    affected[vertex] = true;
                }
            }
        }
        for (auto vertex : a.vertices_) {
            for (auto otherVertex : b.vertices_) {
                if (vertex != otherVertex && map.points_[vertex] == map.points_[otherVertex]) {
                    record(vertex, otherVertex);
                    record(otherVertex, vertex);
                    touch[vertex] = touch[otherVertex] = true;
                    coincident                         = true;
                }
            }
        }
    }
    if (!coincident && !folded) {
        return false;
    }

    /*
     * Try resolving a folded internal diagonal before displacing the original
     * surface. Touching copies of a vertex require separate clearance.
     */
    if (folded && !coincident) {
        const auto flips = RepairDiagonals(map, geometry, options);
        details.flipped_diagonals_ += flips;
        if (flips) {
            return true;
        }
    }

    /*
     * A shared wall must disappear, not open a thin void between both shells.
     */
    for (const auto& polygon : map.polygons_) {
        if (std::ranges::all_of(polygon.ring_, [&](auto vertex) { return touch[vertex]; })) {
            return false;
        }
    }

    const auto          locked   = Locks(map, options);
    const auto          original = map.points_;
    std::vector<Point>  sums(original.size());
    std::vector<double> shortest(original.size(), std::numeric_limits<double>::infinity());
    Ring                counts(original.size());
    for (const auto& polygon : map.polygons_) {
        auto a = polygon.ring_.back();
        for (auto b : polygon.ring_) {
            const auto d    = Point(original[b]) - Point(original[a]);
            const auto size = glm::length(d);
            for (auto vertex : {a, b}) {
                if (size > 0 && !locked[vertex] && (touch[vertex] || affected[vertex])) {
                    const auto delta = vertex == a ? d : -d;
                    /*
                     * Do not shorten a shared edge while separating its adjacent fans.
                     */
                    if (!touch[a] || !touch[b]) {
                        sums[vertex] += touch[vertex] ? delta / size : delta;
                    }
                    shortest[vertex] = std::min(shortest[vertex], size);
                    ++counts[vertex];
                }
            }
            a = b;
        }
    }
    /*
     * Contact separation still needs a search radius large enough to span
     * distinct float positions in a distributed assembly. Never use that
     * radius to classify a real edge or face as degenerate.
     */
    Bounds scene;
    for (const auto& bounds : geometry.bounds_) {
        scene.Extend(bounds);
    }
    const auto tolerance =
        std::max(map.length_, options.relative_tolerance_ * glm::length(scene.high_ - scene.low_));
    const auto limit = std::min(
        options.max_deviation_,
        options.contact_clearance_ < 0 ? 4 * tolerance : options.contact_clearance_);
    /*
     * The spacing of representable coordinates can exceed the connected
     * length tolerance. Permit one actual step for an isolated pair, while
     * retaining the absolute budget and a local wall thickness bound.
     */
    const auto stepLimit = [&](uint32_t vertex) {
        const auto local   = options.max_local_motion_ * shortest[vertex];
        const auto maximum = options.contact_clearance_ < 0 ? options.max_deviation_ : limit;
        return std::min(maximum, local);
    };
    std::vector<std::pair<uint32_t, Point>> shifts;
    Ring                                    spikes;
    for (uint32_t vertex = 0; vertex < counts.size(); ++vertex) {
        if (!counts[vertex] || !(glm::length(sums[vertex]) > 0)) {
            continue;
        }
        if (touch[vertex] && limit > 0 && options.max_local_motion_ > 0) {
            const Point magnitude = glm::abs(Point(original[vertex]));
            const auto  spacing   = std::numeric_limits<float>::epsilon() *
                                 std::max({magnitude.x, magnitude.y, magnitude.z});
            const auto reach = std::max(limit, 8 * spacing) / options.max_local_motion_;
            shortest[vertex] = FeatureSize(geometry, vertex, shortest[vertex], reach);
            shifts.emplace_back(
                vertex,
                glm::normalize(sums[vertex]) *
                    std::min(limit, options.max_local_motion_ * shortest[vertex]));
        } else if (folded && affected[vertex]) {
            sums[vertex] /= counts[vertex];
            spikes.push_back(vertex);
        }
    }

    /*
     * Use the smallest tested displacement with distinct rounded points and no new contacts.
     */
    if (!shifts.empty()) {
        /*
         * A two-way contact needs only one side to move. Try a single
         * representable step along the least costly opposing coordinate
         * before moving both sides. Multiple fans still use their bisectors.
         */
        std::vector<glm::vec3> minimal;
        minimal.reserve(shifts.size());
        for (const auto& [vertex, d] : shifts) {
            const auto other = mate[vertex];
            auto       q     = original[vertex];
            if (other < multiple && (vertex > other || locked[other])) {
                auto best = std::numeric_limits<double>::infinity();
                for (unsigned axis = 0; axis < 3; ++axis) {
                    if (d[axis] * sums[other][axis] >= 0) {
                        continue;
                    }
                    const auto sign =
                        std::copysign(std::numeric_limits<float>::infinity(), float(d[axis]));
                    const auto step  = std::nextafter(original[vertex][axis], sign);
                    const auto delta = std::abs(double(step) - original[vertex][axis]);
                    const auto cost  = delta / std::abs(d[axis]);
                    if (delta >= tolerance * 1.e-6 && cost < best && delta <= stepLimit(vertex)) {
                        q       = original[vertex];
                        q[axis] = step;
                        best    = cost;
                    }
                }
            }
            minimal.push_back(q);
        }
        const auto shared = std::ranges::any_of(
            shifts, [&](const auto& pair) { return mate[pair.first] == multiple; });
        const auto simple = std::ranges::any_of(
            shifts, [&](const auto& pair) { return mate[pair.first] < multiple; });
        for (int pass = simple ? 0 : 1; pass < 2; ++pass) {
            for (double fraction : {0., .03125, .0625, .125, .25, .5, 1.}) {
                if (!pass && !shared && fraction > 0) {
                    break;
                }
                bool   changed = false;
                size_t index   = 0;
                for (const auto& [vertex, d] : shifts) {
                    const auto q = !pass && mate[vertex] < multiple ? minimal[index]
                                   : fraction == 0
                                       ? Nudge(original[vertex], d)
                                       : glm::vec3(Point(original[vertex]) + fraction * d);
                    ++index;
                    const auto allowed =
                        !pass && mate[vertex] < multiple
                            ? stepLimit(vertex)
                            : std::min(limit, options.max_local_motion_ * shortest[vertex]);
                    const auto position =
                        glm::distance(Point(q), Point(original[vertex])) <= allowed
                            ? q
                            : original[vertex];
                    changed |= position != map.points_[vertex];
                    map.points_[vertex] = position;
                }
                if (changed && Clear(map, geometry, touch)) {
                    for (const auto& shift : shifts) {
                        const auto   vertex = shift.first;
                        const double distance =
                            glm::distance(Point(map.points_[vertex]), Point(original[vertex]));
                        details.moved_vertices_ += distance > 0;
                        details.max_local_motion_ =
                            std::max(details.max_local_motion_, distance / shortest[vertex]);
                        details.max_displacement_ = std::max(details.max_displacement_, distance);
                    }
                    return true;
                }
            }
        }
        std::ranges::copy(original, map.points_.begin());
        if (RefineFans(map, geometry, options, triangular, touch, shifts, shortest, details)) {
            return true;
        }
    }
    /*
     * No one-vertex edit can resolve a collection of disjoint contacts.
     * Intersect the participating triangle vertices before trying global
     * validation, including contacts on other shells that Clear would reject.
     */
    if (!spikes.empty()) {
        const auto first = geometry.pairs_.front();
        Ring       possible;
        for (auto id : first) {
            const auto& vertices = geometry.triangles_[id].vertices_;
            possible.insert(possible.end(), vertices.begin(), vertices.end());
        }
        for (const auto& pair : geometry.pairs_) {
            std::erase_if(possible, [&](uint32_t v) {
                for (auto id : pair) {
                    const auto& vertices = geometry.triangles_[id].vertices_;
                    if (std::ranges::find(vertices, v) != vertices.end()) {
                        return false;
                    }
                }
                return true;
            });
            if (possible.empty()) {
                return false;
            }
        }
        std::erase_if(
            spikes, [&](auto v) { return std::ranges::find(possible, v) == possible.end(); });
    }
    std::ranges::sort(spikes, [&](auto a, auto b) {
        return glm::length(sums[a]) / shortest[a] > glm::length(sums[b]) / shortest[b];
    });
    for (auto vertex : spikes) {
        for (double fraction : {.25, .5, .75, 1.}) {
            const glm::vec3 q(Point(original[vertex]) + fraction * sums[vertex]);
            const auto      distance = glm::length(Point(q) - Point(original[vertex]));
            if (!distance || distance > std::min(
                                            options.max_deviation_,
                                            shortest[vertex] * options.max_local_motion_)) {
                continue;
            }
            map.points_[vertex] = q;
            if (Clear(map, geometry)) {
                details.moved_vertices_   = 1;
                details.max_displacement_ = glm::distance(Point(q), Point(original[vertex]));
                return true;
            }
        }
        map.points_[vertex] = original[vertex];
    }
    return false;
}

}
