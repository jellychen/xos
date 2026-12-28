/**
 * @file loop-cut.cc
 * @brief Trace the opposite rails of even-sided faces on the visible control cage.
 */
#include "renderer.h"
#include "app/sr3d/model/pick-view.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/camera/viewport.h"
#include "components/nerion/scene/object-transform.h"
#include "components/nerion/scene/group.h"
#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <unordered_map>

namespace XOS::Sr3d::Detail {
namespace {
using Id = std::uint64_t;

/** @brief Preserve rail direction when crossing into the next polygon. */
Id Rail(std::uint32_t a, std::uint32_t b) {
    return (Id(a) << 32) | b;
}

Id Reverse(Id id) {
    return (id << 32) | (id >> 32);
}
}

/** @brief One lens-specific pick index. No mesh cloning or triangulation on mouse moves. */
class LoopPreview final {
public:

    SkSize size_;
    Id     seed_     = 0;
    float  position_ = .5f;
    int    count_    = 0;

    /** @brief Cache a screen grid for edges that can start an actual cut. */
    LoopPreview(
        const Cage&               cage,
        const Nerion::Camera&     camera,
        const glm::mat4&          transform,
        SkSize                    size,
        std::shared_ptr<PickView> viewIndex)
        : size_(size), visibility_(std::move(viewIndex)) {
        const Nerion::Detail::CameraViewport view{
            camera, size.width() / size.height(), {size.width(), size.height()}
        };
        const auto      eye = view.pose_.eye_;
        const glm::vec3 origin{eye.x_, eye.y_, eye.z_};
        const auto      axes = glm::transpose(Nerion::Detail::CameraAxes(view.pose_));
        const auto [left, right, bottom, top] = view.bounds_;
        orthographic_                         = view.orthographic_;
        screen_.reserve(cage.points_.size());
        for (auto point : cage.points_) {
            const auto  p     = axes * (glm::vec3(transform * glm::vec4(point, 1)) - origin);
            const float ratio = orthographic_ ? 1.f : view.near_ / std::max(view.near_, p.z);
            screen_.emplace_back(
                (p.x * ratio - left) * size.width() / (right - left),
                (top - p.y * ratio) * size.height() / (top - bottom),
                p.z);
        }
        for (std::size_t i = 0; i + 1 < cage.offsets_.size(); ++i) {
            const auto face = cage.Face(i);
            const auto n    = face.size();
            if (n < 4 || n % 2) {
                continue;
            }
            for (std::size_t j = 0; j < n; ++j) {
                const auto a = face[j], b = face[(j + 1) % n];
                const auto k        = (j + n / 2) % n;
                across_[Rail(a, b)] = Rail(face[(k + 1) % n], face[k]);
                if (across_.contains(Rail(b, a))) {
                    continue;
                }
                const auto p = screen_[a], q = screen_[b];
                if (std::min(p.z, q.z) < view.near_ || std::max(p.z, q.z) > view.far_) {
                    continue;
                }
                const int  x0 = Tile(std::min(p.x, q.x) - kRadius, size.width());
                const int  x1 = Tile(std::max(p.x, q.x) + kRadius, size.width());
                const int  y0 = Tile(std::min(p.y, q.y) - kRadius, size.height());
                const int  y1 = Tile(std::max(p.y, q.y) + kRadius, size.height());
                const auto id = EdgeId(a, b);
                if ((x1 - x0 + 1) * (y1 - y0 + 1) > 64) {
                    long_edges_.push_back(id);
                    continue;
                }
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        bins_[Rail(x, y)].push_back(id);
                    }
                }
            }
        }
    }

    /** @brief Unproject the closest rail point. A tilted edge needs perspective correction. */
    bool Pick(const Cage& cage, SkPoint cursor, bool centered, int count, bool locked) {
        float      best     = kRadius * kRadius;
        float      depth    = std::numeric_limits<float>::max();
        float      fraction = .5f;
        Id         edge     = 0;
        const auto test     = [&](Id id) {
            const auto      p = screen_[id >> 32], q = screen_[static_cast<unsigned>(id)];
            const glm::vec2 v(q - p), w(cursor.x() - p.x, cursor.y() - p.y);
            const float     length = glm::dot(v, v);
            if (length < .01f) {
                return;
            }
            const float t        = std::clamp(glm::dot(v, w) / length, 0.f, 1.f);
            const auto  delta    = w - t * v;
            const float distance = glm::dot(delta, delta);
            const float u        = orthographic_ ? t : t * p.z / ((1 - t) * q.z + t * p.z);
            const float z        = std::lerp(p.z, q.z, u);
            if (!locked) {
                if (distance > best || (distance == best && z >= depth)) {
                    return;
                }
                const auto at =
                    glm::mix(cage.points_[id >> 32], cage.points_[static_cast<unsigned>(id)], u);
                if (!visibility_->Visible(at)) {
                    return;
                }
            }
            depth    = z;
            best     = distance;
            edge     = id;
            fraction = centered || count > 1 ? .5f : std::clamp(u, .0001f, .9999f);
        };
        if (locked && seed_) {
            // Only the fraction may change between a successful press and release.
            test(seed_);
        } else {
            const auto key =
                Rail(Tile(cursor.x(), size_.width()), Tile(cursor.y(), size_.height()));
            if (const auto it = bins_.find(key); it != bins_.end()) {
                for (auto id : it->second) {
                    test(id);
                }
            }
            for (auto id : long_edges_) {
                test(id);
            }
        }
        if (edge == seed_ && position_ == fraction && count_ == count) {
            return false;
        }
        seed_     = edge;
        position_ = fraction;
        count_    = count;
        return true;
    }

    /** @brief Walk both sides of an open strip, or close a full ring exactly once. */
    std::vector<Nerion::LineSegment> Lines(const Cage& cage) const {
        std::vector<Nerion::LineSegment> result;
        if (!seed_) {
            return result;
        }
        const auto point = [&](Id rail, float t) {
            const auto a = cage.points_[rail >> 32], b = cage.points_[static_cast<unsigned>(rail)];
            const auto p = a + (b - a) * t;
            return Nerion::Vec3{p.x, p.y, p.z};
        };
        for (Id start : {seed_, Reverse(seed_)}) {
            auto current = start;
            for (std::size_t steps = 0; steps < cage.offsets_.size(); ++steps) {
                const auto it = across_.find(current);
                if (it == across_.end()) {
                    break;
                }
                const auto next = it->second;
                for (int i = 1; i <= count_; ++i) {
                    float t = count_ == 1 ? position_ : float(i) / (count_ + 1);
                    if (start != seed_) {
                        t = 1 - t;
                    }
                    result.push_back({point(current, t), point(next, t)});
                }
                if (next == start) {
                    return result;
                }
                current = next;
            }
        }
        return result;
    }

