/**
 * @file transform.cc
 * @brief Publish renderer-independent snapshots at the native control's transaction boundaries.
 */

#include "renderer.h"
#include "placement.h"
#include "pose-reset.h"
#include "proportional-scale.h"
#include "components/nerion/scene/group.h"
#include "app/sr3d/model/bed-placement.h"
#include "components/nerion/scene/scene-bounds.h"
#include <limits>
#include "app/sr3d/event/transform.h"
#include "components/nerion/renderable/transformer.h"

#include "components/nerion/scene/object-transform.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/euler_angles.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace XOS::Sr3d::Detail {
namespace {

using Property = TransformEdit::Property;
using Phase    = TransformChanged::Phase;

/**
 * @brief Resolve one authored component without assuming a packed vector representation.
 * @param model Selected document root.
 * @param property Editable property.
 * @param axis Validated axis index.
 * @return Target scalar, in world units, radians or local scale.
 */
float& Scalar(Nerion::Object3D& model, Property property, int axis) {
    auto& vector = property == Property::POSITION   ? model.position_
                   : property == Property::ROTATION ? model.rotation_
                                                    : model.scale_;
    return axis == 0 ? vector.x_ : axis == 1 ? vector.y_ : vector.z_;
}

/**
 * @brief Read the editable parent, leaving the baked child orientation intact.
 * @param model Imported object root, expressed in the world frame.
 * @param extents Original unscaled XYZ dimensions.
 * @return Numeric values safe to retain after the scene closes.
 */
TransformSnapshot Snapshot(const Nerion::Object3D& model, const std::array<float, 3>& extents) {
    constexpr float kDegrees = 180.f / std::numbers::pi_v<float>;
    const auto&     p        = model.position_;
    const auto&     r        = model.rotation_;
    const auto&     s        = model.scale_;
    return {
        true,
        {                       p.x_,                        p.y_,                        p.z_},
        {            r.x_ * kDegrees,             r.y_ * kDegrees,             r.z_ * kDegrees},
        {                       s.x_,                        s.y_,                        s.z_},
        {extents[0] * std::abs(s.x_), extents[1] * std::abs(s.y_), extents[2] * std::abs(s.z_)}
    };
}

}

/**
 * @brief Snapshot authored radians, not rounded UI angles or GPU geometry.
 * @return One value object per participant.
 */
std::vector<SavedTransform> DashboardRenderer::SaveTransforms() const {
    std::vector<SavedTransform> poses;
    poses.reserve(input_.selection_.size());
    for (const int index : input_.selection_) {
        poses.push_back(SaveTransform(index));
    }
    return poses;
}

/** @brief Capture an individual row, independent of the selection. */
SavedTransform DashboardRenderer::SaveTransform(int index) const {
    const auto&    entry = entries_[index];
    const auto&    node  = *entry.root_;
    const auto&    p     = node.position_;
    const auto&    r     = node.rotation_;
    const auto&    s     = node.scale_;
    SavedTransform saved{
        index,
        {p.x_, p.y_, p.z_},
        {r.x_, r.y_, r.z_},
        {s.x_, s.y_, s.z_},
        {},
        node.Children().front()->matrix_
    };
    std::copy_n(glm::value_ptr(entry.residual_), 16, saved.residual_.data());
    return saved;
}

/**
 * @brief Aggregate changes across all participants before posting a history item.
 * @param phase Live preview, final commit or cancellation.
 */
void DashboardRenderer::EndHistory(Phase phase) {
    if (phase == Phase::PREVIEW) {
        return;
    }
    if (phase == Phase::COMMIT && !initial_.empty()) {
        auto after = SaveTransforms();
        playback_.reset();
        if (const auto bus = events_.lock(); bus && initial_ != after) {
            bus->Publish(TransformItem{std::move(initial_), std::move(after)});
        }
    }
    initial_.clear();
}

/**
 * @brief Replay authored object transforms, refresh the gizmo and notify observers.
 * @param change Exact saved values for the affected scene indices.
 */
