/**
 * @file stroke.cc
 * @brief Paints connected logical vertices on a frozen posed mesh using atomic strokes.
 */

#include "stroke.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace XOS::TS::Rig {

namespace {

/**
 * @brief Preserves locked influences and distributes the remainder proportionally.
 * @param row Private working row, sorted by bone.
 * @param active Active unlocked group.
 * @param value Requested normalized contribution.
 * @param locks Protected groups.
 * @param changed Set on a real change, left untouched for a saturated sample.
 * @return False when positive residual weight has no existing recipient.
 */
bool Paint(
    Weights&                 row,
    BoneId                   active,
    double                   value,
    const std::vector<bool>& locks,
    bool&                    changed) {
    double fixed = 0, others = 0;
    for (const auto& entry : row) {
        if (locks[entry.bone_]) {
            fixed += entry.weight_;
        } else if (entry.bone_ != active) {
            others += entry.weight_;
        }
    }
    const double budget = std::max(0.0, 1 - fixed);
    value               = std::clamp(value, 0.0, budget);
    if (others == 0 && budget - value > 1e-12) {
        return false;
    }
    if (Detail::Weight(row, active) == value) {
        return true;
    }
    auto it = std::ranges::lower_bound(row, active, {}, &Influence::bone_);
    if (it == row.end() || it->bone_ != active) {
        it = row.insert(it, Influence{active, 0});
    }
    it->weight_ = others > 0 ? value : budget;
    for (auto& entry : row) {
        if (entry.bone_ != active && !locks[entry.bone_] && others > 0) {
            entry.weight_ = (entry.weight_ / others) * (budget - value);
        }
    }
    changed = true;
    return true;
}

/**
 * @brief Resolves a hit to its visible logical polygon, independent of tessellation diagonals.
 * @param stroke Frozen mesh index and triangle prefixes.
 * @param mesh Preview retained by the session throughout the stroke.
 * @param hit Hit triangle in checked tessellation order.
 * @param center Ray hit in mesh space.
 * @return Borrowed polygon corners, or the hit triangle when a reflex edge hides part of the face.
 */
std::span<const uint32_t>
Seeds(const Detail::Stroke& stroke, const Soup& mesh, uint32_t hit, const glm::dvec3& center) {
    const auto& first    = stroke.first_triangles_;
    const auto  face     = size_t(std::ranges::upper_bound(first, hit) - first.begin() - 1);
    const auto  count    = mesh.FacesVerticesCount().Data()[face];
    const auto& triangle = stroke.surface_.triangles_[hit];
    if (count == 3) {
        return triangle;
    }

    /*
     * Each earlier n-gon emitted n-2 triangles. Respect separately padded face
     * ranges when present. The hit can see the entire ring if it lies inside
     * every directed edge half-plane in the face projection.
     */
    const auto   starts = mesh.FacesVerticesStart().View();
    const size_t begin  = starts.empty() ? first[face] + 2 * face : starts[face];
    const auto   ring   = mesh.FacesIndices().View().subspan(begin, count);
    const auto   points = stroke.surface_.points_;
    const auto   offset = [&](uint32_t v) { return glm::dvec3(points[v]) - center; };
    glm::dvec3   normal(0);
    auto         previous = offset(ring.back());
    for (auto v : ring) {
        const auto next = offset(v);
        normal += glm::cross(previous, next);
        previous = next;
    }
    const double tolerance = 32 * std::numeric_limits<double>::epsilon() * glm::dot(normal, normal);
    for (auto v : ring) {
        const auto next = offset(v);
        if (glm::dot(glm::cross(previous, next), normal) < -tolerance) {
            return triangle;
        }
        previous = next;
    }
    return ring;
}

/**
 * @brief Visits vertices reachable along surface edges within the brush radius.
 * @param stroke Frozen hit geometry, neighbors and distance scratch.
 * @param seeds Directly reachable logical corners of the hit face.
 * @param center Hit point on the triangle.
 * @return Sparse distances in increasing order, one per visited point.
 */
std::vector<std::pair<double, uint32_t>>
Neighborhood(Detail::Stroke& stroke, std::span<const uint32_t> seeds, const glm::dvec3& center) {
    using Node = std::pair<double, uint32_t>;
    std::priority_queue<Node, std::vector<Node>, std::greater<>> queue;
    std::vector<Node>                                            visited;
    const auto                                                   points = stroke.surface_.points_;
    const auto offer = [&](uint32_t v, double distance) {
        if (distance < stroke.brush_.radius_ && distance < stroke.distance_[v]) {
            queue.emplace(distance, v);
            stroke.distance_[v] = distance;
        }
    };

    /*
     * Seed from the hit face only. Close but disconnected sheets cannot be visited.
     * Reset the sparse scratch even when growing the queue fails.
     */
    try {
        for (auto v : seeds) {
            offer(v, glm::distance(glm::dvec3(points[v]), center));
        }
        while (!queue.empty()) {
            const auto [distance, v] = queue.top();
            queue.pop();
            if (distance != stroke.distance_[v]) {
                continue;
            }
            visited.emplace_back(distance, v);
            for (auto neighbor : stroke.neighbors_[v]) {
                offer(
                    neighbor,
                    distance + glm::distance(glm::dvec3(points[v]), glm::dvec3(points[neighbor])));
            }
        }
    } catch (...) {
        std::ranges::fill(stroke.distance_, std::numeric_limits<double>::infinity());
        throw;
    }
    for (const auto& item : visited) {
        stroke.distance_[item.second] = std::numeric_limits<double>::infinity();
    }
    return visited;
}
}

/**
 * @brief Protects a bone's contributions against painting and direct edits.
 * @param bone Index of the weight group.
 * @param locked True to protect the group.
 * @return Failure for an invalid index.
 */