private:

    static constexpr float kRadius = 10;

    static int Tile(float value, float extent) {
        return static_cast<int>(std::clamp(value, 0.f, extent) / 48.f);
    }

    std::shared_ptr<PickView>       visibility_;
    bool                            orthographic_{};
    std::vector<glm::vec3>          screen_;
    std::unordered_map<Id, Id>      across_;
    std::unordered_map<Id, PartIds> bins_;
    PartIds                         long_edges_;
};

void DashboardRenderer::ClearLoop() {
    knife_points_.clear();
    knife_plane_.reset();
    knife_drag_ = false;
    knife_snap_ = 0;
    DrawKnife({});
    cut_pressed_      = false;
    loop_.reset();
    cut_cursor_.reset();
    DrawLoop({});
}

void DashboardRenderer::RefreshLoop() {
    if (loop_ && cut_cursor_) {
        PreviewLoop(*cut_cursor_, loop_->size_, cut_center_, false);
    }
}

void DashboardRenderer::PreviewLoop(SkPoint cursor, SkSize size, bool centered, bool commit) {
    const auto cage = CageFor(input_.active_);
    if (!cage || input_.locked_) {
        return;
    }
    if (!loop_ || loop_->size_ != size) {
        const auto& entry      = entries_.at(input_.active_);
        const auto  world      = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
        auto        visibility = Picking(size, input_);
        if (!visibility) {
            return;
        }
        loop_ = std::make_shared<LoopPreview>(*cage, *camera_, world, size, std::move(visibility));
    }
    cut_center_ = centered;
    cut_cursor_ = cursor;
    if (loop_->Pick(*cage, cursor, centered, input_.segments_, cut_pressed_)) {
        DrawLoop(loop_->Lines(*cage));
    }
    if (commit && loop_->seed_ && preview_lines_) {
        if (const auto bus = events_.lock()) {
            bus->Publish(PartPick{
                input_.active_, 1, {loop_->seed_}, false, MeshAction::RING_CUT, loop_->position_});
        }
    }
}
}
