/**
 * @file object-picker.cc
 * @brief Frustum and nearest-surface selection over cached groups of document roots.
 */
#include "object-picker.h"

#include "common/threading/parallel.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/object-3d.h"

#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Sr3d::Detail {
namespace {
using Common::Threading::ParallelFor;

/**
 * @brief Reject disjoint world slabs while retaining flat sheets and grazing rays.
 * @param box A cached group or object, in world units.
 * @param origin World ray origin.
 * @param direction Normalized world ray direction.
 * @param lower Minimum accepted distance.
 * @param upper Nearest known distance, inclusive for ties.
 * @return Whether exact testing may yield a nearer surface.
 */
bool Overlaps(
    const PickBox&    box,
    const glm::dvec3& origin,
    const glm::dvec3& direction,
    double            lower,
    double            upper) noexcept {
    if (box.animated_) {
        return true;
    }
    for (int axis = 0; axis < 3; ++axis) {
        const auto offset = double(box.center_[axis]) - origin[axis];
        const auto half   = box.half_[axis];
        if (direction[axis] == 0) {
            if (std::abs(offset) > half) {
                return false;
            }
            continue;
        }
        const auto a = (offset - half) / direction[axis];
        const auto b = (offset + half) / direction[axis];
        lower        = std::max(lower, std::min(a, b));
        upper        = std::min(upper, std::max(a, b));
        if (lower > upper) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Expand only broad-phase slabs for affine rounding at large world coordinates.
 * @param box Exact center and half extents to guard, in world units.
 */
void Pad(PickBox& box) noexcept {
    constexpr float kGuard = 16 * std::numeric_limits<float>::epsilon();
    box.half_ += kGuard * (glm::abs(box.center_) + box.half_ + 1.f);
}
}

/**
 * @brief Deduplicate repeated drag samples before the next query.
 * @param index Changed document slot.
 */
void ObjectPicker::Dirty(std::size_t index) {
    if (index < boxes_.size() && groups_[index / group_size_].root_) {
        dirty_.push_back(index / group_size_);
        groups_[index / group_size_].root_ = nullptr;
    }
}

/**
 * @brief Refit changed groups independently with no writes to the scene.
 * @param count Number of live roots in renderer order.
 * @param read Stable source of transformed local centers and half extents.
 */
void ObjectPicker::Prepare(std::size_t count, const std::function<PickBox(std::size_t)>& read) {
    const bool rebuild = count != boxes_.size();
    if (!rebuild && dirty_.empty()) {
        return;
    }
    if (rebuild) {
        boxes_.resize(count);
        groups_.resize((count + group_size_ - 1) / group_size_);
    }
    const auto n = rebuild ? groups_.size() : dirty_.size();
    ParallelFor(
        std::size_t{0},
        n,
        [&](std::size_t slot) {
            const auto group = rebuild ? slot : dirty_[slot];
            const auto begin = group * group_size_;
            const auto end   = std::min(begin + group_size_, count);
            glm::vec3  low(std::numeric_limits<float>::infinity()), high(-low);
            bool       animated = false;
            for (auto i = begin; i < end; ++i) {
                auto box = read(i);
                Pad(box);
                boxes_[i] = box;
                low       = glm::min(low, box.center_ - box.half_);
                high      = glm::max(high, box.center_ + box.half_);
                animated |= box.animated_;
            }
            auto& parent = groups_[group];
            parent       = {
                boxes_[begin].root_, low * .5f + high * .5f, high * .5f - low * .5f, animated};
            Pad(parent);
        },
        {.grain_size_ = 8});
    dirty_.clear();
}

/**
 * @brief Filter groups first and reduce worker-local winners in source order.
 * @param ray Read-only camera query, copied for each independent range.
 * @return Nearest actual surface or no hit.
 */
ObjectPicker::Hit ObjectPicker::Nearest(const Nerion::Raycaster& ray) {
    const auto       p = ray.Origin(), d = ray.Direction();
    const glm::dvec3 origin{p.x_, p.y_, p.z_};
    const auto       direction  = glm::normalize(glm::dvec3{d.x_, d.y_, d.z_});
    const auto       intersects = [&](const PickBox& box, double limit) {
        return Overlaps(box, origin, direction, ray.near_, limit);
    };
    std::vector<std::size_t> candidates;
    for (std::size_t g = 0; g < groups_.size(); ++g) {
        if (intersects(groups_[g], ray.far_)) {
            candidates.push_back(g);
        }
    }

    /*
     * Keep private distance limits so exact tests never race or depend on task
     * scheduling. Restrict the number of outputs even for coincident objects.
     */
    const auto       batch = std::max<std::size_t>(4, (candidates.size() + 63) / 64);
    const auto       runs  = (candidates.size() + batch - 1) / batch;
    std::vector<Hit> results(runs);
    ParallelFor(std::size_t{0}, runs, [&](std::size_t run) {
        auto       local = ray;
        auto&      best  = results[run];
        const auto stop  = std::min(candidates.size(), (run + 1) * batch);
        for (auto j = run * batch; j < stop; ++j) {
            const auto start = candidates[j] * group_size_;
            const auto end   = std::min(start + group_size_, boxes_.size());
            for (auto i = start; i < end; ++i) {
                const auto& box = boxes_[i];
                if (!intersects(box, local.far_) || !box.root_->visible_) {
                    continue;
                }
                auto hit = local.IntersectFirst(*box.root_, surfaces_);
                if (hit && (!best || hit->distance_ < local.far_)) {
                    local.far_ = hit->distance_;
                    best.emplace(static_cast<int>(i), std::move(*hit));
                }
            }
        }
    });
    Hit nearest;
    for (auto& hit : results) {
        if (hit && (!nearest || hit->second.distance_ < nearest->second.distance_)) {
            nearest = std::move(hit);
        }
    }
    return nearest;
}

/**
 * @brief Project the same centers as the inspector, independent of geometry tessellation.
 * @param view Live camera pose, clipping interval and logical size.
 * @param rect Inclusive screen-space marquee in sorted order.
 * @param eligible Thread-safe predicate for selectable roots.
 * @return Sorted stable hits for a single document transaction.
 */
std::vector<int> ObjectPicker::Box(
    const Nerion::Detail::CameraViewport& view,
    glm::vec4                             rect,
    const std::function<bool(int)>&       eligible) const {
    const auto&     eye = view.pose_.eye_;
    const glm::vec3 origin{eye.x_, eye.y_, eye.z_};
    const auto      toEye                 = glm::transpose(Nerion::Detail::CameraAxes(view.pose_));
    const auto [left, right, bottom, top] = view.bounds_;
    const float sx                        = view.size_.x_ / (right - left);
    const float sy                        = view.size_.y_ / (top - bottom);

    /*
     * The four screen edges define a truncated pyramid or a rectangular prism.
     * A group straddling the near plane must be clipped before testing its sides.
     * Expand by a logical pixel only here. The exact center test stays inclusive.
     */
    const glm::vec2 low{left + (rect.x - 1) / sx, top - (rect.w + 1) / sy};
    const glm::vec2 high{left + (rect.z + 1) / sx, top - (rect.y - 1) / sy};
    const glm::mat3 extent{glm::abs(toEye[0]), glm::abs(toEye[1]), glm::abs(toEye[2])};
    const auto      overlaps = [&](const PickBox& group) {
        const auto p     = toEye * (group.center_ - origin);
        const auto e     = extent * group.half_;
        const auto start = std::max(view.near_, p.z - e.z);
        const auto stop  = std::min(view.far_, p.z + e.z);
        if (start > stop) {
            return false;
        }
        const float a     = view.orthographic_ ? 1.f : start / view.near_;
        const float b     = view.orthographic_ ? 1.f : stop / view.near_;
        const auto  lower = glm::min(low * a, low * b);
        const auto  upper = glm::max(high * a, high * b);
        return p.x + e.x >= lower.x && p.x - e.x <= upper.x && p.y + e.y >= lower.y &&
               p.y - e.y <= upper.y;
    };

    /*
     * Consecutive output runs keep the document order and active id identical
     * to the scalar projection. The camera is frozen before dispatch.
     */
    constexpr std::size_t         kBatch = 32;
    const auto                    runs   = (groups_.size() + kBatch - 1) / kBatch;
    std::vector<std::vector<int>> parts(runs);
    ParallelFor(std::size_t{0}, runs, [&](std::size_t run) {
        auto&      hits = parts[run];
        const auto stop = std::min((run + 1) * kBatch, groups_.size());
        for (auto group = run * kBatch; group < stop; ++group) {
            if (!overlaps(groups_[group])) {
                continue;
            }
            const auto end = std::min((group + 1) * group_size_, boxes_.size());
            for (auto i = group * group_size_; i < end; ++i) {
                const auto p = toEye * (boxes_[i].center_ - origin);
                if (p.z < view.near_ || p.z > view.far_) {
                    continue;
                }
                const float ratio = view.orthographic_ ? 1.f : view.near_ / p.z;
                const float x     = (p.x * ratio - left) * sx;
                const float y     = (top - p.y * ratio) * sy;
                const auto  index = static_cast<int>(i);
                if (x >= rect.x && x <= rect.z && y >= rect.y && y <= rect.w &&
                    boxes_[i].root_->visible_ && eligible(index)) {
                    hits.push_back(index);
                }
            }
        }
    });
    if (runs == 1) {
        return std::move(parts.front());
    }
    std::size_t total = 0;
    for (const auto& part : parts) {
        total += part.size();
    }
    std::vector<int> hits;
    hits.reserve(total);
    for (const auto& part : parts) {
        hits.insert(hits.end(), part.begin(), part.end());
    }
    return hits;
}
}
