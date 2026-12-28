/**
 * @file placement.cc
 * @brief Rebuilds checked copies of held solids with stable face and vertex indexing.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-body.h"
#include "body-motion.h"
#include "proof-definition.h"

#include "solid/topo/ball-form.h"
#include "solid/topo/periodic-turn.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;

/**
 * @brief Transfers every ring, preserving its anchor under a reflection.
 * @param shell Original incidence.
 * @param source Original face.
 * @param target Destination face.
 * @param reverse Whether to reverse winding.
 */
template <class FaceType>
void CopyRings(const Boundary& shell, const Face& source, FaceType& target, bool reverse) {
    target.holes_.reserve(source.size_ - 1);
    for (Index k = 0; k < source.size_; ++k) {
        const auto& loop = shell.loops_[source.first_ + k];
        auto&       ring = k ? target.holes_.emplace_back() : target.outer_;
        ring.reserve(loop.size_);
        for (Index i = 0; i < loop.size_; ++i) {
            const auto j = reverse && i ? loop.size_ - i : i;
            ring.push_back(shell.uses_[loop.first_ + j].vertex_);
            if constexpr (std::is_same_v<FaceType, TrimmedFace>) {
                const auto edge = reverse ? loop.size_ - 1 - i : i;
                target.edge_ids_.push_back(shell.uses_[loop.first_ + edge].edge_ + 1);
            }
        }
    }
}

/**
 * @brief Finds the reversed occurrence of a directed edge in its own loop.
 * @param shell Original incidence.
 * @param use Source halfedge index.
 * @return Mirrored index with the same undirected edge.
 */
Index Opposite(const Boundary& shell, Index use) noexcept {
    const auto& loop = shell.loops_[shell.uses_[use].loop_];
    return loop.first_ + loop.size_ - 1 - (use - loop.first_);
}

/**
 * @brief Checks rigid columns and proper handedness at the held-record tolerance.
 * @param matrix Affine candidate.
 * @return True if the linear block is a proper rotation.
 */
bool Proper(const glm::dmat4& matrix) noexcept {
    const glm::dmat3 axes(matrix);
    for (int i = 0; i < 3; ++i) {
        for (int j = i; j < 3; ++j) {
            if (!(std::abs(glm::dot(axes[i], axes[j]) - double(i == j)) <= 1.e-9)) {
                return false;
            }
        }
    }
    return std::abs(glm::determinant(axes) - 1.) <= 1.e-9;
}
}

/**
 * @brief Retains native numbering for rigid copies, including pre-numbered extrusion edges.
 * @param matrix Proper rotation and translation.
 * @return Checked immutable copy or no value when the history cannot be identity.
 */
std::optional<HeldBody> HeldBody::Moved(const glm::dmat4& matrix) const {
    if (!Proper(matrix)) {
        return {};
    }
    auto result = Transformed(matrix);
    if (!result || result->body_.Shell().edges_ != body_.Shell().edges_) {
        return {};
    }
    return result;
}

/**
 * @brief Applies the SMLib scale-aware transform on an independent candidate.
 * @param matrix Column-major affine map.
 * @return Placed solid after validation, or no value on failure.
 */
std::optional<HeldBody> HeldBody::Transformed(const glm::dmat4& matrix) const {
    const auto motion = Detail::BodyMotion::Create(matrix);
    if (!motion || !body_) {
        return {};
    }
    if (motion->IsIdentity()) {
        return *this;
    }
    const auto& shell    = body_.Shell();
    auto        vertices = shell.vertices_;
    double      zone     = body_.placement_zone_ > 0. ? body_.placement_zone_ : ZoneTolerance();
    if (!motion->Place(vertices, zone)) {
        return {};
    }
    Body candidate;
    if (!shell.geometry_) {
        const bool              reverse = motion->Reversed();
        std::vector<PlanarFace> faces(shell.faces_.size());
        for (Index i = 0; i < faces.size(); ++i) {
            const auto& source = shell.faces_[i];
            faces[i].plane_    = motion->Plane(source.plane_);
            faces[i].reversed_ = reverse;
            CopyRings(shell, source, faces[i], reverse);
        }
        std::vector<glm::uvec2> mirrored;
        if (reverse) {
            mirrored.reserve(shell.edges_.size());
            for (auto pair : shell.edges_) {
                mirrored.emplace_back(Opposite(shell, pair.y), Opposite(shell, pair.x));
            }
        }
        auto seams = shell.seams_;
        if (seams && !seams->Corners().empty()) {
            auto placed      = std::make_shared<Detail::PlanarSeams>();
            placed->corners_ = seams->corners_;
            placed->primary_ = seams->primary_;
            placed->lines_   = seams->lines_;
            for (auto& [use, line] : placed->lines_) {
                const auto frame = motion->Plane({line.origin_, line.axis_, {}});
                line.origin_     = frame.origin_;
                line.axis_       = frame.du_;
                if (reverse) {
                    use = Opposite(shell, use);
                }
            }
            if (reverse) {
                std::ranges::sort(placed->lines_, {}, &decltype(placed->lines_)::value_type::first);
                for (const auto& loop : shell.loops_) {
                    const auto first = loop.first_, end = first + loop.size_;
                    std::reverse(
                        placed->corners_.begin() + first + 1, placed->corners_.begin() + end);
                    std::reverse(placed->primary_.begin() + first, placed->primary_.begin() + end);
                }
            }
            double ignored = zone;
            if (!motion->Place(placed->corners_, ignored)) {
                return {};
            }

            /*
             * The placement operation resets all local zones. The new trim
             * positions must still fit them before the snapshot is published.
             */
            placed->radii_.assign(vertices.size(), zone);
            seams = std::move(placed);
        }
        candidate = Body::BuildFaces(vertices, faces, reverse ? mirrored : shell.edges_, seams);
    } else if (const auto& ball = shell.geometry_->ball_) {
        candidate = Solid::Ball(ball->center_, ball->radius_, matrix * ball->place_);
    } else {
        candidate = motion->Patches(body_, vertices);
    }
    if (!candidate || candidate.Shell().faces_.size() != shell.faces_.size() ||
        candidate.Shell().edges_.size() != shell.edges_.size() ||
        candidate.Shell().vertices_.size() != vertices.size()) {
        return {};
    }
    for (Index i = 0; i < vertices.size(); ++i) {
        const auto error = glm::length(candidate.Shell().vertices_[i] - vertices[i]);
        if (!(error <= 1.e-12 * (1. + glm::length(vertices[i])))) {
            return {};
        }
    }
    candidate.placement_zone_ = zone;
    if (!candidate.Check()) {
        return {};
    }
    return HeldBody(std::move(candidate));
}