void DashboardRenderer::Restore(const RestoreTransforms& change) {
    playback_.reset();
    Cancel();
    const auto events = events_.lock();
    for (const auto& saved : change.values_) {
        auto&       entry  = entries_.at(saved.index_);
        picker_.Dirty(saved.index_);
        auto&       root   = *entry.root_;
        const auto  before = Snapshot(root, entry.extents_);
        const auto& p      = saved.position_;
        const auto& r      = saved.rotation_;
        const auto& s      = saved.scale_;
        root.position_.Set(p[0], p[1], p[2]);
        root.rotation_.Set(r[0], r[1], r[2]);
        root.scale_.Set(s[0], s[1], s[2]);
        root.Children().front()->matrix_ = saved.child_;
        entry.residual_                  = glm::make_mat4(saved.residual_.data());
        if (events) {
            events->Publish(
                TransformChanged{root.Id(), Phase::COMMIT, before, Snapshot(root, entry.extents_)});
        }
    }
    if (model_ == pivot_) {
        AlignPivot();
    }
    PublishTransform();
    Invalidate();
}

/**
 * @brief Reset the actual roots, preserving authored mesh coordinates and untouched channels.
 * @param request Per-row or whole-inspector action.
 */
void DashboardRenderer::ResetTransform(const TransformReset& request) {
    using Target      = TransformReset::Target;
    const auto events = events_.lock();
    if (!events || !input_.enabled_ || !input_.selected_ || input_.locked_ || input_.busy_ ||
        input_.selection_.empty() || numeric_ ||
        transformer_->Active() != Nerion::ControlHandle::NONE) {
        return;
    }
    const bool      group    = input_.selection_.size() > 1;
    const bool      all      = request.target_ == Target::ALL;
    constexpr float infinity = std::numeric_limits<float>::infinity();
    glm::vec3       low{infinity}, high{-infinity};
    for (int index : input_.selection_) {
        if (index < 0 || std::size_t(index) >= entries_.size() ||
            std::size_t(index) >= input_.objects_.size() || input_.objects_[index].hidden_ ||
            input_.objects_[index].locked_) {
            return;
        }
        if (group && all) {
            // Predict the bounds after clearing rotation and scale, before committing any pose.
            const auto& entry  = entries_[index];
            const auto& p      = entry.root_->position_;
            const auto  center = entry.center_ + glm::vec3{p.x_, p.y_, p.z_};
            const auto  half   = .5f * glm::make_vec3(entry.extents_.data());
            low                = glm::min(low, center - half);
            high               = glm::max(high, center + half);
        }
    }
    std::optional<glm::vec3> center;
    if (group && (all || request.target_ == Target::POSITION)) {
        const auto& p = pivot_->position_;
        center        = glm::vec3{p.x_, p.y_, p.z_};
        for (int i = 0; i < 3; ++i) {
            (*center)[i] = CenterOffset(all ? std::midpoint(low[i], high[i]) : (*center)[i]);
        }
    }
    std::vector<SavedTransform> before;
    RestoreTransforms           changed;
    for (int index : input_.selection_) {
        const auto original = SaveTransform(index);
        auto       pose     = original;
        if (!ResetPose(pose, request.target_, center)) {
            return;
        }
        if (pose != original) {
            before.push_back(original);
            changed.values_.push_back(pose);
        }
    }
    if (!before.empty()) {
        Restore(changed);
        events->Publish(TransformItem{std::move(before), std::move(changed.values_)});
    }
}

/**
 * @brief Resolve all contact points before moving any root, including rotated children.
 * @param request Whether to preserve assembly offsets, place parts separately or center XY.
 */
