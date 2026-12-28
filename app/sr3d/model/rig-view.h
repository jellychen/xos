/**
 * @file rig-view.h
 * @brief Immutable inspector and viewport data shared with the window thread.
 */
#ifndef APP_SR3D_MODEL_RIG_VIEW_H
#define APP_SR3D_MODEL_RIG_VIEW_H
#include "components/nerion/renderable/bone-control.h"
#include "components/nerion/renderable/motion-guide.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace XOS::Sr3d::Detail {
enum class RigStage {
    STRUCTURE,
    WEIGHTS,
    POSE,
    ANIMATION
};
enum class RigOp {
    OPEN,
    CANCEL,
    APPLY,
    SELECT,
    FIELD,
    PRESS,
    MOVE,
    RELEASE,
    ABORT,
    STRUCTURE,
    WEIGHTS,
    POSE,
    ANIMATION,
    BIND,
    UNBIND,
    CHILD,
    ROOT,
    MIRROR,
    REMOVE,
    RENAME,
    UNDO,
    REDO,
    DUAL,
    LOCK,
    REFRESH,
    DIAGNOSTIC,
    DRAW,
    ADD,
    SUBTRACT,
    SMOOTH,
    AXIS_X,
    AXIS_Y,
    AXIS_Z,
    RESET,
    IK,
    LINEAR,
    STEP,
    EASE,
    SEEK,
    PREVIOUS,
    NEXT,
    INSERT,
    KEY_ALL,
    ERASE,
    SHIFT_KEY,
    AUTO_KEY,
    PLAY,
    TICK,
    LOOP,
    STICK,
    AXES,
    NEW_CLIP,
    COPY_CLIP,
    SELECT_CLIP,
    RENAME_CLIP,
    REMOVE_CLIP,
    REVERSE,
    TRACK_SEEK,
    TRACK_MOVE,
    TRACK_DUPLICATE,
    TRACK_ERASE,
    TRACK_EASING,
    PREVIEW_RANGE,
    CLEAR_RANGE,
    TRANSLATE,
    ROTATE,
    SCALE,
    CLEAR_LOCATION,
    CLEAR_ROTATION,
    CLEAR_SCALE,
    SELECT_GROUP,
    SELECT_ALL,
    SELECT_PARENT,
    SELECT_CHILD,
    SELECT_CHAIN,
    CONNECT,
    OFFSET,
    CLEAR_PARENT,
    DISCONNECT,
    PARENT_MENU,
    COPY_POSE,
    PASTE_POSE,
    FLIP_POSE,
    CURVES,
    EDIT_CURVE,
    TRACK_SCALE,
    DUPLICATE_BONES,
    SEQUENCE,
    APPEND_STRIP,
    EDIT_STRIP,
    MUTE_STRIP,
    REMOVE_STRIP,
    PICK_STRIP,
    COPY_STRIP,
    MOTION_PATH,
    GHOSTS,
    HIDE_RIG,
    BREAKDOWN,
    PUSH,
    RELAX,
    NEIGHBOR,
    COPY_KEYS,
    PASTE_KEYS,
    STRIP_REVERSE,
    STRIP_ADD,
    STRIP_AUTO,
    STRIP_SOLO,
    WIDGETS,
    ISOLATE,
    MIRROR_EDIT,
    KEY_CHANGES,
    RECOVER_POSE,
    OPEN_SOURCE,
    RETURN_SEQUENCE,
    KEEP_EDITING,
    DISCARD,
    PIN_IK,
    RANGE_IN,
    RANGE_OUT,
    DESIGN,
    CONTROL,
    SWITCH_IK,
    PICK_TARGET,
    AIM,
    FOLLOW_ROTATION,
    HOLD,
    UNLINK,
    RESET_CONTROL,
    KEY_FOLLOW,
    DRAW_CHAIN,
    PLACE_JOINT,
    BIPED,
    PICK_WEIGHT_BONE,
    FLEX,
    FLEX_AXIS,
    FLEX_RESET,
    LOCAL_BIND,
    MIRROR_WEIGHTS,
    SAMPLE_WEIGHTS,
    PAINT_NEXT,
    PAINT_PREVIOUS,
    PAINT_ALL
};

