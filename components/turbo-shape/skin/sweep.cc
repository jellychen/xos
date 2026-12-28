/**
 * @file sweep.cc
 * @brief Sweeps rectangular rings across bends, loops and branch collars.
 */

#include "junction.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Skin::Detail {
namespace {

/**
 * @brief Forms four corners around an outward normal.
 * @param center Section center or offset from a branch node.
 * @param axis Unit plane normal.
 * @param across Transported first axis before the bend projection.
 * @param radius Positive section half widths.
 * @return Counterclockwise corners viewed from the tip of the normal.
 */
std::array<glm::dvec3, 4>
Corners(glm::dvec3 center, glm::dvec3 axis, glm::dvec3 across, glm::dvec2 radius) {
    /*
     * Project into the bisector plane so the two spans share one ring.
     */
    const auto y = glm::normalize(glm::cross(axis, across));
    const auto u = glm::cross(y, axis) * radius.x, v = y * radius.y;
    return {center - u - v, center + u - v, center + u + v, center - u + v};
}

/**
 * @brief Chooses a common setback that keeps every branch ring on a supporting plane.
 * @param network Indexed port directions.
 * @param node Branch node index.
 * @return Positive distance in model units or zero for incompatible tangents.
 */
double Setback(const Network& network, uint32_t node) {
    /*
     * Bound each rectangle's support in all other branch directions. Equal
     * setbacks make the clearance proportional to one minus their cosine.
     */
    const auto radius   = network.graph_.nodes_[node].radius_;
    const auto ids      = network.Incident(node);
    double     distance = std::max(radius.x, radius.y);
    for (auto id : ids) {
        const auto& a = network.ports_[id];
        const auto  y = glm::cross(a.axis_, a.across_);
        for (auto other : ids) {
            if (id == other) {
                continue;
            }
            const auto   b   = network.ports_[other].axis_;
            const double gap = 1 - glm::dot(a.axis_, b);
            if (gap < 1e-10) {
                return 0;
            }
            const double reach =
                std::abs(glm::dot(a.across_, b)) * radius.x + std::abs(glm::dot(y, b)) * radius.y;
            distance = std::max(distance, reach / gap);
        }
    }
    return distance * 1.04;
}

/**
 * @brief Emits the section at a leaf, bend or fork.
 * @param network Prepared graph receiving the new ring indices.
 * @param node Section owner.
 * @param rings Shared scratch space sized for the largest branch.
 * @param mesh Packed destination.
 * @return True if the section leaves valid openings for its incident spans.
 */
bool Section(Network& network, uint32_t node, std::pmr::vector<glm::dvec3>& rings, Mesh& mesh) {
    /*
     * Each shared bend has exactly two uses with opposite winding.
     */
    const auto& source = network.graph_.nodes_[node];
    const auto  ids    = network.Incident(node);
    const auto  first  = uint32_t(mesh.points_.size());
    auto&       a      = network.ports_[ids.front()];
    if (ids.size() <= 2) {
        a.ring_   = first;
        auto axis = a.axis_;
        if (ids.size() == 2) {
            auto& b    = network.ports_[ids.back()];
            b.ring_    = first;
            b.reverse_ = true;
            if (glm::dot(axis, b.axis_) > 1 - 1e-10) {
                return false;
            }
            axis = glm::normalize(axis - b.axis_);
        } else {
            mesh.quads_.insert(mesh.quads_.end(), {first + 3, first + 2, first + 1, first});
        }
        for (auto p : Corners(source.position_, axis, a.across_, source.radius_)) {
            mesh.points_.emplace_back(p);
        }
        return true;
    }

    /*
     * A collar needs all branch corners at once. Every fork reuses this storage.
     */
    const double distance = Setback(network, node);
    if (!(distance > 0)) {
        return false;
    }
    rings.clear();
    for (auto id : ids) {
        auto& port = network.ports_[id];
        port.ring_ = uint32_t(mesh.points_.size());
        for (auto p : Corners(distance * port.axis_, port.axis_, port.across_, source.radius_)) {
            rings.push_back(p);
            mesh.points_.emplace_back(source.position_ + p);
        }
    }
    return Join(rings, source, first, mesh);
}

/**
 * @brief Matches ring corners by minimum squared travel with fixed relative orientation.
 * @param a First endpoint port.
 * @param b Opposite endpoint port.
 * @param mesh Packed rings and polygon output.
 * @param bands Number of spans along this edge.
 * @return False when branch collars have consumed or reversed the connecting wall.
 */
bool Bridge(const Port& a, const Port& b, Mesh& mesh, uint32_t bands) {
    /*
     * Work with indices rather than pointers because new intermediate rings may grow the buffer.
     */
    const auto&             points = mesh.points_;
    std::array<uint32_t, 4> start, end;
    for (unsigned j = 0; j < 4; ++j) {
        start[j] = a.ring_ + (a.reverse_ ? 3 - j : j);
        end[j]   = b.ring_ + (b.reverse_ ? j : 3 - j);
    }
    double   best  = std::numeric_limits<double>::infinity();
    unsigned shift = 0;
    for (unsigned k = 0; k < 4; ++k) {
        double score = 0;
        for (unsigned j = 0; j < 4; ++j) {
            const auto d = glm::dvec3(points[start[j]]) - glm::dvec3(points[end[(j + k) % 4]]);
            score += glm::dot(d, d);
        }
        if (score < best) {
            best  = score;
            shift = k;
        }
    }
    std::rotate(end.begin(), end.begin() + shift, end.end());
    for (unsigned j = 0; j < 4; ++j) {
        if (!(glm::dot(glm::dvec3(points[end[j]]) - glm::dvec3(points[start[j]]), a.axis_) > 0)) {
            return false;
        }
    }

    /*
     * Reuse both endpoint rings. Interpolate only interior sections, avoiding seam copies.
     */
    auto previous = start;
    for (uint32_t row = 1; row <= bands; ++row) {
        auto next = end;
        if (row < bands) {
            for (unsigned j = 0; j < 4; ++j) {
                next[j] = uint32_t(mesh.points_.size());
                mesh.points_.emplace_back(glm::mix(
                    glm::dvec3(points[start[j]]), glm::dvec3(points[end[j]]), double(row) / bands));
            }
        }
        for (unsigned j = 0; j < 4; ++j) {
            const auto k = (j + 1) % 4;
            mesh.quads_.insert(mesh.quads_.end(), {previous[j], previous[k], next[k], next[j]});
        }
        previous = next;
    }
    return true;
}

}

