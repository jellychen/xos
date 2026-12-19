/**
 * @file footprint.cc
 * @brief Computes one immutable neighborhood and blends the active mirror copies.
 */

#include "footprint.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Normalizes a direction without creating NaNs at cancelling fans.
 * @param value Accumulated vector.
 * @return Unit direction or zero if there is no usable direction.
 */
glm::dvec3 Unit(const glm::dvec3& value) noexcept {
    const double length = glm::length(value);
    return length > 0 && std::isfinite(length) ? value / length : glm::dvec3(0.0);
}

/**
 * @brief Measures the corner normals and boundary-aware one-ring displacement in one pass.
 * @param mesh Fixed source version for this dab.
 * @param hit Vertex and position to measure.
 */
void Measure(const Surface::Mesh& mesh, Hit& hit) {
    const bool rim   = mesh.IsBoundary(hit.vertex_);
    unsigned   count = 0;
    for (auto edge : mesh.Halfedges(hit.vertex_)) {
        const auto next = Position(mesh, mesh.ToVertex(edge)) - hit.point_;
        if (!mesh.IsBoundary(edge)) {
            const auto prev = Position(mesh, mesh.FromVertex(mesh.PrevHalfedge(edge))) - hit.point_;
            hit.normal_ += glm::cross(next, prev);
        }

        /*
         * Boundary smoothing must not shrink a rim toward its interior neighbors.
         */
        if (!rim || mesh.IsBoundary(mesh.GetEdge(edge))) {
            hit.relaxation_ += next;
            ++count;
        }
    }
    hit.normal_ = Unit(hit.normal_);
    if (count) {
        hit.relaxation_ /= static_cast<double>(count);
    }
}

}

/**
 * @brief Applies the same selection to deformation, coloring and edge refinement.
 * @param weight Painted vertex weight or zero on a surface without a mask.
 * @return Allowed strength at this vertex.
 */
double Footprint::Freedom(double weight) const noexcept {
    if (brush_.tool_ == Tool::MASK || mask_mode_ == MaskMode::DISABLED) {
        return 1.0;
    }
    switch (mask_mode_) {
    case MaskMode::INSIDE:  return weight > 0.0 ? 1.0 : 0.0;
    case MaskMode::OUTSIDE: return weight <= 0.0 ? 1.0 : 0.0;
    default:                return 1.0 - std::clamp(weight, 0.0, 1.0);
    }
}

/**
 * @brief Evaluates tip shape in the original stroke frame.
 * @param point Model-space query.
 * @param copy Active reflection index.
 * @return Weight before pressure, masking and symmetry feathering.
 */
double Footprint::Weight(const glm::dvec3& point, size_t copy) const noexcept {
    const auto local    = signs_[copy] * (point - centers_[copy]) / brush_.radius_;
    double     distance = glm::length(local);
    switch (brush_.tool_) {
    case Tool::GRAB_2D:      distance = glm::length(local - normal_ * glm::dot(local, normal_)); break;
    case Tool::BLEND_SQUARE:
    case Tool::PAINT_SQUARE:
    case Tool::CLAY_STRIPS:  {
        const auto tangent = sample_.drag_ - normal_ * glm::dot(sample_.drag_, normal_);
        const auto axis =
            glm::length(tangent) > 0.0
                ? Unit(tangent)
                : Unit(glm::cross(
                      normal_,
                      std::abs(normal_.z) < 0.9 ? glm::dvec3(0, 0, 1) : glm::dvec3(0, 1, 0)));
        const double width = brush_.tool_ == Tool::CLAY_STRIPS ? 0.45 : 1.0;
        distance           = std::max(
            {std::abs(glm::dot(local, axis)) / width,
                       std::abs(glm::dot(local, glm::cross(normal_, axis))),
                       std::abs(glm::dot(local, normal_))});
        break;
    }
    default: break;
    }
    if (!(distance < 1.0)) {
        return 0.0;
    }

    /*
     * Hard paint keeps a constant core. Sharp relief uses a narrow quartic falloff.
     */
    switch (brush_.tool_) {
    case Tool::PAINT_HARD:
    case Tool::PAINT_HARD_PRESSURE:
    case Tool::BLEND_HARD:          distance = std::max(0.0, (distance - 0.8) * 5.0); break;
    case Tool::MASK:                distance = std::max(0.0, (distance - 0.5) * 2.0); break;
    case Tool::LAYER:               distance = std::max(0.0, (distance - 0.35) / 0.65); break;
    case Tool::DRAW_SHARP:
    case Tool::CREASE_SHARP:        return std::pow(1.0 - distance, 4);
    default:                        break;
    }
    const double t = 1.0 - distance;
    return t * t * (3.0 - 2.0 * t);
}

/**
 * @brief Applies directional feathering without multiplying pressure at a symmetry plane.
 * @param hit Accepted vertex with positive total weight.
 * @param direction Direction expressed in the brush's original local frame.
 * @return Symmetric weighted direction.
 */
glm::dvec3 Footprint::Reflect(const Hit& hit, const glm::dvec3& direction) const noexcept {
    glm::dvec3 result(0.0);
    for (size_t i = 0; i < count_; ++i) {
        result += signs_[i] * direction * hit.weights_[i];
    }
    return result / hit.sum_;
}

