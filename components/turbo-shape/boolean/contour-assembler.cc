/**
 * @file contour-assembler.cc
 * @brief Glues oriented polygon sides while retaining a single link cycle per point.
 */

#include "contour-assembler.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Sizes the six work arrays once for the common uncut case.
 * @param points Input point estimate.
 * @param corners Input corner estimate.
 */
void ContourAssembler::Reserve(size_t points, size_t corners) {
    heads_.reserve(points);
    paths_.reserve(points);
    last_.reserve(points);
    parents_.reserve(corners);
    chains_.reserve(corners);
    next_.reserve(corners);
}

/**
 * @brief Marks a tangent point as occupied even though it has no perimeter corners.
 * @param point Nonnegative index just obtained from the weld grid.
 * @throws SingularWeld When an active or closed vertex fan would touch the face interior.
 */
void ContourAssembler::ClaimInterior(int point) {
    if (static_cast<size_t>(point) >= paths_.size()) {
        paths_.resize(static_cast<size_t>(point) + 1);
    }
    constexpr int kInterior = -2;
    auto&         count     = paths_[point];
    if (count && count != kInterior) {
        throw SingularWeld();
    }
    count = kInterior;
}

/**
 * @brief Shortens each visited parent chain while finding its representative.
 * @param corner Active corner in a link path.
 * @return Representative with a negative path size.
 */
int ContourAssembler::Root(int corner) {
    while (parents_[corner] >= 0) {
        const int parent = parents_[corner];
        if (parents_[parent] >= 0) {
            parents_[corner] = parents_[parent];
        }
        corner = parent;
    }
    return corner;
}

/**
 * @brief Joins two incident corner paths along one newly paired edge.
 * @param a New face corner.
 * @param b Old face corner.
 * @param point Common welded point.
 * @throws SingularWeld If closing a path would leave an independent fan.
 */
void ContourAssembler::Join(int a, int b, int point) {
    a           = Root(a);
    b           = Root(b);
    auto& count = paths_[point];
    if (a == b) {
        if (count != 1) {
            throw SingularWeld();
        }
        count = -1;
        return;
    }
    if (parents_[a] > parents_[b]) {
        std::swap(a, b);
    }
    parents_[a] += parents_[b];
    parents_[b] = a;
    --count;
}

/**
 * @brief Adds one path per corner, then consumes the two endpoints of each shared side.
 * @param mesh Working contour and coordinates owned by the clipping operation.
 * @throws std::domain_error If any side would violate the oriented manifold construction.
 * @throws std::length_error If there are too many corners for signed incidence indices.
 */
void ContourAssembler::AddFace(Boundary& mesh) {
    const auto& ids   = mesh.corners_;
    const auto  first = mesh.offsets_.back();
    if (ids.size() > std::numeric_limits<int>::max()) {
        throw std::length_error("Solid corner capacity exceeded");
    }
    if (ids.size() < first + 3u) {
        throw std::domain_error("Incomplete boolean contour");
    }

    /*
     * Register all corners before closing any path. A single face cannot
     * consume the same point twice, even with different adjacent sides.
     */
    const int  end  = static_cast<int>(ids.size());
    const auto size = mesh.points_.size();
    heads_.resize(size, -1);
    paths_.resize(size);
    last_.resize(size, -1);
    parents_.resize(end, -1);
    chains_.resize(end);
    next_.resize(end);
    const glm::dvec3 origin = glm::vec3(mesh.points_[ids[first]]);
    glm::dvec3       area(0);
    for (int i = static_cast<int>(first); i < end; ++i) {
        const int j = i + 1 == end ? static_cast<int>(first) : i + 1;
        next_[i]    = j;
        const int a = ids[i], b = ids[j];
        if (last_[a] == static_cast<int>(first)) {
            throw std::domain_error("Repeated solid corner");
        }
        if (paths_[a] < 0) {
            throw SingularWeld();
        }
        occupied_ += last_[a] < 0;
        last_[a] = static_cast<int>(first);
        ++paths_[a];
        const glm::dvec3 p = glm::vec3(mesh.points_[a]), q = glm::vec3(mesh.points_[b]);
        if (p == q) {
            throw std::domain_error("Collapsed solid edge");
        }
        area += glm::cross(p - origin, q - origin);
    }
    const double squared = glm::dot(area, area);
    if (!(squared > 0) || !std::isfinite(squared)) {
        throw std::domain_error("Degenerate solid contour");
    }

    /*
     * Store the first side at its lower endpoint. A second occurrence
     * consumes it in reverse. A third occurrence has no free slot, so an
     * edge contact can never turn into two coincident copies of one edge.
     */
    for (int i = static_cast<int>(first); i < end; ++i) {
        const int j = next_[i], a = ids[i], b = ids[j];
        auto&     head = heads_[std::min(a, b)];
        int       side = head;
        while (side >= 0) {
            const auto next = next_[side];
            const int  k    = next < 0 ? ~next : next;
            if (std::max(ids[side], ids[k]) == std::max(a, b)) {
                if (next < 0 || ids[side] != b) {
                    throw SingularWeld();
                }
                Join(i, k, a);
                Join(j, side, b);
                next_[side] = ~k;
                --open_;
                break;
            }
            side = chains_[side];
        }
        if (side < 0) {
            chains_[i] = head;
            head       = i;
            ++open_;
        }
    }
    mesh.CloseLoop();
}

/**
 * @brief Closes a fully paired shell with no second topology or contact traversal.
 * @param mesh Boundary built by this instance.
 * @throws std::domain_error If clipping left an unmatched side.
 */
void ContourAssembler::Finish(Boundary& mesh) {
    if (open_) {
        throw std::domain_error("Open boolean boundary");
    }
    if (occupied_ == mesh.points_.size()) {
        return;
    }

    /*
     * Preserve order and reuse the retired incidence array for remapping.
     */
    int count = 0;
    for (size_t i = 0; i < last_.size(); ++i) {
        if (last_[i] >= 0) {
            last_[i]              = count;
            mesh.points_[count++] = mesh.points_[i];
        }
    }
    mesh.points_.resize(count);
    for (int& id : mesh.corners_) {
        id = last_[id];
    }
}

}