void DashboardRenderer::GroundSelection(const PlaceOnBed& request) {
    using Policy      = PlaceOnBed::Policy;
    const auto events = events_.lock();
    if (!events || !input_.enabled_ || input_.busy_ || input_.selection_.empty() ||
        (request.policy_ != Policy::GROUP && request.policy_ != Policy::INDIVIDUAL &&
         request.policy_ != Policy::CENTER)) {
        return;
    }
    Cancel();
    constexpr float    infinity = std::numeric_limits<float>::infinity();
    glm::vec3          low{infinity}, high{-infinity};
    std::vector<float> contacts;
    contacts.reserve(input_.selection_.size());
    for (int index : input_.selection_) {
        if (index < 0 || std::size_t(index) >= entries_.size() ||
            std::size_t(index) >= input_.objects_.size() || input_.objects_[index].hidden_ ||
            input_.objects_[index].locked_) {
            return;
        }
        const auto box = Nerion::SceneBounds::From(*entries_[index].root_);
        if (!box) {
            return;
        }
        const auto& a = box->minimum_;
        const auto& b = box->maximum_;
        if (!std::isfinite(a.x_) || !std::isfinite(a.y_) || !std::isfinite(a.z_) ||
            !std::isfinite(b.x_) || !std::isfinite(b.y_) || !std::isfinite(b.z_)) {
            return;
        }
        low  = glm::min(low, glm::vec3{a.x_, a.y_, a.z_});
        high = glm::max(high, glm::vec3{b.x_, b.y_, b.z_});
        contacts.push_back(a.z_);
    }
    const auto                  center   = BedOrigin(low, high);
    const bool                  recenter = request.policy_ == Policy::CENTER;
    std::vector<SavedTransform> before;
    RestoreTransforms           placed;
    before.reserve(contacts.size());
    placed.values_.reserve(contacts.size());
    std::size_t cursor = 0;
    for (int index : input_.selection_) {
        const float z = request.policy_ == Policy::INDIVIDUAL ? contacts[cursor] : low.z;
        ++cursor;
        const glm::vec3 offset{recenter ? center.x : 0.f, recenter ? center.y : 0.f, z};
        const auto      original = SaveTransform(index);
        auto            pose     = original;
        for (int axis = 0; axis != 3; ++axis) {
            if (std::abs(offset[axis]) > 1.e-5f) {
                pose.position_[axis] -= offset[axis];
            }
            if (!std::isfinite(pose.position_[axis])) {
                return;
            }
        }
        if (pose != original) {
            before.push_back(original);
            placed.values_.push_back(pose);
        }
    }
    if (!before.empty()) {
        Restore(placed);
        events->Publish(TransformItem{std::move(before), std::move(placed.values_)});
    }
}

/**
 * @brief Center an axis-aligned manipulator on the combined world bounds.
 */
void DashboardRenderer::AlignPivot() {
    if (input_.selection_.empty()) {
        return;
    }
    auto [low, high] = entries_[*input_.selection_.begin()].Bounds();
    for (const auto index : input_.selection_) {
        const auto bounds = entries_[index].Bounds();
        low               = glm::min(low, bounds[0]);
        high              = glm::max(high, bounds[1]);
    }
    const auto center = (low + high) * .5f;
    const auto extent = high - low;
    pivot_->position_.Set(center.x, center.y, center.z);
    if (input_.selection_.size() == 1) {
        pivot_->position_ = entries_[input_.active_].root_->position_;
    }
    pivot_->rotation_ = {};
    pivot_->scale_.Set(1, 1, 1);
    extents_ = {extent.x, extent.y, extent.z};
}

/**
 * @brief Snapshot each affected transform once, keeping the model hierarchy unchanged.
 */
void DashboardRenderer::BeginGroup() {
    initial_ = SaveTransforms();
    members_.clear();
    if (model_ != pivot_) {
        return;
    }
    const auto& p = pivot_->position_;
    origin_       = {p.x_, p.y_, p.z_};
    members_.reserve(input_.selection_.size());
    for (auto index : input_.selection_) {
        const auto& entry = entries_[index];
        const auto& root  = *entry.root_;
        members_.push_back(
            {index,
             Snapshot(root, entry.extents_),
             Nerion::Detail::LocalTransform(root),
             entry.residual_,
             root.Children().front()->matrix_});
    }
}

/**
 * @brief Recompute each member from the captured pose without accumulating drag errors.
 * @param phase Preview or finish the gesture, restoring all members on cancellation.
 */
