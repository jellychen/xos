/**
 * @file rig.cc
 * @brief Keep the draw and hit-test basis identical, including imported residual transforms.
 */
#include "renderer.h"
#include "components/ui/backend/key-event.h"
#include "app/sr3d/model/rig-view.h"
#include "components/nerion/scene/object-transform.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/scene/camera/axes.h"
#include <algorithm>
#include <cstdlib>
#include <cmath>

namespace XOS::Sr3d::Detail {
void DashboardRenderer::SyncRig(const ObjectInteraction& input) {
    auto rig = input.rig_;
    if (!rig || rig->hidden_ || !helpers_ || input.active_ < 0 ||
        size_t(input.active_) >= entries_.size()) {
        if (armature_) {
            armature_->Remove();
        }
        armature_.reset();
        rig_drag_ = rig_modal_ = rig_box_ = rig_box_ready_ = false;
        rig_tween_                                         = 0;
        rig_cursor_.reset();
        return;
    }
    if (!armature_) {
        armature_ = helpers_->CreateChild<Nerion::ArmatureGuide>();
    }
    const auto& entry = entries_[input.active_];
    auto&       a     = *armature_;
    const auto  tool  = rig->transform_.value_or(rig->tool_);
    if (a.pose_ != rig->Posing() || a.painting_ != rig->Painting()) {
        rig_box_ = rig_box_ready_ = false;
        a.box_.reset();
    }
    if (a.tool_ != tool || a.active_ != rig->active_ || a.pose_ != rig->Posing() ||
        a.painting_ != rig->Painting()) {
        a.hover_ = {};
    }
    if (rig->status_ == "@rigNeedKeys" && !rig->transform_) {
        rig_tween_ = 0;
        rig_modal_ = false;
    }
    a.motion_ = rig->motion_;
    a.blend_.reset();
    if (rig->tween_ != RigTweenMode::NONE) {
        a.blend_ =
            float(rig->tween_ == RigTweenMode::NEIGHBOR ? (1. + rig->amount_) * .5 : rig->amount_);
    }
    a.world_      = Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    a.bones_      = rig->bones_;
    a.seed_       = rig->first_joint_;
    a.active_     = rig->active_;
    a.tool_       = tool;
    a.joint_      = rig->joint_;
    a.constraint_ = rig->transform_ ? rig->constraint_ : -1;
    a.local_      = rig->local_axis_;
    a.pose_       = rig->Posing() && !rig->Sequence();
    a.stick_      = rig->stick_;
    a.axes_       = rig->axes_;
    a.axis_       = rig->axis_;
    a.painting_   = rig->Painting();
    a.radius_     = (rig->picking_bone_ || rig->sampling_) ? 0.f : float(rig->radius_);
    if (!rig->sampling_ && !rig->picking_bone_ && a.painting_) {
        a.hover_ = {};
    }
    if (!a.painting_ || rig->sampling_ || rig->picking_bone_) {
        a.cursor_.reset();
    }
}

void DashboardRenderer::CancelRigTransform() {
    if (rig_box_ || rig_box_ready_) {
        rig_box_ = rig_box_ready_ = false;
        if (armature_) {
            armature_->box_.reset();
        }
        Invalidate(false);
    }
    if (!rig_modal_ && !rig_drag_) {
        return;
    }
    rig_tween_ = 0;
    rig_modal_ = rig_drag_ = false;
    if (auto bus = events_.lock()) {
        bus->Publish(RigRequest{RigOp::ABORT});
    }
}

// Keyboard transforms are temporary, independent of the persistent tool on the toolbar.
// A press and a single release enclose the entire preview, including axis and numeric input.
bool DashboardRenderer::RigKey(const UI::KeyEvent& key, SkSize size) {
    using C    = Nerion::BoneControl;
    using Tool = C::Tool;
    auto bus   = events_.lock();
    if (!armature_ || !bus || !camera_ || size.isEmpty() || !input_.rig_ || input_.rig_->busy_) {
        return false;
    }
    auto& a = *armature_;
    if (!key.pressed_ || unsigned(a.active_) >= a.bones_.size()) {
        return false;
    }
    const auto ch     = key.symbol_;
    const bool escape = ch == 27 || ch == 0xff1b;
    if (escape && (rig_box_ || rig_box_ready_)) {
        CancelRigTransform();
        return true;
    }
    if (rig_drag_ || rig_modal_) {
        if (escape) {
            CancelRigTransform();
            return true;
        }
        if (rig_drag_) {
            if ((ch == 'i' || ch == 'I') && a.pose_ && rig_moved_) {
                rig_drag_ = false;
                a.hover_  = {};
                bus->Publish(RigRequest{.op_ = RigOp::RELEASE, .index_ = 1, .modifier_ = 1});
            }
            return true;
        }
    }
    auto tweenKey =
        (ch == 'e' || ch == 'E') && (key.control_ || key.super_ || key.shift_ || key.alt_);
    if (a.pose_ && !rig_modal_ && tweenKey) {
        CancelRigTransform();
        auto mode  = key.alt_ && key.shift_         ? RigTweenMode::NEIGHBOR
                     : key.alt_                     ? RigTweenMode::RELAX
                     : (key.control_ || key.super_) ? RigTweenMode::PUSH
                                                    : RigTweenMode::BREAKDOWN;
        rig_tween_ = int(mode);
        rig_modal_ = true;
        rig_number_.clear();
        rig_moved_ = true;
        rig_last_  = rig_start_ =
            rig_cursor_.value_or(glm::vec2(size.width() * .5f, size.height() * .5f));
        rig_pointer_ = rig_start_;
        rig_delta_   = {};
        bus->Publish(RigRequest{
            .op_ = RigOp::PRESS, .index_ = a.active_, .part_ = C::SHAFT, .tween_ = mode});
        return true;
    }
    if (rig_modal_ && rig_tween_) {
        if (ch == 13 || ch == 10 || ch == 0xff0d || ch == 0xff8d || ch == ' ' || ch == 'i' ||
            ch == 'I') {
            rig_modal_ = false;
            rig_tween_ = 0;
            bus->Publish(RigRequest{
                .op_ = RigOp::RELEASE, .index_ = 1, .modifier_ = int(ch == 'i' || ch == 'I')});
            return true;
        }
        if ((ch == 8 || ch == 0xff08 || ch == 127) && !rig_number_.empty()) {
            rig_number_.pop_back();
        } else if (ch == '-' && rig_tween_ == int(RigTweenMode::NEIGHBOR)) {
            if (rig_number_.starts_with('-')) {
                rig_number_.erase(0, 1);
            } else {
                rig_number_.insert(0, 1, '-');
            }
        } else if (
            rig_number_.size() < 6 && ((ch >= '0' && ch <= '9') ||
                                       (ch == '.' && rig_number_.find('.') == std::string::npos))) {
            rig_number_ += char(ch);
        } else {
            return true;
        }
        TransformRig(
            {
                *camera_, size.width() / size.height(), {size.width(), size.height()}
        },
            rig_last_,
            false,
            false);
        return true;
    }
    if ((input_.rig_->Sequence() && input_.rig_->Posing()) || a.painting_ ||
        (!a.pose_ && input_.rig_->bound_) || key.super_ || (!rig_modal_ && key.control_) ||
        key.alt_) {
        return false;
    }
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    const auto lower = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
    if (!rig_modal_ && lower == 'b') {
        rig_box_ready_ = true;
        return true;
    }
    const bool extrude = lower == 'e' && !a.pose_;
    if (lower == 'g' || lower == 'r' || lower == 's' || extrude) {
        const auto& b         = a.bones_[a.active_];
        Tool        requested = lower == 'g' || extrude ? Tool::MOVE
                                : lower == 's'          ? Tool::SCALE
                                                        : Tool::ROTATE;
        if (a.pose_ && b.goal_ && requested != Tool::MOVE) {
            return true;
        }
        auto tool = a.pose_ ? b.Resolve(requested) : requested;
        if (rig_modal_ && tool == rig_tool_) {
            if (a.pose_ && lower == 'r') {
                rig_trackball_ = !rig_trackball_;
                rig_hit_.axis_ = -1;
                rig_local_     = false;
                rig_number_.clear();
                TransformRig(view, rig_last_, key.shift_, key.control_);
            }
            return true;
        }
        CancelRigTransform();
        auto part   = extrude              ? C::TAIL
                      : a.pose_            ? (b.goal_ ? C::GOAL : C::SHAFT)
                      : tool == Tool::MOVE ? a.joint_
                                           : C::SHAFT;
        rig_anchor_ = a.pose_           ? b.goal_.value_or(b.head_)
                      : part == C::HEAD ? b.head_
                      : part == C::TAIL ? b.tail_
                                        : (b.head_ + b.tail_) * .5f;
        if (!a.pose_ && !extrude && input_.rig_->selected_.size() > 1) {
            glm::vec3 sum(0);
            int       n = 0;
            for (auto& item : a.bones_) {
                if (item.selected_) {
                    sum += item.tail_;
                    ++n;
                    if (!item.connected_ || !a.bones_[item.parent_].selected_) {
                        sum += item.head_;
                        ++n;
                    }
                }
            }
            if (n) {
                rig_anchor_ = sum / float(n);
            }
        }
        auto pivot = C::Project(view, a.world_, rig_anchor_);
        if (!pivot) {
            return false;
        }
        rig_hit_      = {a.active_, part, *pivot};
        rig_original_ = b;
        rig_modal_    = true;
        rig_tool_     = tool;
        rig_moved_ = rig_local_ = false;
        rig_number_.clear();
        rig_start_ = rig_last_ = rig_cursor_.value_or(*pivot + glm::vec2(64, 0));
        rig_pointer_           = rig_start_;
        rig_delta_             = {};
        rig_trackball_         = false;
        a.hover_               = {};
        bus->Publish(RigRequest{
            .op_      = RigOp::PRESS,
            .index_   = a.active_,
            .part_    = part,
            .tool_    = tool,
            .extrude_ = extrude});
        return true;
    }
    if (!rig_modal_) {
        return false;
    }
    if (ch == 13 || ch == 10 || ch == 0xff0d || ch == 0xff8d || ch == ' ' ||
        (a.pose_ && lower == 'i')) {
        rig_modal_ = false;
        bus->Publish(RigRequest{
            .op_ = RigOp::RELEASE, .index_ = int(rig_moved_), .modifier_ = int(lower == 'i')});
        return true;
    }
    if (lower >= 'x' && lower <= 'z') {
        rig_trackball_ = false;
        int axis       = int(lower - 'x');
        if (rig_hit_.axis_ != axis) {
            rig_hit_.axis_ = axis;
            rig_local_     = false;
        } else if (!rig_local_) {
            rig_local_ = true;
        } else {
            rig_hit_.axis_ = -1;
            rig_local_     = false;
        }
    } else if ((ch == 8 || ch == 0xff08 || ch == 127) && !rig_number_.empty()) {
        rig_number_.pop_back();
    } else if (ch == '-' && rig_tool_ != Tool::SCALE) {
        if (rig_number_.starts_with('-')) {
            rig_number_.erase(0, 1);
        } else {
            rig_number_.insert(0, 1, '-');
        }
    } else if (
        rig_number_.size() < 12 &&
        ((ch >= '0' && ch <= '9') ||
         ((ch == '.' || ch == ',') && rig_number_.find('.') == std::string::npos))) {
        rig_number_ += ch == ',' ? '.' : char(ch);
    } else {
        return true;
    }
    TransformRig(view, rig_last_, key.shift_, key.control_);
    return true;
}

void DashboardRenderer::TransformRig(
    const Nerion::Detail::CameraViewport& view,
    glm::vec2                             p,
    bool                                  precise,
    bool                                  snap) {
    using C    = Nerion::BoneControl;
    using Tool = C::Tool;
    auto bus   = events_.lock();
    if (!bus || !armature_) {
        return;
    }
    // Precision applies only to subsequent motion. Changing Shift mid-drag must
    // never jump back towards the press point or disturb numeric input.
    rig_delta_ += (p - rig_pointer_) * (precise ? .1f : 1.f);
    rig_pointer_     = p;
    const auto delta = rig_delta_;
    if (rig_tween_) {
        double start = rig_tween_ == int(RigTweenMode::BREAKDOWN) ? .5 : 0.;
        double value = rig_number_.empty() ? start + delta.x / 240.
                                           : std::strtod(rig_number_.c_str(), nullptr) * .01;
        if (snap && rig_number_.empty()) {
            value = std::round(value * 10.) * .1;
        }
        bus->Publish(RigRequest{RigOp::MOVE, 0, value});
        return;
    }
    const auto& world        = armature_->world_;
    const auto& bone         = rig_original_;
    const auto& hit          = rig_hit_;
    const auto  axis         = hit.axis_;
    const auto  inverse      = glm::inverse(glm::mat3(world));
    const auto  screenNormal = -Nerion::Detail::CameraAxes(view.pose_)[2];
    const auto  dir          = axis < 0     ? glm::normalize(inverse * screenNormal)
                               : rig_local_ ? bone.basis_[axis]
                                            : glm::normalize(inverse[axis]);
    const auto  center       = C::Project(view, world, rig_anchor_).value_or(hit.pivot_);
    auto        start        = rig_start_ - center;
    if (glm::length(start) < 5) {
        start = {48, 0};
    }
    auto         now     = start + delta;
    char*        end     = nullptr;
    const double number  = std::strtod(rig_number_.c_str(), &end);
    bool         numeric = end != rig_number_.c_str() && std::isfinite(number);

    RigRequest q{RigOp::MOVE, hit.index_};
    q.part_       = hit.part_;
    q.axis_       = axis;
    q.local_axis_ = rig_local_;
    if (rig_tool_ == Tool::MOVE) {
        q.delta_ = C::Travel(view, world, rig_anchor_, delta);
        if (hit.part_ == C::ARROW && hit.pixels_per_unit_ > 0) {
            q.delta_ =
                glm::dmat3(1)[axis] * double(glm::dot(delta, hit.tangent_) / hit.pixels_per_unit_);
        } else if (axis >= 0) {
            glm::mat3 basis(1);
            basis[axis] = dir;
            C anchor;
            anchor.head_      = rig_anchor_;
            const auto arrow  = anchor.Arrows(view, world, basis)[axis];
            const auto amount = numeric ? number
                                : arrow.pixels_per_unit_ > 0
                                    ? glm::dot(delta, arrow.direction_) / arrow.pixels_per_unit_
                                    : 0.;
            q.delta_          = glm::dvec3(dir) * amount;
        } else if (numeric) {
            q.delta_ = glm::dvec3(number, 0, 0);
        }
        if (snap && !numeric) {
            // Select a decimal grid close to ten screen pixels at the handle depth.
            double unit = glm::length(C::Travel(view, world, rig_anchor_, {10, 0}));
            if (unit > 0 && std::isfinite(unit)) {
                double step = std::pow(10., std::round(std::log10(unit))) * (precise ? .1 : 1.);
                if (axis < 0) {
                    q.delta_ = glm::round(q.delta_ / step) * step;
                } else {
                    auto along = hit.part_ == C::ARROW ? glm::dmat3(1)[axis] : glm::dvec3(dir);
                    q.delta_   = along * (std::round(glm::dot(q.delta_, along) / step) * step);
                }
            }
        }
        q.value_ = axis < 0                ? glm::length(q.delta_)
                   : hit.part_ == C::ARROW ? q.delta_[axis]
                                           : glm::dot(q.delta_, glm::dvec3(dir));
    } else if (rig_tool_ == Tool::ROTATE) {
        q.delta_          = dir;
        const auto angle  = std::atan2(start.y * now.x - start.x * now.y, glm::dot(start, now));
        const auto facing = glm::dot(glm::normalize(glm::mat3(world) * dir), screenNormal);
        q.value_          = numeric                ? glm::radians(number)
                            : hit.part_ == C::RING ? glm::dot(delta, hit.tangent_) / C::kRingRadius
                            : axis >= 0 && std::abs(facing) < .08f ? (delta.x - delta.y) * .012f
                            : facing < 0                           ? -angle
                                                                   : angle;
        if (rig_trackball_) {
            auto camera = Nerion::Detail::CameraAxes(view.pose_);
            auto spin   = inverse * (camera[0] * delta.y + camera[1] * delta.x);
            q.delta_    = glm::length(spin) > 1.e-6f ? glm::normalize(spin) : dir;
            q.value_    = numeric ? glm::radians(number) : glm::length(delta) / 100.;
        }
        if (snap && !numeric) {
            const double step = glm::radians(precise ? 1. : 5.);
            q.value_          = std::round(q.value_ / step) * step;
        }
    } else {
        double factor = numeric ? number : glm::length(now) / glm::length(start);
        if (hit.part_ == C::SCALE_HANDLE) {
            factor = 1. + glm::dot(delta, hit.tangent_) / hit.pixels_per_unit_;
            // A perspective projection is nonlinear along a receding bone. Solve for
            // the actual length that places its projected tip back under the cursor.
            if (axis == 1 && !view.orthographic_ && hit.pixels_per_unit_ > 32.f) {
                const auto eye   = view.pose_.eye_;
                auto       depth = [&](glm::vec3 x) {
                    return glm::dot(
                        -screenNormal,
                        glm::vec3(world * glm::vec4(x, 1)) - glm::vec3(eye.x_, eye.y_, eye.z_));
                };
                const double ratio = depth(bone.tail_) / depth(bone.head_);
                factor /= std::max(.001, ratio + (1. - ratio) * factor);
            }
        }
        if (snap && !numeric) {
            double step = precise ? .01 : .1;
            factor      = std::max(step, std::round(factor / step) * step);
        }
        q.value_ = std::clamp(factor, .001, 100.);
        if (axis < 0) {
            q.factors_ = glm::dvec3(q.value_);
        } else if (rig_local_) {
            q.factors_[axis] = q.value_;
        } else if (!armature_->pose_) {
            q.factors_[axis]   = q.value_;
            const auto segment = glm::mat3(world) * (bone.tail_ - bone.head_);
            q.delta_           = glm::dvec3(inverse[axis]) * (segment[axis] * (q.value_ - 1.));
        } else {
            // A world-axis resize contributes to each posed local axis in proportion
            // to its alignment. Pressing the same axis twice acts on one channel.
            for (int n = 0; n < 3; ++n) {
                auto unit = glm::normalize(glm::dvec3(glm::mat3(world) * bone.basis_[n]));
                unit[axis] *= q.value_;
                q.factors_[n] = glm::length(unit);
            }
        }
    }
    if (numeric || glm::length(delta) > .001f) {
        rig_moved_ = true;
    }
    bus->Publish(q);
}

bool DashboardRenderer::RigPointer(const UI::PointerEvent& event, SkSize size) {
    using C      = Nerion::BoneControl;
    using Type   = UI::PointerEvent::Type;
    using Button = UI::PointerEvent::Button;
    auto bus     = events_.lock();
    if (!armature_ || !bus || !camera_ || size.isEmpty()) {
        return false;
    }
    auto&           a = *armature_;
    const glm::vec2 p{event.x_, event.y_};
    if (event.type_ == Type::MOVE || event.type_ == Type::DOWN || event.type_ == Type::UP) {
        rig_cursor_ = p;
    }
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    if (input_.rig_->Sequence() && input_.rig_->Posing()) {
        return false;
    }
    if (rig_box_ || rig_box_ready_) {
        if (event.type_ == Type::CANCEL || event.type_ == Type::CONTEXT_MENU ||
            (event.type_ == Type::DOWN && event.button_ != Button::PRIMARY)) {
            CancelRigTransform();
        } else if (event.type_ == Type::DOWN) {
            rig_box_   = true;
            rig_add_   = event.extend_selection_;
            rig_start_ = p;
        } else if (rig_box_ && event.type_ == Type::MOVE) {
            a.box_ = std::pair{rig_start_, p};
            Invalidate(false);
        } else if (rig_box_ && event.type_ == Type::UP) {
            auto       lo = glm::min(p, rig_start_), hi = glm::max(p, rig_start_);
            RigRequest q{RigOp::SELECT_GROUP};
            q.modifier_ = rig_add_;
            for (int i = 0; i < int(a.bones_.size()); ++i) {
                auto& b = a.bones_[i];
                if (b.hidden_) {
                    continue;
                }
                auto h = C::Project(view, a.world_, b.head_),
                     t = C::Project(view, a.world_, b.tail_);
                if (!h || !t) {
                    continue;
                }
                // Segment vs rectangle, independent of orientation or view scale.
                float enter = 0, exit = 1;
                for (int k = 0; k < 2; ++k) {
                    float d = (*t)[k] - (*h)[k], v = (*h)[k];
                    if (std::abs(d) < 1e-6f) {
                        if (v < lo[k] || v > hi[k]) {
                            exit = -1;
                        }
                        continue;
                    }
                    float l = (lo[k] - v) / d, r = (hi[k] - v) / d;
                    enter = std::max(enter, std::min(l, r));
                    exit  = std::min(exit, std::max(l, r));
                }
                if (enter <= exit) {
                    q.selection_.emplace_back(i, 0);
                }
            }
            CancelRigTransform();
            if (!q.selection_.empty()) {
                bus->Publish(q);
            }
        }
        return true;
    }
    if (rig_modal_) {
        if (event.type_ == Type::MOVE) {
            rig_last_ = p;
            TransformRig(view, p, event.extend_selection_, event.control_);
        } else if (event.type_ == Type::DOWN && event.button_ == Button::PRIMARY) {
            rig_modal_ = false;
            rig_tween_ = 0;
            bus->Publish(RigRequest{RigOp::RELEASE, int(rig_moved_)});
        } else if (
            event.type_ == Type::CANCEL || event.type_ == Type::DOWN ||
            event.type_ == Type::CONTEXT_MENU) {
            CancelRigTransform();
        }
        return true;
    }
    if (event.type_ == Type::CANCEL || (rig_drag_ && event.type_ == Type::DOWN)) {
        a.cursor_.reset();
        a.hover_ = {};
        Invalidate(false);
        if (!rig_drag_) {
            return false;
        }
        rig_drag_ = false;
        bus->Publish(RigRequest{RigOp::ABORT});
        return true;
    }
    if (a.painting_ && !input_.rig_->sampling_ && !input_.rig_->picking_bone_ &&
        event.type_ == Type::MOVE) {
        a.cursor_ = p;
        Invalidate(false);
    }
    if (!rig_drag_ && (!a.painting_ || input_.rig_->picking_bone_) && event.type_ == Type::MOVE) {
        auto hit = C::Pick(a.bones_, a.active_, a.pose_, view, a.world_, p, a.tool_);
        if (hit.index_ != a.hover_.index_ || hit.part_ != a.hover_.part_ ||
            hit.axis_ != a.hover_.axis_) {
            a.hover_ = hit;
            Invalidate(false);
        }
    }
    if (event.type_ == Type::DOWN && event.button_ == Button::PRIMARY &&
        (!event.control_ || a.painting_)) {
        if (a.bones_.empty() || input_.rig_->busy_) {
            return true;
        }
        rig_start_ = rig_last_ = p;
        rig_pointer_           = p;
        rig_delta_             = {};
        rig_moved_ = rig_trackball_ = false;
        rig_hit_ = C::Pick(a.bones_, a.active_, a.pose_, view, a.world_, p, a.tool_);
        if (a.painting_ && input_.rig_->sampling_) {
            RigRequest q{RigOp::SAMPLE_WEIGHTS, 1};
            q.ray_ = C::LocalRay(view, a.world_, p);
            bus->Publish(q);
            return true;
        }
        if (input_.rig_->drawing_chain_) {
            RigRequest q{RigOp::PLACE_JOINT};
            q.ray_ = C::LocalRay(view, a.world_, p);
            bus->Publish(q);
            return true;
        }
        if (input_.rig_->pick_target_ || input_.rig_->picking_bone_) {
            if (rig_hit_.index_ >= 0) {
                bus->Publish(RigRequest{RigOp::SELECT, rig_hit_.index_});
            }
            return true;
        }
        if (a.motion_ && rig_hit_.index_ < 0) {
            float best = 8;
            int   jump = -1;
            for (auto& mark : a.motion_->path_) {
                if (!mark.key_) {
                    continue;
                }
                if (auto pos = C::Project(view, a.world_, mark.tip_)) {
                    float d = glm::distance(p, *pos);
                    if (d < best) {
                        best = d;
                        jump = mark.time_;
                    }
                }
            }
            if (jump >= 0) {
                bus->Publish(RigRequest{RigOp::SEEK, jump});
                return true;
            }
        }
        if (a.painting_ && !event.toggle_selection_ && !event.control_) {
            rig_hit_ = {};
        }
        if (!a.painting_ && rig_hit_.index_ < 0) {
            rig_box_ = true;
            rig_add_ = event.extend_selection_;
            return true;
        }
        if (!a.painting_ && event.extend_selection_ && rig_hit_.part_ <= C::TAIL) {
            RigRequest q{RigOp::SELECT_GROUP};
            q.modifier_ = 2;
            q.selection_.emplace_back(rig_hit_.index_, 0);
            bus->Publish(q);
            return true;
        }
        if (input_.rig_->design_ && rig_hit_.index_ >= 0) {
            bus->Publish(RigRequest{RigOp::SELECT, rig_hit_.index_});
            return true;
        }
        auto& b       = a.bones_[rig_hit_.index_ < 0 ? a.active_ : rig_hit_.index_];
        a.hover_      = rig_hit_;
        rig_original_ = b;
        rig_tool_     = a.pose_ ? b.Resolve(a.tool_) : C::Tool::MOVE;
        if (rig_hit_.part_ == C::SCALE_HANDLE) {
            rig_tool_ = C::Tool::SCALE;
        }
        rig_local_ = rig_hit_.part_ == C::RING || rig_hit_.part_ == C::SCALE_HANDLE;
        rig_number_.clear();
        rig_anchor_ = rig_hit_.part_ == C::POLE              ? b.pole_.value_or(b.head_)
                      : a.pose_ && b.goal_                   ? *b.goal_
                      : a.pose_ || rig_hit_.part_ == C::HEAD ? b.head_
                      : rig_hit_.part_ == C::TAIL            ? b.tail_
                                                             : (b.head_ + b.tail_) * .5f;
        rig_drag_   = true;
    }
    if (!rig_drag_) {
        return false;
    }
    if (event.type_ == Type::UP) {
        if (!a.painting_ && p != rig_last_ && glm::distance(p, rig_start_) >= 1.5f) {
            TransformRig(view, p, event.extend_selection_, event.control_);
        }
        rig_drag_ = false;
        a.hover_  = a.painting_ ? C::Hit{}
                                : C::Pick(a.bones_, a.active_, a.pose_, view, a.world_, p, a.tool_);
        Invalidate(false);
        bus->Publish(RigRequest{RigOp::RELEASE, int(rig_moved_)});
        return true;
    }
    if (event.type_ != Type::DOWN && event.type_ != Type::MOVE) {
        return true;
    }
    if (event.type_ == Type::MOVE && !rig_moved_ && glm::distance(p, rig_start_) < 1.5f) {
        return true;
    }
    if (event.type_ == Type::MOVE) {
        rig_moved_ = true;
    }
    RigRequest q{rig_moved_ ? RigOp::MOVE : RigOp::PRESS, rig_hit_.index_};
    q.part_ = rig_hit_.part_;
    q.axis_ = rig_hit_.axis_;
    if (a.painting_) {
        if (q.part_ != C::NONE && rig_moved_) {
            return true;
        }
        q.radius_   = glm::length(C::Travel(view, a.world_, rig_anchor_, {a.radius_, 0}));
        q.pressure_ = std::isfinite(event.pressure_) && event.pressure_ > 0 ? event.pressure_ : 1;
        q.modifier_ = event.extend_selection_                       ? 1
                      : (event.toggle_selection_ || event.control_) ? 2
                                                                    : 0;
        // Interpolate along the screen path so fast motion does not leave holes.
        const float spacing = std::max(1.5f, a.radius_ * .2f);
        const float span    = glm::distance(p, rig_last_);
        if (rig_moved_ && span < spacing * .27f) {
            return true;
        }
        const int steps = std::clamp(int(std::ceil(span / spacing)), 1, 32);
        for (int i = 1; i < steps; ++i) {
            q.ray_ = C::LocalRay(view, a.world_, glm::mix(rig_last_, p, float(i) / steps));
            bus->Publish(q);
        }
        q.ray_ = C::LocalRay(view, a.world_, p);
    } else if (rig_moved_) {
        TransformRig(view, p, event.extend_selection_, event.control_);
        rig_last_ = p;
        return true;
    } else {
        q.tool_       = rig_tool_;
        q.local_axis_ = rig_local_;
    }
    rig_last_ = p;
    bus->Publish(q);
    return true;
}
}
