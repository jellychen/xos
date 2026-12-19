/**
 * @file array-translation.cc
 * @brief Proves that adjacent translated members meet only on their welded boundaries.
 */

#include "array-translation.h"

#include "surface/doctor/doctor.h"

#include <cmath>
#include <utility>

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Tests whether the actual mesh component is the exact sum, including storage rounding.
 * @param position Original component.
 * @param offset Absolute translation from the original.
 * @param stored Stored result after narrowing and welding.
 * @return True if FastTwoSum recovers the smaller addend with no remainder.
 */
bool Exact(double position, double offset, double stored) {
    if (std::abs(position) < std::abs(offset)) {
        std::swap(position, offset);
    }
    return position + offset == stored && stored - position == offset;
}

/**
 * @brief Requires each face to meet the incoming plane in at most one vertex or boundary edge.
 * @param source Original surface.
 * @param axis Coordinate normal to the interface.
 * @param plane Extreme coordinate facing the previous member.
 * @param seam Occupied sides that must reuse an earlier open halfedge.
 * @return False for a face on the plane, a possible diagonal or an empty seam.
 */
bool ReadSeam(const Mesh& source, int axis, double plane, std::vector<Halfedge>& seam) {
    for (auto face : source.Faces()) {
        size_t   corners = 0;
        Halfedge side;
        for (auto h : source.Halfedges(face)) {
            if (source.GetPosition(source.ToVertex(h))[axis] == plane) {
                ++corners;
                if (source.GetPosition(source.FromVertex(h))[axis] == plane) {
                    side = h;
                }
            }
        }
        if (corners > 2) {
            return false;
        }
        if (corners == 2) {
            if (!side.IsValid() || !source.IsBoundary(source.OppositeHalfedge(side))) {
                return false;
            }
            seam.push_back(side);
        }
    }
    return !seam.empty();
}

}

/**
 * @brief Selects strictly separated solids or exactly end-to-end open members.
 * @param source Inspected input.
 * @param options Requested array.
 * @param step Translation in model units.
 */
ArrayTranslation::ArrayTranslation(const Mesh& source, const MeshArray& options, glm::dvec3 step)
    : source_(source), step_(step) {
    const bool separate = options.require_closed_ && !options.merge_;
    const bool join     = !options.require_closed_ && options.merge_ && !options.merge_ends_;
    if (options.count_ < 4 || options.angle_ != 0 || (!separate && !join)) {
        return;
    }
    for (auto v : source.Vertices()) {
        const auto& p = source.GetPosition(v);
        world_.Extend(glm::dvec3(p[0], p[1], p[2]));
    }
    for (int i = 0; i < 3; ++i) {
        const double width = world_.high_[i] - world_.low_[i];
        if (separate && std::abs(step[i]) > width) {
            axis_ = i;
            return;
        }
        if (join && width > 0 && std::abs(step[i]) == width) {
            const double plane = step[i] > 0 ? world_.low_[i] : world_.high_[i];
            if (ReadSeam(source, i, plane, seam_)) {
                axis_ = i;
            }
            return;
        }
    }
}

/**
 * @brief Proves the new member lies entirely beyond the preceding members except at shared slots.
 * @param mesh Working mesh.
 * @param copy Current handle mapping.
 * @param firstVertex Beginning of this member's new vertex slots.
 * @param firstSide Beginning of this member's new halfedge slots.
 */
void ArrayTranslation::Append(
    const Mesh&      mesh,
    const ArrayCopy& copy,
    size_t           firstVertex,
    size_t           firstSide) {
    if (axis_ < 0) {
        return;
    }

    /*
     * Each face is contained in the convex hull of its corners. Only points on
     * the supporting plane can touch earlier geometry. ReadSeam excluded faces
     * and diagonals there, so each such point must be on an actual shared
     * vertex or on an edge of the already inspected surface.
     */
    for (auto h : seam_) {
        if (copy.halfedges_[h.Index()].Index() >= firstSide) {
            axis_ = -1;
            return;
        }
    }
    const bool   forward = step_[axis_] > 0;
    const double plane   = forward ? world_.high_[axis_] : world_.low_[axis_];
    const auto   shift   = double(members_) * step_;
    for (auto v : source_.Vertices()) {
        const auto   target = copy.vertices_[v.Index()];
        const auto&  p      = source_.GetPosition(v);
        const auto&  q      = mesh.GetPosition(target);
        const double x      = q[axis_];
        const bool   shared = target.Index() < firstVertex;
        const bool   beyond = forward ? x > plane : x < plane;
        if (shared ? (seam_.empty() || x != plane) : !beyond) {
            axis_ = -1;
            return;
        }
        for (int i = 0; i < 3; ++i) {
            if (!Exact(p[i], shift[i], q[i])) {
                axis_ = -1;
                return;
            }
        }
        world_.Extend(glm::dvec3(q[0], q[1], q[2]));
    }
    ++members_;
}

/**
 * @brief Requires the correct boundary type and tests tolerances against the full array bounds.
 * @param mesh Linked private candidate.
 * @return True when all geometry and topology conditions hold.
 */
bool ArrayTranslation::Verified(const Mesh& mesh) const {
    if (axis_ < 0 || members_ * source_.FacesCount() != mesh.FacesCount()) {
        return false;
    }

    /*
     * A joined row must still have its original leading boundary. A closed
     * result needs shell orientation and volume checks, including its cavities.
     */
    const bool closed = seam_.empty();
    if (closed && (members_ * source_.VerticesCount() != mesh.VerticesCount() ||
                   members_ * source_.EdgesCount() != mesh.EdgesCount())) {
        return false;
    }
    if (!closed && !mesh.IsBoundary(mesh.OppositeHalfedge(seam_.front()))) {
        return false;
    }
    Doctor::Options limits;
    limits.minimum_length_ = limits.relative_tolerance_ * glm::length(world_.high_ - world_.low_);
    if (!std::isfinite(limits.minimum_length_) || !mesh.IsManifoldSurface(closed)) {
        return false;
    }
    const auto report = Doctor::Inspect(source_, limits);
    return closed ? report.IsClean() : report.IsCleanSurface();
}

}