/**
 * @brief Maps exact nets, preserving a circular support only when it remains circular.
 * @param source Source plane or tensor patch.
 * @return Rebuilt surface or an invalid handle.
 */
Surface Detail::BodyMotion::Patch(const Surface& source) const {
    if (const auto* plane = std::get_if<PlaneForm>(source.Form())) {
        auto frame = Plane(*plane);
        frame.du_  = glm::normalize(frame.du_);
        frame.dv_  = glm::normalize(glm::cross(glm::cross(frame.du_, frame.dv_), frame.du_));
        return Surface::Plane(frame);
    }
    const auto* net = source.ControlNet();
    if (!net) {
        return {};
    }
    auto copy = *net;
    MapControls(copy.controls_);
    auto result = Surface::Nurbs(std::move(copy));
    if (const auto* axis = source.LinearSupport(); result && axis && !Reversed()) {
        auto       label = *axis;
        const auto frame = Plane({axis->origin_, axis->x_, glm::cross(axis->z_, axis->x_)});
        const auto z     = Plane({{}, axis->z_, {}}).du_;
        const auto r = glm::length(frame.du_), height = glm::length(z);
        label.origin_ = frame.origin_;
        label.x_      = frame.du_ / r;
        label.z_      = z / height;
        if (std::abs(glm::length(frame.dv_) / r - 1.) <= 1.e-12 &&
            glm::length(frame.dv_ / r - glm::cross(label.z_, label.x_)) <= 1.e-12 &&
            std::abs(glm::dot(label.x_, label.z_)) <= 1.e-12) {
            label.radius_ *= r;
            label.end_radius_ *= r;
            label.height_ *= height;
            result.linear_ = std::make_shared<const AxialForm>(label);
        }
    }
    if (const auto* claim = ProofDefinition::Find(source)) {
        return claim->Placed(result, *this);
    }
    return result;
}

/**
 * @brief Reconstructs the exact shared curves and all trim loops, including inner rims.
 * @param source Input body.
 * @param vertices Mapped positions.
 * @return Checked shell or failure without partial publication.
 */
Body Detail::BodyMotion::Patches(const Body& source, std::span<const Point> vertices) const {
    const auto& shell    = source.Shell();
    const auto& geometry = *shell.geometry_;
    if (const auto& turn = geometry.turn_) {
        if (!turn->Trims().empty()) {
            return {};
        }
        auto   points = turn->Charts().Shell().vertices_;
        double zone   = ZoneTolerance();
        if (!Place(points, zone)) {
            return {};
        }
        return PeriodicTurn::Join(Patches(turn->Charts(), points), turn->pairs_);
    }
    std::vector<TrimmedFace> faces(shell.faces_.size());
    for (Index i = 0; i < faces.size(); ++i) {
        auto& target    = faces[i];
        target.surface_ = Patch(geometry.surfaces_[i]);
        if (!target.surface_) {
            return {};
        }
        target.reversed_    = bool(geometry.reversed_[i]) != Reversed();
        target.uncertainty_ = geometry.uncertainty_;
        CopyRings(shell, shell.faces_[i], target, Reversed());
    }
    std::vector<CurveEdge> curves;
    curves.reserve(geometry.curves_.size());
    for (Index i = 0; i < geometry.curves_.size(); ++i) {
        const auto& curve = geometry.curves_[i];
        if (!curve) {
            continue;
        }
        const auto              polygon = curve->Controls();
        std::vector<glm::dvec4> controls(polygon.begin(), polygon.end());
        MapControls(controls);
        auto placed = Curve::Adopt(Basis(curve->Space()), std::move(controls));
        if (!placed) {
            return {};
        }
        curves.push_back({*source.EdgeVertices(i), std::move(*placed), i + 1});
    }
    return Body::FromPatches(vertices, faces, curves);
}

}