void DashboardRenderer::ApplyGroup(Phase phase) {
    const auto events = events_.lock();
    if (!events || members_.empty()) {
        return;
    }
    const auto delta       = glm::translate(Nerion::Detail::LocalTransform(*pivot_), -origin_);
    const bool restore     = phase == Phase::CANCEL || delta == glm::mat4{1};
    /*
     * A shared positive scale preserves the original orientation and any imported shear.
     * Re-decomposing it would introduce rotation noise on every preview.
     */
    const float uniform      = delta[0][0];
    const bool  proportional = uniform > 0 && glm::mat3{delta} == glm::mat3{uniform};
    for (std::size_t i = 0; i < members_.size(); ++i) {
        const auto& item   = members_[i];
        picker_.Dirty(item.index_);
        auto&       entry  = entries_[item.index_];
        auto&       root   = *entry.root_;
        auto&       child  = root.Children().front()->matrix_;
        const auto& before = item.before_;
        if (restore || proportional) {
            const auto& r     = initial_[i].rotation_;
            const auto& p     = before.position_;
            const auto  shift = restore ? glm::vec3{} : glm::vec3{delta[3]};
            const float scale = restore ? 1.f : uniform;
            root.position_.Set(
                p[0] * scale + shift.x, p[1] * scale + shift.y, p[2] * scale + shift.z);
            root.rotation_.Set(r[0], r[1], r[2]);
            root.scale_.Set(
                before.scale_[0] * scale, before.scale_[1] * scale, before.scale_[2] * scale);
            child           = item.child_;
            entry.residual_ = item.residual_;
        } else {
            const auto next = delta * item.local_;
            root.position_.Set(next[3].x, next[3].y, next[3].z);
            /*
             * World scaling of a rotated member can introduce shear. Retain
             * that affine remainder below its editable orthonormal TRS root.
             */
            const glm::mat3 basis{next};
            const auto      x = glm::normalize(basis[0]);
            const auto      z = glm::normalize(glm::cross(x, basis[1]));
            const auto      y = glm::cross(z, x);
            const glm::mat3 rotation{x, y, z};
            auto&           r = root.rotation_;
            glm::extractEulerAngleXYZ(glm::mat4{rotation}, r.x_, r.y_, r.z_);
            root.scale_.Set(glm::length(basis[0]), glm::length(basis[1]), glm::length(basis[2]));
            if (pivot_->scale_.x_ != pivot_->scale_.y_ || pivot_->scale_.y_ != pivot_->scale_.z_) {
                const auto shear = glm::mat4{
                    glm::inverse(glm::mat3{Nerion::Detail::LocalTransform(root)}) * basis};
                entry.residual_ = shear * item.residual_;
                const auto local =
                    shear * (item.child_ ? glm::make_mat4(item.child_->data()) : glm::mat4{1});
                child.emplace();
                std::copy_n(glm::value_ptr(local), 16, child->data());
            } else {
                child           = item.child_;
                entry.residual_ = item.residual_;
            }
        }
        events->Publish(TransformChanged{root.Id(), phase, before, Snapshot(root, entry.extents_)});
    }
    if (phase != Phase::PREVIEW) {
        members_.clear();
        AlignPivot();
    }
    PublishTransform();
}

/**
 * @brief Populate a newly mounted inspector without sending an edit notification.
 */
void DashboardRenderer::PublishTransform() const {
    if (const auto events = events_.lock()) {
        const bool selected = input_.enabled_ && input_.selected_;
        auto       current  = selected ? Snapshot(*model_, extents_) : TransformSnapshot{};
        current.locked_     = input_.locked_ || input_.busy_;
        // A group proxy returns to zero rotation and unit scale after each gesture.
        // Resolve button availability from its members without inspecting any meshes.
        if (selected && !current.locked_) {
            auto&      flags = current.resettable_;
            const bool group = input_.selection_.size() > 1;
            flags[0]         = std::ranges::any_of(current.position_, [group](float value) {
                return group ? CenterOffset(value) != 0 : value != 0;
            });
            for (int index : input_.selection_) {
                const auto& entry = entries_[index];
                const auto& root  = *entry.root_;
                const auto& r     = root.rotation_;
                const auto& s     = root.scale_;
                flags[1] |= r.x_ != 0 || r.y_ != 0 || r.z_ != 0;
                flags[2] |= s.x_ != 1 || s.y_ != 1 || s.z_ != 1 || entry.residual_ != glm::mat4{1};
                if (flags[1] && flags[2]) {
                    break;
                }
            }
        }
        events->Publish(current);
    }
}

/**
 * @brief Forward changes from the native Transformer without retaining the scene or window.
 */
