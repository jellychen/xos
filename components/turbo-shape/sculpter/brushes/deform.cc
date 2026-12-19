/**
 * @file deform.cc
 * @brief Evaluates fixed-topology brushes and rejects invalid incident polygons.
 */

#include "operations.h"

#include "kernel.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Reads the rest position of an original vertex or an interpolated density vertex.
 * @param mesh Current sculpt mesh.
 * @param origin Reference captured when the session opened.
 * @param vertex Active handle.
 * @return Local displacement from the reference geometry.
 */
glm::dvec3
Displacement(const Surface::Mesh& mesh, const Surface::Mesh& origin, Surface::Vertex vertex) {
    const auto  base  = mesh.GetVertexProperty<Surface::Point>("v:sculpt:base");
    const auto& point = base ? base[vertex] : origin.GetPosition(vertex);
    return Position(mesh, vertex) - glm::dvec3(point[0], point[1], point[2]);
}

/**
 * @brief Transports displacement upstream from a neighbor, or erases it toward the rest shape.
 * @param mesh Immutable source geometry.
 * @param origin Session rest positions.
 * @param footprint Sample direction and strength.
 * @param hit Affected vertex.
 * @return Displacement correction in the model frame.
 */
glm::dvec3 Transfer(
    const Surface::Mesh& mesh,
    const Surface::Mesh& origin,
    const Footprint&     footprint,
    const Hit&           hit) {
    const auto current = Displacement(mesh, origin, hit.vertex_);
    const auto scale =
        footprint.brush_.strength_ * footprint.sample_.pressure_ * hit.peak_ * hit.freedom_;
    if (footprint.brush_.tool_ == Tool::ERASE_DISPLACEMENT) {
        return -current * scale;
    }
    const auto drag = footprint.Reflect(hit, footprint.sample_.drag_);
    glm::dvec3 difference(0.0);
    double     total = 0.0;
    for (auto neighbor : mesh.Vertices(hit.vertex_)) {
        const auto   edge   = hit.point_ - Position(mesh, neighbor);
        const double weight = glm::dot(edge, drag) / glm::length(edge);
        if (weight > 0.0) {
            difference += (Displacement(mesh, origin, neighbor) - current) * weight;
            total += weight;
        }
    }
    return total > 0.0 ? difference * (scale / total) : glm::dvec3(0.0);
}

/**
 * @brief Applies the signed pressure curve measured for each tool family.
 * @param tool Active preset.
 * @param strength Signed user intensity.
 * @return Direction-preserving strength before falloff and pressure.
 */
double Strength(Tool tool, double strength) noexcept {
    switch (tool) {
    case Tool::DRAW:
    case Tool::DRAW_SHARP:
    case Tool::INFLATE:
    case Tool::BLOB:
    case Tool::CREASE:
    case Tool::CREASE_SHARP:
    case Tool::LAYER:
    case Tool::CLAY:         return strength * std::abs(strength);
    default:                 return strength;
    }
}

/**
 * @brief Sums reflected directions while limiting overlap to the strongest footprint.
 * @param hit Input measurements and output displacement of a single vertex.
 * @param start Geometry at the beginning of the stroke.
 * @param footprint Common fitted plane and brush settings.
 */
void Evaluate(Hit& hit, const Surface::Mesh& start, const Footprint& footprint) {
    const auto&  brush  = footprint.brush_;
    const auto&  sample = footprint.sample_;
    const double amount = sample.pressure_ * hit.freedom_ * Strength(brush.tool_, brush.strength_);
    const auto   accumulated = brush.tool_ == Tool::LAYER && start.IsValid(hit.vertex_)
                                   ? hit.point_ - Position(start, hit.vertex_)
                                   : glm::dvec3(0.0);
    for (size_t j = 0; j < footprint.count_; ++j) {
        const double weight = hit.weights_[j];
        if (weight == 0.0) {
            continue;
        }
        const auto  sign   = footprint.signs_[j];
        const auto  offset = sign * (hit.point_ - footprint.centers_[j]);
        const Input input{
            offset,
            footprint.normal_,
            sign * hit.normal_,
            sign * hit.relaxation_,
            sample.drag_,
            glm::dot(offset, footprint.normal_) - footprint.plane_,
            brush.radius_,
            weight,
            amount * weight,
            brush.tool_,
            sample.angle_,
            glm::dot(sign * accumulated, footprint.normal_),
            weight * sample.pressure_ * hit.freedom_};
        hit.delta_ += sign * Relief(input) * (hit.peak_ / hit.sum_);
    }
}

