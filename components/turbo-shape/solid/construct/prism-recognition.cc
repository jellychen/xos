/**
 * @file prism-recognition.cc
 * @brief Recovers editable perpendicular extrusions by tracing actual wall ownership.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "solid/topo/body-data.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Tests every wall and both ends of every transverse edge against one translation.
 * @param shell Closed shell with paired directed edges.
 * @param base Candidate cap.
 * @param tolerance Maximum residual in model units.
 * @param depth Positive perpendicular depth to recover.
 * @return True only when a single opposite cap and one quadrilateral per segment are proved.
 */
bool Matches(const Boundary& shell, const Face& base, double tolerance, double& depth) {
    const auto& uses   = shell.uses_;
    const auto& points = shell.vertices_;
    const auto  inward = glm::cross(base.plane_.dv_, base.plane_.du_);
    const auto  first  = shell.loops_[base.first_].first_;
    const auto& last   = shell.loops_[base.first_ + base.size_ - 1];
    const auto  end    = last.first_ + last.size_;
    if (2 * (end - first) != points.size()) {
        return false;
    }
    const auto                 index = shell.loops_[base.first_].face_;
    std::vector<unsigned char> seen(shell.faces_.size());
    seen[index]          = 1;
    std::size_t opposite = shell.faces_.size();
    for (auto i = first; i < end; ++i) {
        const auto& edge = uses[i];
        const auto& twin = uses[edge.twin_];
        const auto& wall = shell.loops_[twin.loop_];
        if (wall.size_ != 4 || seen[wall.face_] || shell.faces_[wall.face_].size_ != 1) {
            return false;
        }
        seen[wall.face_]   = 1;
        const auto& across = uses[uses[twin.next_].next_];
        const auto  other  = shell.loops_[uses[across.twin_].loop_].face_;
        if (opposite == shell.faces_.size()) {
            opposite = other;
        }
        if (other != opposite || seen[other]) {
            return false;
        }
        const auto rise = points[across.vertex_] - points[edge.vertex_];
        if (i == first) {
            depth = glm::dot(rise, inward);
        }
        const auto endRise = points[uses[across.next_].vertex_] - points[twin.vertex_];
        if (!(depth > tolerance && glm::length(rise - inward * depth) <= tolerance &&
              glm::length(endRise - inward * depth) <= tolerance)) {
            return false;
        }
    }
    return opposite < shell.faces_.size() && shell.faces_[opposite].size_ == base.size_ &&
           !seen[opposite];
}
}

/**
 * @brief Infers a sketch only from a verified uniform prism, leaving raw face order intact.
 * @param data Immutable candidate in preparation.
 * @param faces Input supports for recovering the sign of a sweep.
 * @param tolerance Linear resolution.
 */
void RecognizePrism(BodyData& data, std::span<const PlanarFace> faces, double tolerance) {
    const auto& shell = data.shell_;
    if (shell.vertices_.size() % 2 || faces.size() != shell.vertices_.size() / 2 + 2) {
        return;
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto& face  = shell.faces_[i];
        double      depth = 0.;
        if (!Matches(shell, face, tolerance, depth)) {
            continue;
        }
        const bool positive = !faces[i].plane_ || faces[i].reversed_;
        Region     region;
        region.frame_ = face.plane_;
        if (positive) {
            region.frame_.dv_ = -region.frame_.dv_;
        }
        region.holes_.resize(face.size_ - 1);
        for (unsigned j = 0; j < face.size_; ++j) {
            const auto& loop = shell.loops_[face.first_ + j];
            auto&       ring = j ? region.holes_[j - 1] : region.outer_;
            ring.reserve(loop.size_);
            for (unsigned k = 0; k < loop.size_; ++k) {
                const auto p = shell.uses_[loop.first_ + k].uv_;
                ring.emplace_back(p.x, positive ? -p.y : p.y);
            }
        }
        auto section = std::make_shared<Section>();
        if (PrepareSection(region, *section) == BodyStatus::SUCCESS &&
            std::abs(section->area_ * depth - data.volume_) <= tolerance * data.area_) {
            data.section_     = std::move(section);
            data.sketch_face_ = std::uint32_t(i);
            data.height_      = positive ? depth : -depth;
            return;
        }
    }
}
}

}