/**
 * @brief Gathers each affected slot once and fits the plane in a common coordinate frame.
 * @param mesh Validated immutable surface.
 * @param tree Point hierarchy indexing this version.
 * @param brush Requested preset and symmetry.
 * @param sample Absolute hit and pressure.
 * @param refinement Collect potential midpoint owners instead of weighted vertices.
 * @return False when the stroke cannot affect any eligible vertex.
 */
bool Footprint::Prepare(
    const Surface::Mesh& mesh,
    const VertexTree&    tree,
    const Brush&         brush,
    const Sample&        sample,
    bool                 refinement) {
    longest_squared_ = 0;
    brush_           = brush;
    sample_          = sample;
    normal_          = Unit(sample.normal_);
    if (normal_ == glm::dvec3(0.0)) {
        if (brush.front_faces_only_) {
            return false;
        }
        normal_ = glm::dvec3(0, 0, 1);
    }

    /*
     * Reflect only enabled components. Unchanged coordinates retain their original bits.
     */
    signs_[0]   = glm::dvec3(1.0);
    centers_[0] = sample.center_;
    count_      = 1;
    for (int axis = 0; axis < 3; ++axis) {
        if (!brush.mirror_[axis]) {
            continue;
        }
        const double flipped = brush.origin_[axis] + (brush.origin_[axis] - sample.center_[axis]);
        if (!std::isfinite(flipped)) {
            return false;
        }
        for (size_t i = 0; i < count_; ++i) {
            signs_[i + count_]         = signs_[i];
            signs_[i + count_][axis]   = -1.0;
            centers_[i + count_]       = centers_[i];
            centers_[i + count_][axis] = flipped;
        }
        count_ *= 2;
    }

    /*
     * Square tips require a circumscribed sphere. Projected grabs include the full depth.
     */
    const bool square = brush.tool_ == Tool::PAINT_SQUARE || brush.tool_ == Tool::BLEND_SQUARE ||
                        brush.tool_ == Tool::CLAY_STRIPS;
    std::array<glm::dvec3, 8> axes;
    size_t                    axisCount = 0;
    if (brush.tool_ == Tool::GRAB_2D) {
        axisCount = count_;
        for (size_t j = 0; j < count_; ++j) {
            axes[j] = signs_[j] * normal_;
        }
    }
    double radius = brush.radius_ * (square ? std::sqrt(3.0) : 1.0);
    if (refinement) {
        /*
         * An endpoint of a covered midpoint lies in this expanded sphere.
         * Preserve a projected grab's unlimited depth along the view axis.
         */
        radius =
            std::nextafter(radius + tree.MidpointReach(), std::numeric_limits<double>::infinity());
    }
    tree.Gather(
        mesh, {centers_.data(), count_}, radius, {axes.data(), axisCount}, candidates_, visited_);
    if (refinement) {
        return !candidates_.empty();
    }

    const auto mask = mesh.GetVertexProperty<float>("v:sculpt:mask");
    hits_.resize(candidates_.size());
    Base::ParallelFor(candidates_.size(), 512, [&](size_t i) {
        auto& hit   = hits_[i];
        hit         = Hit{};
        hit.vertex_ = candidates_[i].first;
        if (brush.lock_boundary_ && mesh.IsBoundary(hit.vertex_)) {
            return;
        }
        if (mask || mask_mode_ == MaskMode::INSIDE) {
            hit.freedom_ = Freedom(mask ? mask[hit.vertex_] : 0.0);
            if (!(hit.freedom_ > 0.0)) {
                return;
            }
        }
        hit.point_ = Position(mesh, hit.vertex_);
        Measure(mesh, hit);
        for (unsigned bits = candidates_[i].second; bits; bits &= bits - 1) {
            const auto   j      = std::countr_zero(bits);
            const double facing = glm::dot(hit.normal_ * signs_[j], normal_);
            if (brush.front_faces_only_ && facing <= 0.0) {
                continue;
            }
            double weight = Weight(hit.point_, j);
            if (brush.tool_ == Tool::GRAB_SILHOUETTE) {
                weight *= std::max(0.0, 1.0 - std::abs(facing));
            }
            hit.weights_[j] = weight;
            hit.sum_ += weight;
            hit.peak_ = std::max(hit.peak_, weight);
        }
    });
    std::erase_if(hits_, [](const Hit& hit) { return !(hit.sum_ > 0.0); });
    if (hits_.empty()) {
        return brush.tool_ == Tool::DENSITY;
    }

    /*
     * Reduce in stable tree order so the serial and parallel builds use identical planes.
     */
    glm::dvec3 normals(0.0), center(0.0);
    double     total = 0.0;
    for (const auto& hit : hits_) {
        for (size_t j = 0; j < count_; ++j) {
            if (hit.weights_[j] == 0.0) {
                continue;
            }
            const double weight = hit.weights_[j] * hit.peak_ / hit.sum_ * hit.freedom_;
            normals += weight * signs_[j] * hit.normal_;
            center += weight * signs_[j] * (hit.point_ - centers_[j]);
            total += weight;
        }
    }
    if (sample.normal_ == glm::dvec3(0.0)) {
        normal_ = Unit(normals);
    }
    plane_ = glm::dot(center / total, normal_);
    return std::isfinite(plane_);
}

}
