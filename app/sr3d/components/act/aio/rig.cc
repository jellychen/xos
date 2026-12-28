/**
 * @file rig.cc
 * @brief Own one isolated skeletal workspace, serializing all mesh and clip work off the UI.
 */
#include "c.h"
#include "app/sr3d/model/rig-member.h"
#include "app/sr3d/event/frame-view.h"
#include "common/thread/post-task-and-reply.h"
#include "components/ui/view/controller/basic/text-field.h"
#include <algorithm>
#include <chrono>

namespace XOS::Sr3d::Detail {
namespace {
using Op           = RigOp;
using SnapshotView = std::shared_ptr<const RigView>;
}

bool AioController::RigShortcut(const UI::KeyEvent& key) {
    if (!key.pressed_ || host_->QueryTextInputState(UI::TextInputQuery::SUMMARY).enabled_) {
        return false;
    }
    const auto& v  = *model_.Get().rig_;
    auto        ch = key.symbol_;
    if ((v.drawing_chain_ || v.picking_bone_ || v.sampling_) &&
        (ch == 27 || ch == 0xff1b || ch == 13 || ch == 0xff0d)) {
        SubmitRig(
            {v.drawing_chain_ ? Op::DRAW_CHAIN
             : v.sampling_    ? Op::SAMPLE_WEIGHTS
                              : Op::PICK_WEIGHT_BONE});
        return true;
    }
    if (v.Painting() && !key.alt_ && !key.control_ && !key.super_) {
        if (ch == 'i' || ch == 'I') {
            SubmitRig({Op::SAMPLE_WEIGHTS});
            return true;
        }
        const bool smaller = ch == '[' || ch == '{';
        if (smaller || ch == ']' || ch == '}') {
            const int value = key.shift_ ? v.strength_ : v.radius_;
            const int step  = key.shift_ ? 5 : std::max(1, (value + 5) / 10);
            SubmitRig(
                {Op::FIELD,
                 key.shift_ ? 13 : 12,
                 double(std::clamp(
                     value + (smaller ? -step : step),
                     key.shift_ ? 1 : 3,
                     key.shift_ ? 100 : 320))});
            return true;
        }
    }
    if (v.pick_target_ && (ch == 27 || ch == 0xff1b)) {
        SubmitRig({Op::PICK_TARGET});
        return true;
    }
    if (v.Posing() && !v.Sequence() && !v.transform_ && !key.alt_ && !key.control_ && !key.super_ &&
        key.shift_ && (ch == 'k' || ch == 'K')) {
        SubmitRig({Op::SWITCH_IK});
        return true;
    }
    if (v.Posing() && !v.transform_ && view_->Transport().RigShortcut(key)) {
        return true;
    }
    if (view_->RigKey(key)) {
        return true;
    }
    if (v.Posing() && key.alt_ && key.shift_ && (ch == 'z' || ch == 'Z')) {
        SubmitRig({Op::HIDE_RIG});
        return true;
    }
    if ((key.control_ || key.super_) && (ch == 'z' || ch == 'Z' || ch == 'y' || ch == 'Y')) {
        SubmitRig({key.shift_ || ch == 'y' || ch == 'Y' ? Op::REDO : Op::UNDO});
        return true;
    }
    if ((ch == 27 || ch == 0xff1b) && v.playing_) {
        SubmitRig({Op::PLAY, -1});
        return true;
    }
    if (!v.bound_ && !key.alt_ && !key.super_ && !key.control_ && (ch == 'm' || ch == 'M')) {
        SubmitRig({Op::MIRROR_EDIT});
        return true;
    }
    if (v.Posing() && !v.Sequence() && !key.alt_ && !key.super_ && !key.control_) {
        if (ch == '/') {
            SubmitRig({Op::ISOLATE});
            return true;
        }
        if (ch == 'm' || ch == 'M') {
            SubmitRig({Op::MIRROR_EDIT});
            return true;
        }
        if (ch == 8 && v.source_.parent_ >= 0 && key.shift_) {
            SubmitRig({Op::RETURN_SEQUENCE});
            return true;
        }
    }
    auto letter = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
    if (!v.Painting()) {
        if ((ch == 9 || ch == 0xff09) && v.Bound()) {
            SubmitRig({v.Posing() ? Op::STRUCTURE : Op::ANIMATION});
            return true;
        }
        if (v.Posing() && (key.super_ || key.control_) && (letter == 'c' || letter == 'v')) {
            SubmitRig(
                {letter == 'c' ? Op::COPY_POSE
                 : key.shift_  ? Op::FLIP_POSE
                               : Op::PASTE_POSE});
            return true;
        }
        if (!v.Posing() && letter == 'p' && (key.control_ || key.super_ || key.alt_)) {
            SubmitRig({key.alt_ ? Op::CLEAR_PARENT : Op::PARENT_MENU});
            return true;
        }
        if (v.parent_menu_ && (ch == '1' || ch == '2' || ch == 27 || ch == 0xff1b)) {
            SubmitRig({ch == '1' ? Op::CONNECT : ch == '2' ? Op::OFFSET : Op::PARENT_MENU});
            return true;
        }
        if (!key.alt_ && !key.super_ && !key.control_) {
            if (letter == 'a' || letter == 'l' || ch == '[' || ch == ']') {
                RigRequest q{
                    letter == 'a'   ? Op::SELECT_ALL
                    : letter == 'l' ? Op::SELECT_CHAIN
                    : ch == '['     ? Op::SELECT_PARENT
                                    : Op::SELECT_CHILD};
                q.modifier_ = key.shift_;
                SubmitRig(q);
                return true;
            }
            if (!v.Posing() && key.shift_ && letter == 'd') {
                SubmitRig({Op::DUPLICATE_BONES});
                return true;
            }
            if (!v.Posing() && (letter == 'x' || ch == 127 || ch == 8 || ch == 0xffff)) {
                SubmitRig({Op::REMOVE});
                return true;
            }
        }
    }
    if (key.alt_ && !key.super_ && !key.control_ && v.Posing()) {
        if (ch == 'g' || ch == 'G') {
            SubmitRig({Op::CLEAR_LOCATION});
        } else if (ch == 'r' || ch == 'R') {
            SubmitRig({Op::CLEAR_ROTATION});
        } else if (ch == 's' || ch == 'S') {
            SubmitRig({Op::CLEAR_SCALE});
        } else {
            return false;
        }
        return true;
    }
    if (key.super_ || key.control_ || key.alt_) {
        return false;
    }
    if (ch == 27 || ch == 0xff1b) {
        // Escape cancels the current gesture. Only the explicit exit buttons discard the draft.
        SubmitRig({Op::ABORT});
        return true;
    }
    if (ch == 'f' || ch == 'F' || ch == 0xff50 || ch == 0xf729) {
        view_->Publisher()(Command::VIEW_FRAME, key.shift_ || ch == 0xff50 || ch == 0xf729);
        return true;
    }
    if (!v.Posing()) {
        return false;
    }
    if (ch == ' ') {
        SubmitRig({key.shift_ ? Op::REVERSE : Op::PLAY});
    } else if (ch == 'i' || ch == 'I') {
        SubmitRig({key.shift_ ? Op::KEY_ALL : Op::INSERT});
    } else if (ch == 0xff52 || ch == 0xf700 || ch == 0xff54 || ch == 0xf701) {
        SubmitRig({ch == 0xff52 || ch == 0xf700 ? Op::NEXT : Op::PREVIOUS});
    } else if (ch == 0xff51 || ch == 0xf702) {
        SubmitRig({key.shift_ ? Op::PREVIOUS : Op::SEEK, v.frame_ - 1});
    } else if (ch == 0xff53 || ch == 0xf703) {
        SubmitRig({key.shift_ ? Op::NEXT : Op::SEEK, v.frame_ + 1});
    } else if (ch == 127 || ch == 8 || ch == 0xffff) {
        SubmitRig({Op::ERASE});
    } else if (ch == 'x' || ch == 'X') {
        SubmitRig({Op::AXIS_X});
    } else if (ch == 'y' || ch == 'Y') {
        SubmitRig({Op::AXIS_Y});
    } else if (ch == 'z' || ch == 'Z') {
        SubmitRig({Op::AXIS_Z});
    } else {
        return false;
    }
    return true;
}

void AioController::RigAction(Command command, int value) {
    auto state = model_.Get();
    if (command == Command::RIG_OPEN) {
        if (!state.CanShadeSelection() || state.importing_ || state.HasSurface() ||
            state.RepairActive() || state.HasSculptLevels() || state.LampSelected() ||
            adding_text_) {
            return;
        }
        if (text_request_) {
            after_text_ = Command::RIG_OPEN;
            return;
        }
        view_->Transport().Stop();
        auto fail = [&] {
            state.file_status_ = "@rigGroupError";
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
        };
        auto memberOf = [&](int i) -> std::optional<RigMember> {
            const auto& version = state.objects_[i].version_;
            return version && version->rig_ ? RigMembership(*version->rig_) : std::nullopt;
        };
        auto             member = memberOf(state.active_);
        std::vector<int> indices{state.active_};
        if (member) {
            indices.assign(member->count_, -1);
            for (int i = 0; i < int(state.objects_.size()); ++i) {
                auto m = memberOf(i);
                if (!m || m->group_ != member->group_) {
                    continue;
                }
                if (m->count_ != indices.size() || indices[m->ordinal_] != -1) {
                    return fail();
                }
                indices[m->ordinal_] = i;
            }
            for (int i : state.selected_objects_) {
                if (std::ranges::find(indices, i) == indices.end()) {
                    return fail();
                }
            }
        } else {
            for (int i : state.selected_objects_) {
                if (i != state.active_) {
                    indices.push_back(i);
                }
            }
        }
        for (int i : indices) {
            if (!state.Movable(i)) {
                return fail();
            }
            const auto& row  = state.objects_[i];
            const auto& mesh = row.version_;
            if (row.reference_ || (mesh && (mesh->surface_ || mesh->levels_ ||
                                            (indices.size() > 1 && !member && mesh->rig_)))) {
                return fail();
            }
        }
        auto project = Snapshot(indices.size() == 1);
        if (project.empty()) {
            return fail();
        }
        rig_active_    = state.active_;
        rig_selection_ = state.selected_objects_;
        if (indices.size() > 1) {
            std::vector<RigPart> parts;
            for (auto i : indices) {
                auto& p = project[i];
                parts.push_back(
                    {i,
                     p.cage_,
                     p.world_,
                     p.version_ ? p.version_->smooth_ : true,
                     p.version_ ? p.version_->rig_ : nullptr});
            }
            rig_source_             = parts.front().cage_;
            state.active_           = indices.front();
            state.selected_objects_ = ObjectIds(std::move(indices));
            rig_editor_             = std::make_shared<RigEditor>(std::move(parts));
        } else {
            auto& part  = project.front();
            rig_source_ = part.cage_;
            rig_editor_ = std::make_shared<RigEditor>(
                rig_source_,
                part.version_ ? part.version_->smooth_ : true,
                part.version_ ? part.version_->rig_ : nullptr);
        }
        rig_lifetime_ = std::make_shared<int>(0);
        auto v        = std::make_shared<RigView>();
        v->busy_      = true;
        state.rig_    = v;
        state.menu_   = Menu::NONE;
        state.ClearReview();
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        SubmitRig({Op::OPEN});
        return;
    }
    if (!state.rig_) {
        return;
    }
    RigRequest q;
    switch (command) {
    case Command::RIG_ACTION:
        q.op_ = Op(value);
        if ((q.op_ == Op::CANCEL && !state.rig_->undo_ && !rig_pending_ && rig_requests_.empty()) ||
            (q.op_ == Op::DISCARD && state.rig_->confirm_exit_)) {
            ExitRig();
            return;
        }
        if (q.op_ >= Op::BREAKDOWN && q.op_ <= Op::NEIGHBOR) {
            UI::KeyEvent k{};
            k.pressed_ = true;
            k.symbol_  = 'e';
            k.shift_   = q.op_ == Op::BREAKDOWN || q.op_ == Op::NEIGHBOR;
            k.control_ = q.op_ == Op::PUSH;
            k.alt_     = q.op_ == Op::RELAX || q.op_ == Op::NEIGHBOR;
            view_->RigKey(k);
            return;
        }
        if (view_->Transport().RigSelection(q.op_)) {
            return;
        }
        if (q.op_ == Op::RENAME || q.op_ == Op::RENAME_CLIP) {
            auto field = std::dynamic_pointer_cast<UI::TextField>(
                view_->FindViewById(q.op_ == Op::RENAME_CLIP ? "rig-clip-name" : "rig-name"));
            if (!field) {
                return;
            }
            q.name_ = field->GetText();
        }
        break;
    case Command::RIG_CLIP:
        q = value < 0 ? RigRequest{Op::APPEND_STRIP, -1 - value}
                      : RigRequest{Op::SELECT_CLIP, value};
        break;
    case Command::RIG_SELECT:
        if (value >= 0) {
            q = {Op::SELECT, value};
        } else {
            q.op_       = Op::SELECT_GROUP;
            q.modifier_ = 2;
            q.selection_.emplace_back(-1 - value, 0);
        }
        break;
    case Command::RIG_CONTROL:
        q = value >= 5000 && value <= 5270
                ? RigRequest{Op::FLEX, 0, double(value - 5135)}
                : RigRequest{Op::CONTROL, value / 1000, double(value % 1000)};
        break;
    case Command::RIG_FIELD: q = {Op::FIELD, value & 31, double(value >> 5) * .001}; break;
    case Command::RIG_FRAME:
        q = {Op::SEEK, value < 0 ? -value - 1 : value, value < 0 ? -1. : 0.};
        break;
    case Command::RIG_MOVE_KEY: q = {Op::SHIFT_KEY, value / 10001, double(value % 10001)}; break;
    default:                    return;
    }
    SubmitRig(std::move(q));
}

void AioController::ExitRig(SnapshotView applied) {
    rig_tick_.Cancel();
    rig_lifetime_.reset();
    rig_editor_.reset();
    rig_source_.reset();
    rig_requests_.clear();
    rig_pending_     = false;
    auto      before = model_.Get();
    const int root   = before.active_;
    before.rig_.reset();
    if (rig_active_ >= 0) {
        before.active_           = rig_active_;
        before.selected_objects_ = std::move(rig_selection_);
        rig_active_              = -1;
    }
    auto next = before;
    if (applied) {
        auto replace = [&](int index, const std::shared_ptr<const MeshVersion>& mesh) {
            auto& row = next.objects_[index];
            next.vertices_ -= row.vertices_;
            next.triangles_ -= row.triangles_;
            row.kind_ = -1;
            row.generator_.reset();
            row.version_   = mesh;
            row.vertices_  = mesh->cage_->points_.size();
            row.triangles_ = mesh->cage_->corners_.size() - 2 * (mesh->cage_->offsets_.size() - 1);
            next.vertices_ += row.vertices_;
            next.triangles_ += row.triangles_;
        };
        if (applied->applied_.empty()) {
            replace(root, applied->preview_);
        } else {
            for (size_t i = 0; i < applied->applied_.size(); ++i) {
                replace(applied->members_[i], applied->applied_[i]);
            }
        }
        next.ClearReview();
    }
    model_.Restore(std::move(next));
    if (applied) {
        Remember(std::move(before));
    }
    view_->Update(model_.Get());
}

void AioController::SubmitRig(RigRequest q) {
    auto v = model_.Get().rig_;
    if (!rig_editor_ || !v || (v->busy_ && q.op_ != Op::OPEN)) {
        return;
    }
    if ((q.op_ < Op::PRESS || q.op_ > Op::ABORT) && q.op_ != Op::TICK) {
        view_->CancelRigTransform();
    }
    rig_tick_.Cancel();
    if (!rig_requests_.empty() && rig_requests_.back().op_ == q.op_ &&
        (q.op_ == Op::SEEK || (q.op_ == Op::MOVE && !v->Painting()))) {
        rig_requests_.back() = std::move(q);
    } else {
        rig_requests_.push_back(std::move(q));
    }
    PumpRig();
}

void AioController::PumpRig() {
    if (rig_pending_ || !rig_editor_ || rig_requests_.empty()) {
        return;
    }
    auto q = std::move(rig_requests_.front());
    rig_requests_.pop_front();
    const auto              op = q.op_;
    std::vector<RigRequest> samples;
    if (op == Op::MOVE && model_.Get().rig_->Painting()) {
        samples.push_back(q);
        while (samples.size() < 32 && !rig_requests_.empty() &&
               rig_requests_.front().op_ == Op::MOVE) {
            samples.push_back(std::move(rig_requests_.front()));
            rig_requests_.pop_front();
        }
    }
    if (op == Op::BIND || op == Op::APPLY || op == Op::LOCAL_BIND || op == Op::MIRROR_WEIGHTS ||
        op == Op::REFRESH) {
        auto state = model_.Get();
        auto v     = std::make_shared<RigView>(*state.rig_);
        v->busy_   = true;
        state.rig_ = v;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
    }
    if (!text_worker_) {
        text_worker_ = std::make_unique<Common::TaskRunner>(1, 8);
    }
    auto weak   = std::weak_ptr<int>(rig_lifetime_);
    using Clock = Common::Deadline::Clock;
    auto start  = Clock::now();
    // A tick carries its intended presentation time. Late frames skip ahead on the same
    // timebase so slower deformation does not steadily stretch a preview.
    if (op == Op::TICK && q.value_ > 0) {
        auto epoch = Clock::time_point(
            std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(q.value_)));
        auto step = std::chrono::microseconds(1000000 / model_.Get().rig_->fps_);
        auto lag  = start - epoch;
        if (lag >= Clock::duration::zero() && lag < std::chrono::seconds(2)) {
            q.index_ = 1 + int(lag / step);
            start    = epoch + step * (q.index_ - 1);
        }
    }
    bool scrub   = op == Op::SEEK && q.value_ < 0;
    rig_pending_ = true;
    auto job     = Common::PostTaskAndReplyWithResult<SnapshotView, SnapshotView>(
        *text_worker_,
        app_->GetTaskRunner(),
        Common::OnceCallback<SnapshotView()>(
            [editor = rig_editor_, weak, q = std::move(q), samples = std::move(samples)]()
                -> SnapshotView {
                if (weak.expired()) {
                    return {};
                }
                try {
                    return samples.empty() ? editor->Run(q) : editor->Paint(samples);
                } catch (const std::exception&) {
                    return {};
                }
            }),
        Common::OnceCallback<void(SnapshotView)>([this, weak, start, op, scrub](
                                                     SnapshotView result) {
            if (weak.expired()) {
                return;
            }
            rig_pending_ = false;
            if (!result || (op == Op::OPEN && !result->preview_)) {
                ExitRig();
                auto state = model_.Get();
                state.file_status_ =
                    result && !result->status_.empty() ? result->status_ : "@rigInvalid";
                model_.Restore(std::move(state));
                view_->Update(model_.Get());
                return;
            }
            if (op == Op::APPLY && result->preview_ && result->preview_->rig_ &&
                result->status_.empty()) {
                ExitRig(result);
                return;
            }
            auto state = model_.Get();
            state.rig_ = result;
            model_.Restore(std::move(state));
            bool live = scrub || op == Op::PRESS || op == Op::MOVE ||
                        (op == Op::TICK && result->playing_) ||
                        (op == Op::SEEK && !rig_requests_.empty());
            view_->Update(model_.Get(), live);
            if (op == Op::OPEN) {
                if (auto bus = events_.lock()) {
                    bus->Publish(FrameView{true});
                }
            }
            if (!rig_requests_.empty()) {
                PumpRig();
                return;
            }
            if (result->playing_) {
                auto due  = start + std::chrono::microseconds(1000000 / result->fps_);
                rig_tick_ = app_->GetTaskRunner().TryPostCancelableAt(
                    Common::TaskQueue::Task([this, weak, due] {
                        if (!weak.expired()) {
                            SubmitRig(
                                {Op::TICK,
                                 0,
                                 std::chrono::duration<double>(due.time_since_epoch()).count()});
                        }
                    }),
                    due);
            }
        }));
    if (!job) {
        ExitRig();
    }
}
}