Result Session::Lock(BoneId bone, bool locked) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (bone >= current_->locked_.size()) {
        return {Status::INVALID};
    }
    if (current_->locked_[bone] == locked) {
        return {};
    }
    auto next           = std::make_shared<Detail::State>(*current_);
    next->locked_[bone] = locked;
    return Publish(next);
}

/**
 * @brief Starts a single undoable stroke on a frozen posed surface.
 * @param bone Unlocked active bone.
 * @param brush Copied strength and falloff settings.
 * @return Failure if another stroke is active or the settings are invalid.
 */
Result Session::BeginStroke(BoneId bone, const Brush& brush) {
    if (edit_start_) {
        return {Status::CONFLICT};
    }
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (bone >= current_->bones_.size() || !(brush.radius_ > 0 && std::isfinite(brush.radius_)) ||
        !(brush.strength_ >= 0 && brush.strength_ <= 1 && brush.weight_ >= 0 &&
          brush.weight_ <= 1) ||
        brush.tool_ < Tool::DRAW || brush.tool_ > Tool::SMOOTH) {
        return {Status::INVALID};
    }
    if (current_->locked_[bone]) {
        return {Status::LOCKED};
    }
    auto stroke        = std::make_unique<Detail::Stroke>();
    stroke->bone_      = bone;
    stroke->brush_     = brush;
    stroke->candidate_ = std::make_shared<Detail::State>(*current_);
    if (!stroke->surface_.Build(*preview_)) {
        return {Status::UNSAFE_MESH};
    }

    /*
     * Use original polygon edges. Rendering diagonals do not alter smooth brushes.
     * The closed oriented fan contributes each outgoing neighbor exactly once.
     */
    stroke->neighbors_.resize(current_->rows_.size());
    const auto counts = preview_->FacesVerticesCount().View();
    const auto starts = preview_->FacesVerticesStart().View();
    stroke->first_triangles_.resize(counts.size());
    size_t offset = 0;
    for (size_t f = 0; f < counts.size(); ++f) {
        stroke->first_triangles_[f] = static_cast<uint32_t>(offset - 2 * f);
        const auto ring =
            preview_->FacesIndices().View().subspan(starts.empty() ? offset : starts[f], counts[f]);
        for (size_t i = 0; i < ring.size(); ++i) {
            stroke->neighbors_[ring[i]].push_back(ring[(i + 1) % ring.size()]);
        }
        offset += counts[f];
    }
    stroke->distance_.assign(current_->rows_.size(), std::numeric_limits<double>::infinity());
    stroke_ = std::move(stroke);
    return {};
}

/**
 * @brief Paints connected vertices near the first ray hit on the frozen surface.
 * @param origin Mesh-local ray origin.
 * @param direction Nonzero mesh-local ray direction.
 * @param pressure Sample pressure in [0, 1].
 * @return Failure leaves the previous samples intact.
 */
Result Session::Dab(const glm::dvec3& origin, const glm::dvec3& direction, double pressure) {
    const double length = glm::length(direction);
    if (!stroke_ || !(length > 0 && std::isfinite(length)) || !(pressure >= 0 && pressure <= 1) ||
        glm::any(glm::isnan(origin)) || glm::any(glm::isinf(origin))) {
        return {Status::INVALID};
    }
    auto&          stroke = *stroke_;
    const auto     ray    = direction / length;
    double         limit  = std::numeric_limits<double>::infinity();
    const uint32_t face   = stroke.surface_.Ray(origin, ray, limit);
    if (face == UINT32_MAX) {
        return {Status::NO_MATCH};
    }
    const auto  center = origin + ray * limit;
    const auto& brush  = stroke.brush_;
    const auto  bone   = stroke.bone_;

    /*
     * Keep reads on the previous COW version for an order-independent blur.
     * A conflict or allocation failure never partially applies a sample.
     */
    const auto& previous = stroke.candidate_->rows_;
    auto        rows     = previous;
    bool        changed  = false;
    const auto  seeds    = Seeds(stroke, *preview_, face, center);
    for (const auto& [distance, v] : Neighborhood(stroke, seeds, center)) {
        const double t       = 1 - distance / brush.radius_;
        const double alpha   = pressure * brush.strength_ * t * t * (3 - 2 * t);
        const double initial = Detail::Weight(previous.Ref(v), bone);
        double       goal    = brush.weight_;
        if (brush.tool_ == Tool::ADD) {
            goal = initial + brush.weight_;
        } else if (brush.tool_ == Tool::SUBTRACT) {
            goal = initial - brush.weight_;
        } else if (brush.tool_ == Tool::SMOOTH) {
            goal = 0;
            for (auto neighbor : stroke.neighbors_[v]) {
                goal += Detail::Weight(previous.Ref(neighbor), bone);
            }
            goal /= stroke.neighbors_[v].size();
        }
        const double value = std::clamp(std::lerp(initial, goal, alpha), 0.0, 1.0);
        if (initial == value) {
            continue;
        }
        if (!Paint(rows[v], bone, value, current_->locked_, changed)) {
            return {Status::INVALID_WEIGHTS, v};
        }
    }
    stroke.candidate_->rows_ = std::move(rows);
    stroke.changed_ |= changed;
    return {};
}

/**
 * @brief Validates and commits all samples as one operation.
 * @return The stroke is discarded on validation failure.
 */
Result Session::EndStroke() {
    if (!stroke_) {
        return {Status::INVALID};
    }
    auto stroke = std::move(stroke_);
    return stroke->changed_ ? Publish(stroke->candidate_) : Result{};
}

/**
 * @brief Discards pending samples without affecting published state.
 */
void Session::CancelStroke() noexcept {
    stroke_.reset();
}

}