void DashboardRenderer::BindTransformer() {
    if (const auto events = events_.lock()) {
        reset_subscription_ = events->Subscribe<TransformReset>(
            [this](const TransformReset& request) { ResetTransform(request); });
        edit_subscription_ = events->Subscribe<TransformEdit>(
            [this](const TransformEdit& edit) { EditTransform(edit); });
    }
    using Stage              = Nerion::EditorControl::Stage;
    transformer_->on_change_ = [this,
                                weak      = events_,
                                target    = std::weak_ptr(model_),
                                before    = TransformSnapshot{},
                                last      = TransformSnapshot{},
                                previewed = false](
                                   Stage stage, Nerion::ControlHandle handle) mutable {
        if (transformer_->Target() == light_pivot_) {
            TransformLight(stage);
            return;
        }
        const auto events = weak.lock();
        const auto model  = target.lock();
        if (!model || !events) {
            return;
        }
        using Handle = Nerion::ControlHandle;
        if (input_.enabled_ && input_.snap_mm_ && stage == Stage::CHANGE &&
            handle >= Handle::MOVE_X && handle <= Handle::MOVE_SCREEN) {
            const auto& p      = model->position_;
            const auto  result = SnapTravel(before.position_, {p.x_, p.y_, p.z_});
            model->position_.Set(result[0], result[1], result[2]);
        }
        const auto current = Snapshot(*model, extents_);
        if (stage == Stage::BEGIN) {
            BeginGroup();
            before = last = current;
            previewed     = false;
            return;
        }

        /*
         * PointerUp can repeat the final motion. Commit once, but never turn
         * a click with no change into a document modification.
         */
        const bool preview = stage == Stage::CHANGE;
        if ((preview && current == last) || (!preview && current == before && !previewed)) {
            return;
        }
        const auto phase = preview                                    ? Phase::PREVIEW
                           : stage == Stage::END && current != before ? Phase::COMMIT
                                                                      : Phase::CANCEL;
        last             = current;
        previewed        = preview;
        if (model == pivot_) {
            ApplyGroup(phase);
            EndHistory(phase);
            return;
        }
        picker_.Dirty(input_.active_);
        EndHistory(phase);
        PublishTransform();
        events->Publish(TransformChanged{model->Id(), phase, before, current});
    };
}

/**
 * @brief Abandon a live inspector transaction during tool or selection changes.
 */
void DashboardRenderer::CancelTransform() {
    if (numeric_) {
        EditTransform({numeric_->property_, numeric_->axis_, Phase::CANCEL});
    }
}

/**
 * @brief Submit exactly one commit per drag or text session, ignoring no-op changes.
 * @param edit New preview in inspector units or a gesture boundary.
 */
void DashboardRenderer::EditTransform(const TransformEdit& edit) {
    const auto events = events_.lock();
    if (!events || !input_.enabled_ || !input_.selected_ || input_.locked_ || edit.axis_ < 0 ||
        edit.axis_ >= 3 || transformer_->Active() != Nerion::ControlHandle::NONE) {
        return;
    }
    if (numeric_ && (numeric_->axis_ != edit.axis_ || numeric_->property_ != edit.property_)) {
        return;
    }
    const bool linked = input_.scale_linked_ &&
                        (edit.property_ == Property::SIZE || edit.property_ == Property::SCALE);
    auto& scalar = Scalar(*model_, edit.property_, edit.axis_);
    auto  phase  = edit.phase_;
    if (phase == Phase::PREVIEW) {
        float next = edit.value_;
        if (edit.property_ == Property::ROTATION) {
            next *= std::numbers::pi_v<float> / 180.f;
        }
        if (edit.property_ == Property::SIZE) {
            if (!(extents_[edit.axis_] > 0)) {
                return;
            }
            next /= extents_[edit.axis_];
        }
        if ((edit.property_ == Property::SCALE || edit.property_ == Property::SIZE) &&
            (!(next > 0) || !std::isfinite(next * extents_[edit.axis_]))) {
            return;
        }
        if (!std::isfinite(next) || next == scalar) {
            return;
        }
        const auto baseline = numeric_ ? numeric_->before_ : Snapshot(*model_, extents_);
        std::optional<std::array<float, 3>> scales;
        if (linked) {
            scales = ProportionalScale(baseline.scale_, extents_, edit.axis_, next);
            if (!scales) {
                return;
            }
        }
        if (!numeric_) {
            BeginGroup();
            numeric_ = NumericGesture{edit.property_, edit.axis_, scalar, baseline};
        }
        if (scales) {
            model_->scale_.Set((*scales)[0], (*scales)[1], (*scales)[2]);
        } else {
            scalar = next;
        }
    } else if (!numeric_) {
        return;
    }
    const auto before = numeric_->before_;
    if (phase != Phase::PREVIEW) {
        if (phase == Phase::CANCEL) {
            if (edit.property_ == Property::SIZE || edit.property_ == Property::SCALE) {
                const auto& scale = before.scale_;
                model_->scale_.Set(scale[0], scale[1], scale[2]);
            } else {
                scalar = numeric_->original_;
            }
        }
        if (scalar == numeric_->original_) {
            phase = Phase::CANCEL;
        }
        numeric_.reset();
    }
    const auto current = Snapshot(*model_, extents_);
    Invalidate();
    if (model_ == pivot_) {
        ApplyGroup(phase);
        EndHistory(phase);
        return;
    }
    picker_.Dirty(input_.active_);
    EndHistory(phase);
    PublishTransform();
    events->Publish(TransformChanged{model_->Id(), phase, before, current});
}

}