enum class RigTweenMode {
    NONE,
    BREAKDOWN,
    PUSH,
    RELAX,
    NEIGHBOR
};

struct RigRequest {
    RigOp                                    op_    = RigOp::OPEN;
    int                                      index_ = 0;
    double                                   value_ = 0;
    Nerion::BoneControl::Part                part_  = Nerion::BoneControl::NONE;
    glm::dvec3                               delta_{0};
    Nerion::BoneControl::Ray                 ray_{};
    double                                   radius_ = 0, pressure_ = 1;
    int                                      modifier_ = 0;
    int                                      axis_     = -1;
    std::string                              name_;
    std::vector<std::pair<int, int>>         selection_;
    std::optional<Nerion::BoneControl::Tool> tool_;
    glm::dvec3                               factors_{1};
    bool                                     local_axis_ = false;
    bool                                     extrude_    = false;
    double                                   scale_      = 1;
    int                                      pivot_      = 0;
    RigTweenMode                             tween_      = RigTweenMode::NONE;
};

using RigLanes = std::vector<std::vector<int>>;

struct RigStrip {
    int  source_ = 0, start_ = 0, length_ = 1;
    bool muted_ = false, solo_ = false;
    bool reverse_ = false, additive_ = false, auto_blend_ = true;
    int  influence_ = 100, repeat_ = 1, fade_in_ = 0, fade_out_ = 0;

    int End() const {
        return start_ + length_;
    }

    double Phase(double at) const {
        double x = std::clamp((at - start_) / length_, 0., 1.) * repeat_;
        double u = x >= repeat_ ? 1. : x - std::floor(x);
        return reverse_ ? 1. - u : u;
    }

    double Weight(double at, int prior) const {
        double fac = 1.;
        if (auto_blend_ && !additive_ && prior > start_) {
            fac = (at - start_) / (prior - start_);
            if (prior > End()) {
                fac = 2. * std::min(at - start_, End() - at) / length_;
            }
        } else if (!auto_blend_) {
            if (fade_in_ > 0) {
                fac = std::min(fac, (at - start_) / fade_in_);
            }
            if (fade_out_ > 0) {
                fac = std::min(fac, (End() - at) / fade_out_);
            }
        }
        fac = std::clamp(fac, 0., 1.);
        return influence_ * .01 * fac * fac * (3. - 2. * fac);
    }
};

struct RigKnot {
    int        frame_ = 0, mode_ = 0;
    double     value_ = 0;
    glm::dvec2 in_{1. / 3., 0}, out_{1. / 3., 0};
    bool       bezier_ = false;
};

using RigGraph = std::array<std::vector<RigKnot>, 9>;

struct RigSource {
    int parent_ = -1, strip_ = 0, time_ = 0;
    int lo_ = 0, hi_ = -1;
};

struct RigView {
    int                                                    paint_part_ = -1;
    std::vector<int>                                       members_;
    std::vector<std::shared_ptr<const struct MeshVersion>> applied_;
    bool                      drawing_chain_ = false, picking_bone_ = false;
    std::optional<glm::dvec3> first_joint_;
    std::vector<int>          selected_{0};
    bool                      follow_key_ = false;
    // Entries mark changes of drive mode, in ascending frame order on the active IK lane.
    std::vector<std::pair<int, bool>> drive_;
    bool                              design_ = false, pick_target_ = false, ik_enabled_ = false;
    int target_ = -1, follow_ = -1, follow_strength_ = 100, hidden_groups_ = 0;
    Nerion::BoneControl::Style control_{};
    bool             widgets_ = true, isolate_ = false, mirror_edit_ = false, confirm_exit_ = false;
    std::vector<int> modified_;
    int              recover_ = -1, issue_frame_ = -1;
    RigSource        source_;