/**
 * @brief Computes the longitudinal density and stages a connected polygon cage.
 * @param network Mutable edge-to-ring mapping.
 * @param options Maximum band and face counts.
 * @param mesh Empty buffers private to this attempt.
 * @return CAGE if complete, LIMIT for excessive density or UNSAFE for a failed joint.
 */
Status Sweep(Network& network, const Options& options, Mesh& mesh) {
    /*
     * Reserve capacity once from exact band counts and the triangulated hull bound.
     */
    const auto&                nodes = network.graph_.nodes_;
    const auto&                edges = network.graph_.edges_;
    std::pmr::vector<uint32_t> bands(mesh.points_.get_allocator().resource());
    bands.reserve(edges.size());
    size_t faces = 0, vertices = 0, collars = 0, maxDegree = 0;
    for (uint32_t i = 0; i < nodes.size(); ++i) {
        const size_t degree = network.Incident(i).size();
        vertices += degree > 2 ? 4 * degree : 4;
        faces += degree == 1;
        if (degree > 2) {
            maxDegree = std::max(maxDegree, degree);

            /*
             * A one-sided hub can add one rear vertex and two extra hull facets.
             */
            ++vertices;
            collars += 6 * degree - 2;
        }
    }
    for (auto edge : edges) {
        const auto&  a = nodes[edge.x];
        const auto&  b = nodes[edge.y];
        const double width =
            std::max(a.radius_.x, a.radius_.y) + std::max(b.radius_.x, b.radius_.y);
        const double length = glm::distance(a.position_, b.position_);
        const auto   count =
            uint32_t(std::clamp(std::ceil(length / width), 1.0, double(options.max_bands_)));
        faces += 4ull * count;
        vertices += 4ull * (count - 1);
        if (faces > options.max_faces_ || vertices >= UINT32_MAX ||
            faces + collars >= UINT32_MAX / 4) {
            return Status::LIMIT;
        }
        bands.push_back(count);
    }

    /*
     * Bound the quadratic supporting-plane search on extremely dense hubs.
     * Use a single scratch allocation for all other branch rings.
     */
    constexpr size_t kMaxDegree = 256;
    if (maxDegree > kMaxDegree) {
        return Status::UNSAFE;
    }
    std::pmr::vector<glm::dvec3> rings(mesh.points_.get_allocator().resource());
    if (maxDegree) {
        rings.reserve(4 * maxDegree + 1);
    }
    mesh.points_.reserve(vertices);
    mesh.quads_.reserve(4 * faces + 2 * collars);
    mesh.triangles_.reserve(3 * collars);
    for (uint32_t i = 0; i < nodes.size(); ++i) {
        if (!Section(network, i, rings, mesh)) {
            return Status::UNSAFE;
        }
    }
    for (size_t i = 0; i < edges.size(); ++i) {
        if (!Bridge(network.ports_[2 * i], network.ports_[2 * i + 1], mesh, bands[i])) {
            return Status::UNSAFE;
        }
    }
    return mesh.quads_.size() / 4 + mesh.triangles_.size() / 3 <= options.max_faces_
               ? Status::CAGE
               : Status::LIMIT;
}

}