/**
 * @brief Tests the entire face perimeter for collapsed sides and reversed area.
 * @param before Surface before the current dab.
 * @param after Candidate with changed positions only.
 * @param face Incident polygon that must remain oriented and nondegenerate.
 * @param longestSquared Conservative size bound for subsequent picks and refinement.
 * @return False for a zero-length edge, flipped face or newly inverted polygon corner.
 */
bool ValidFace(
    const Surface::Mesh& before,
    const Surface::Mesh& after,
    Surface::Face        face,
    double&              longestSquared) {
    const auto side      = before.GetHalfedge(face);
    const auto first     = before.ToVertex(side);
    const auto oldOrigin = Position(before, first), newOrigin = Position(after, first);
    /*
     * The triangle cross product already rejects every collapsed side. Read its
     * three vertices once and reuse the same offsets for the index size bound.
     */
    const auto next = before.NextHalfedge(side);
    const auto last = before.PrevHalfedge(side);
    if (before.NextHalfedge(next) == last) {
        const auto b = before.ToVertex(next), c = before.ToVertex(last);
        const auto oldNormal =
            glm::cross(Position(before, b) - oldOrigin, Position(before, c) - oldOrigin);
        const auto u = Position(after, b) - newOrigin, v = Position(after, c) - newOrigin;
        const auto normal = glm::cross(u, v);
        longestSquared =
            std::max({longestSquared, glm::dot(u, u), glm::dot(v, v), glm::dot(u - v, u - v)});
        return IsFinite(normal) && glm::dot(oldNormal, normal) > 0.0 &&
               glm::dot(normal, normal) > 0.0;
    }
    longestSquared = std::max(longestSquared, FaceExtentSquared(after, face));
    glm::dvec3 oldArea(0.0), newArea(0.0), oldLast(0.0), newLast(0.0);
    size_t     degree = 0;
    for (auto vertex : before.Vertices(face)) {
        const auto a = Position(before, vertex) - oldOrigin;
        const auto b = Position(after, vertex) - newOrigin;
        if (degree && newLast == b) {
            return false;
        }
        oldArea += glm::cross(oldLast, a);
        newArea += glm::cross(newLast, b);
        oldLast = a;
        newLast = b;
        ++degree;
    }
    if (newLast == glm::dvec3(0.0) || !IsFinite(newArea) || !(glm::dot(oldArea, newArea) > 0.0) ||
        !(glm::dot(newArea, newArea) > 0.0)) {
        return false;
    }

    /*
     * A bow-tie quad may retain a nonzero area vector. Preserve the oriented turns
     * of convex and concave corners independently, allowing existing straight corners.
     */
    for (auto side : before.Halfedges(face)) {
        const auto a = before.FromVertex(side), b = before.ToVertex(side);
        const auto c    = before.ToVertex(before.NextHalfedge(side));
        const auto turn = [&](const Surface::Mesh& mesh, const glm::dvec3& area) {
            const auto center = Position(mesh, b);
            return glm::dot(
                glm::cross(center - Position(mesh, a), Position(mesh, c) - center), area);
        };
        const auto original = turn(before, oldArea);
        const auto current  = turn(after, newArea);
        if ((original > 0.0 && current <= 0.0) || (original < 0.0 && current >= 0.0)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Writes validated finite coordinates to the isolated COW candidate.
 * @param target Private output version.
 * @param source Prior geometry.
 * @param footprint Affected vertices and final displacements.
 * @return True only for a changed, consistently oriented patch.
 */
bool ApplyPatch(Surface::Mesh& target, const Surface::Mesh& source, Footprint& footprint) {
    /*
     * Reset only the words touched by the preceding stamp, including a rejected
     * one. Record a face before setting its bit so allocation failure is safe.
     */
    auto& faces = footprint.faces_;
    auto& words = footprint.face_bits_;
    for (auto face : faces) {
        words[face.Index() / 64] = 0;
    }
    faces.clear();
    const size_t count = (source.FacesSize() + 63) / 64;
    if (words.size() < count) {
        words.resize(count);
    }
    faces.reserve(3 * footprint.hits_.size());
    for (const auto& hit : footprint.hits_) {
        auto point = hit.point_ + hit.delta_;
        if (!IsFinite(point)) {
            return false;
        }
        for (int axis = 0; axis < 3; ++axis) {
            if (footprint.brush_.mirror_[axis]) {
                const double plane = footprint.brush_.origin_[axis];
                if (hit.point_[axis] == plane) {
                    point[axis] = plane;
                } else if (
                    (hit.point_[axis] < plane && point[axis] >= plane) ||
                    (hit.point_[axis] > plane && point[axis] <= plane)) {
                    return false;
                }
            }
            if (std::abs(point[axis]) > std::numeric_limits<Surface::Scalar>::max()) {
                return false;
            }
        }

        /*
         * Test the rounded position that will actually be stored, including float underflow.
         */
        const Surface::Point packed(point.x, point.y, point.z);
        if (glm::dvec3(packed[0], packed[1], packed[2]) == hit.point_) {
            continue;
        }
        target.SetPosition(hit.vertex_, packed);
        for (auto face : source.Faces(hit.vertex_)) {
            auto&      word = words[face.Index() / 64];
            const auto bit  = std::uint64_t{1} << (face.Index() % 64);
            if (!(word & bit)) {
                faces.push_back(face);
                word |= bit;
            }
        }
    }
    if (faces.empty()) {
        return false;
    }

    /*
     * Connectivity never changes on this path. Every affected edge has an incident face.
     */
    return std::all_of(faces.begin(), faces.end(), [&](auto face) {
        return ValidFace(source, target, face, footprint.longest_squared_);
    });
}

}

/**
 * @brief Samples a single immutable surface before applying any point updates.
 * @param target Private candidate.
 * @param source Surface queried by the current brush.
 * @param start Stroke baseline used for height limiting.
 * @param origin Session rest shape.
 * @param footprint Shared brush measurements and scratch space.
 * @return True if the affected polygons and changed positions pass inspection.
 */
bool Deform(
    Surface::Mesh&       target,
    const Surface::Mesh& source,
    const Surface::Mesh& start,
    const Surface::Mesh& origin,
    Footprint&           footprint) {
    const auto tool     = footprint.brush_.tool_;
    const bool boundary = tool == Tool::BOUNDARY || tool == Tool::BEND_BOUNDARY_CLOTH ||
                          tool == Tool::TWIST_BOUNDARY_CLOTH;
    Base::ParallelFor(footprint.hits_.size(), 512, [&](size_t i) {
        auto& hit = footprint.hits_[i];
        if (boundary && !source.IsBoundary(hit.vertex_)) {
            return;
        }
        if (tool == Tool::ERASE_DISPLACEMENT || tool == Tool::SMEAR_DISPLACEMENT) {
            hit.delta_ = Transfer(source, origin, footprint, hit);
        } else {
            Evaluate(hit, start, footprint);
        }
    });
    if (IsCloth(tool)) {
        SolveCloth(source, footprint);
    }
    return ApplyPatch(target, source, footprint);
}

}