    bool Focused() const {
        return isolate_ && Posing() && !Sequence();
    }

    std::shared_ptr<const Nerion::MotionGuide> motion_;
    RigTweenMode                               tween_ = RigTweenMode::NONE;
    bool                                       path_ = false, ghosts_ = false, hidden_ = false;
    int                                        prev_pose_ = -1, next_pose_ = -1, solo_ = -1;
    int                                        strip_ = 0;
    std::vector<RigStrip>                      strips_;
    std::vector<bool>                          sequences_;

    bool Sequence() const {
        return !strips_.empty();
    }

    bool                                                    keys_copied_ = false;
    std::shared_ptr<const std::vector<std::pair<int, int>>> pasted_;
    bool                                                    original_bone_ = false;
    int  ik_max_ = 1, ik_length_ = 2, ik_influence_ = 100;
    bool editing_rest_ = false, clipboard_ = false, graph_ = false, parent_menu_ = false;
    std::shared_ptr<const RigGraph> curves_;

    [[nodiscard]] bool Bound() const {
        return bound_ || editing_rest_;
    }

    using Tool = Nerion::BoneControl::Tool;

    bool                                            reconnected_ = false;
    Tool                                            tool_        = Tool::MOVE;
    Nerion::BoneControl::Part                       joint_       = Nerion::BoneControl::SHAFT;
    double                                          length_      = 0;
    std::optional<Tool>                             transform_;
    int                                             constraint_    = -1;
    bool                                            local_axis_    = false;
    double                                          amount_        = 0;
    int                                             preview_start_ = 0, preview_end_ = -1;
    std::shared_ptr<const std::vector<std::string>> clips_;
    std::shared_ptr<const RigLanes>                 tracks_;
    int                                             clip_    = 0;
    bool                                            reverse_ = false;
    std::shared_ptr<const struct MeshVersion>       preview_;
    std::vector<Nerion::BoneControl>                bones_;
    std::vector<std::string>                        names_;
    std::vector<int>                                keys_;
    std::vector<int>                                unused_;
    std::array<double, 15>                          channels_{};
    RigStage                                        stage_  = RigStage::STRUCTURE;
    int                                             active_ = 0, axis_ = 0, interpolation_ = 0;
    bool                                            stick_ = false, axes_ = false;
    bool                                            symmetry_ = false, sampling_ = false;
    int                                             bend_ = 0, bend_bone_ = -1, bend_axis_ = 0;
    int                                             sample_vertex_ = -1;
    std::vector<std::pair<int, double>>             influences_;
    bool   bound_ = false, dual_ = false, locked_ = false, diagnostic_ = false;
    bool   undo_ = false, redo_ = false, leaf_ = false, busy_ = false;
    int    brush_ = 0, radius_ = 48, strength_ = 45, weight_ = 100;
    int    frame_ = 0, end_ = 120, fps_ = 24;
    bool   playing_ = false, loop_ = true, auto_key_ = false;
    size_t vertices_ = 0, influenced_ = 0, unweighted_ = 0, invalid_ = 0, excess_ = 0, maximum_ = 0;
    std::string status_;
    int         rigid_shells_ = 0, issue_part_ = -1;

    [[nodiscard]] bool Painting() const {
        return stage_ == RigStage::WEIGHTS;
    }

    [[nodiscard]] bool Posing() const {
        return stage_ >= RigStage::POSE;
    }

    [[nodiscard]] bool HasIK() const {
        return active_ >= 0 && active_ < int(bones_.size()) && bones_[active_].goal_.has_value();
    }

    [[nodiscard]] bool Connected() const {
        return unsigned(active_) < bones_.size() && bones_[active_].connected_;
    }

    [[nodiscard]] Tool ActiveTool() const {
        return Posing() && unsigned(active_) < bones_.size() ? bones_[active_].Resolve(tool_)
                                                             : Tool::MOVE;
    }
};
}
#endif
