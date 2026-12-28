/**
 * @file rig-tests.cc
 * @brief Exercise editor transactions, project round trips and native guide compositing.
 */
#include "app/sr3d/model/rig-editor.h"
#include "app/sr3d/model/rig-member.h"
#include "app/sr3d/model/project-part.h"
#include "app/sr3d/model/topology.h"
#include "components/nerion/isolated.h"
#include "components/nerion/renderable/armature-guide.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/geometry.h"
#include "components/nerion/scene/scene.h"
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
using namespace XOS::Sr3d::Detail;
namespace N = XOS::Nerion;
using Op    = RigOp;
using C     = N::BoneControl;
using Tool  = C::Tool;

void Require(bool ok, const char* why) {
    if (!ok) {
        throw std::runtime_error(why);
    }
}

void Rig() {
    auto box  = MakePrimitive(DefaultPrimitive(0, 160));
    auto cage = std::make_shared<Cage>();
    for (auto& v : box.geometry_->Vertices()) {
        auto p = v.position_;
        cage->points_.emplace_back(p.x_, p.y_, 2 * p.z_);
    }
    ReadPolygons(*cage, *box.source_);
    auto initial = cage->points_;
    {
        RigEditor edit(cage, true);
        auto      step = [&](Op op, int index = 0, double value = 0) {
            auto v = edit.Run({op, index, value});
            Require(v->status_.empty(), v->status_.c_str());
            return v;
        };
        step(Op::OPEN);
        step(Op::SELECT, 1);
        step(Op::FIELD, 3, 36.);
        step(Op::SELECT, 2);
        step(Op::FIELD, 3, 68.);
        step(Op::SELECT, 1);
        auto pair = step(Op::MIRROR);
        Require(
            pair->bones_.size() == 5 && pair->bones_[3].parent_ == 0 &&
                pair->bones_[4].parent_ == 3 && pair->bones_[4].connected_ &&
                pair->names_[1].ends_with(".L") && pair->names_[3].ends_with(".R") &&
                pair->symmetry_,
            "Mirror whole subtree and pair names");
        Require(step(Op::UNDO)->bones_.size() == 3, "Mirror is one edit");
        step(Op::REDO);
        step(Op::SELECT, 1);
        auto moved = step(Op::FIELD, 3, 42.);
        Require(
            moved->bones_[3].tail_.x == -42 && moved->bones_[4].head_.x == -42,
            "Live mirror shared tip");
        Require(step(Op::MIRROR)->bones_.size() == 5, "Repeated mirror reuses existing partners");
        step(Op::SELECT, 1);
        (void)edit.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = C::TAIL, .tool_ = Tool::MOVE});
        (void)edit.Run({
            .op_ = Op::MOVE, .delta_ = {3, 1, 0}
        });
        moved = step(Op::RELEASE, 1);
        Require(moved->bones_[1].tail_.x == 45 && moved->bones_[4].head_.x == -45, "Mirror drag");
        step(Op::MIRROR_EDIT);
        Require(step(Op::FIELD, 3, 48)->bones_[3].tail_.x == -45, "Disable live symmetry");
    }
    {
        RigEditor paint(cage, true);
        auto      step = [&](Op op, int index = 0, double value = 0) {
            auto v = paint.Run({op, index, value});
            Require(v->status_.empty(), v->status_.c_str());
            return v;
        };
        step(Op::OPEN);
        step(Op::BIND);
        auto base = step(Op::SELECT, 1);
        auto bent = step(Op::FLEX, 0, 15.);
        Require(
            bent->bend_ == 15 && bent->bones_[1].tail_ != base->bones_[1].tail_,
            "Inspect posed weights");
        auto held = step(Op::SELECT, 0);
        Require(
            held->bend_bone_ == 1 && held->bones_[1].tail_ == bent->bones_[1].tail_,
            "Hold test while changing group");
        step(Op::SELECT, 1);
        Require(step(Op::SAMPLE_WEIGHTS)->sampling_, "Arm sampler");
        RigRequest dab{Op::SAMPLE_WEIGHTS, 1};
        dab.ray_ = {
            {40, 40, 400},
            { 0,  0,  -1}
        };
        dab.radius_ = 300;
        auto info   = paint.Run(dab);
        Require(
            !info->sampling_ && info->sample_vertex_ >= 0 && !info->influences_.empty(),
            "Pick posed weights");
        dab.op_ = Op::PRESS;
        (void)paint.Run(dab);
        auto abort = step(Op::ABORT);
        Require(abort->influences_ == info->influences_, "No change on aborted stroke");
        (void)paint.Run(dab);
        auto painted = step(Op::RELEASE);
        Require(
            painted->influences_ != info->influences_ && painted->bend_ == 15,
            "Paint on held test bend");
        Require(
            step(Op::UNDO)->influences_ == info->influences_,
            "Undo stroke independently of preview");
        Require(step(Op::REDO)->influences_ == painted->influences_, "Redo stroke");
        auto      saved = step(Op::APPLY)->preview_;
        RigEditor load(saved->cage_, true, saved->rig_);
        auto      opened = load.Run({Op::OPEN});
        Require(
            opened->bones_[1].tail_ == base->bones_[1].tail_ && !opened->bend_ &&
                opened->keys_.empty(),
            "Trial pose excluded from file");
        step(Op::FLEX_RESET);
        step(Op::LOCAL_BIND);
    }
    {
        glm::mat4 other(1);
        other[3].z = 86;  // The two closed objects deliberately intersect.
        other[0].x = .85f;
        std::vector<RigPart> parts{
            {2, cage, glm::mat4(1),  true, {}},
            {0, cage,        other, false, {}}
        };
        RigEditor rig(parts);
        Require(
            rig.Run({Op::OPEN})->vertices_ == 2 * initial.size(),
            "Combined rig preserves both cages");
        Require(rig.Run({Op::BIND})->bound_, "Bind multiple meshes");
        auto solo = rig.Run({Op::PAINT_NEXT});
        Require(
            solo->paint_part_ == 0 && solo->preview_->display_->Vertices().size() == initial.size(),
            "Isolate only body");
        solo = rig.Run({Op::PAINT_NEXT});
        Require(
            solo->paint_part_ == 1 && solo->preview_->cage_->points_.front().z > initial.front().z,
            "Isolate transformed clothing");
        solo = rig.Run({Op::FLEX, 0, 7});
        Require(solo->bend_ == 7 && solo->paint_part_ == 1, "Hold preview on clothing");
        (void)rig.Run({Op::FLEX_RESET});
        (void)rig.Run({Op::PAINT_PREVIOUS});
        (void)rig.Run({Op::SELECT, 1});
        RigRequest dab{Op::PRESS};
        dab.ray_ = {
            {40, 40, 850},
            { 0,  0,  -1}
        };
        dab.radius_       = 300;
        const auto before = rig.Run({Op::APPLY})->applied_;
        (void)rig.Run(dab);
        (void)rig.Run({Op::RELEASE});
        const auto after = rig.Run({Op::APPLY})->applied_;
        Require(
            *before[1]->rig_ == *after[1]->rig_ && *before[0]->rig_ != *after[0]->rig_,
            "Paint through hidden garment without editing it");
        (void)rig.Run({Op::UNDO});
        Require(rig.Run({Op::PAINT_ALL})->paint_part_ == -1, "Show all parts");
        (void)rig.Run({Op::SELECT, 0});
        (void)rig.Run({Op::ANIMATION});
        (void)rig.Run({Op::KEY_ALL});
        (void)rig.Run({Op::SEEK, 12});
        (void)rig.Run({Op::FIELD, 0, 8});
        (void)rig.Run({Op::KEY_ALL});
        auto out = rig.Run({Op::APPLY});
        Require(
            out->applied_.size() == 2 && !out->applied_[1]->smooth_,
            "Publish all original mesh rows together");
        Project project;
        for (int i = 0; i < 2; ++i) {
            auto v = out->applied_[i];
            auto m = RigMembership(*v->rig_);
            Require(
                m && m->count_ == 2 && m->ordinal_ == unsigned(i) && m->vertices_ == initial.size(),
                "Member metadata");
            project.push_back({.cage_ = v->cage_, .version_ = v, .name_ = i ? "Garment" : "Body"});
        }
        const auto path =
            std::filesystem::temp_directory_path() /
            ("sr3d-group-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sr3d");
        Require(SaveProject(project, path), "Save character");
        auto restored = LoadProject(path);
        std::filesystem::remove(path);
        Require(restored && restored->size() == 2, "Reload character");
        for (int i = 0; i < 2; ++i) {
            auto& v         = restored->at(i).version_;
            parts[i].saved_ = v->rig_;
            parts[i].cage_  = v->cage_;
            RigEditor player(v->cage_, true, v->rig_);
            Require(player.Run({Op::OPEN})->bound_, "Read member independently");
            auto frame = player.Sample(0);
            Require(frame && frame->Vertices().size() == initial.size(), "Play member");
            for (size_t j = 0; j < initial.size(); ++j) {
                auto p = frame->Vertices()[j].position_;
                Require(
                    glm::distance(glm::vec3(p.x_, p.y_, p.z_), initial[j]) < .001f,
                    "Object-local playback");
            }
        }
        RigEditor loaded(parts);
        auto      ready = loaded.Run({Op::OPEN});
        Require(
            ready->bound_ && ready->frame_ == 12 && ready->members_ == std::vector<int>{2, 0},
            "Restore group and keyed action");
        Require(loaded.Run({Op::APPLY})->applied_.size() == 2, "Edit again");
        auto bad           = parts;
        bad[1].world_[3].x = 1;
        Require(!RigEditor(bad).Run({Op::OPEN})->preview_, "Reject moved subset");
        bad           = parts;
        bad[1].saved_ = parts[0].saved_;
        Require(!RigEditor(bad).Run({Op::OPEN})->preview_, "Reject duplicate member");
        bad[1].saved_ = std::make_shared<const std::string>(parts[1].saved_->substr(0, 25));
        Require(!RigEditor(bad).Run({Op::OPEN})->preview_, "Reject incomplete metadata");
    }
    {
        RigEditor sketch(cage, true);
        (void)sketch.Run({Op::OPEN});
        auto biped = sketch.Run({Op::BIPED});
        Require(
            biped->bones_.size() == 16 && biped->bones_[5].parent_ == 4,
            "Editable T pose and connected forearm");
        Require(sketch.Run({Op::BIND})->Painting(), "Bind T pose");
        Require(sketch.Run({Op::PICK_WEIGHT_BONE})->picking_bone_, "Arm one-shot picker");
        auto pick = sketch.Run({Op::SELECT, 4});
        Require(!pick->picking_bone_ && pick->active_ == 4, "Exit picker on active bone");
        (void)sketch.Run({Op::UNDO});
        Require(sketch.Run({Op::UNDO})->bones_.size() == 3, "Undo template");
        auto low = cage->points_[0], high = low;
        for (auto x : cage->points_) {
            low  = glm::min(low, x);
            high = glm::max(high, x);
        }
        const auto center = glm::dvec3(low + high) * .5;
        auto       click  = [&](double z) {
            return sketch.Run({
                       .op_ = Op::PLACE_JOINT, .ray_ = {{center.x, low.y - 20., z}, {0., 1., 0.}}
            });
        };
        (void)sketch.Run({Op::DRAW_CHAIN});
        Require(!click(high.z + 1)->first_joint_, "Ignore background");
        auto first = click(center.z);
        Require(
            first->first_joint_ && glm::distance(*first->first_joint_, center) < 1.e-4 &&
                !first->undo_,
            "Shared triangle edge places one interior seed");
        Require(!click(center.z)->undo_, "Reject zero-length bone");
        auto one = click(center.z + 3);
        Require(!one->first_joint_ && one->bones_.size() == 1 && one->undo_, "First drawn bone");
        auto two = click(center.z + 7);
        Require(two->active_ == 1 && two->Connected() && two->bones_.size() == 2, "Extend chain");
        Require(!sketch.Run({Op::DRAW_CHAIN})->drawing_chain_, "Finish chain");
        Require(sketch.Run({Op::BIPED})->bones_.size() == 2, "Protect custom bones");
        Require(sketch.Run({Op::BIND})->bound_, "Bind drawn chain");
    }
    RigEditor editor(cage, true);
    auto      run = [&](Op op, int i = 0, double x = 0) {
        auto v = editor.Run({op, i, x});
        if (!v->status_.empty()) {
            throw std::runtime_error("Rig operation " + std::to_string(int(op)) + " " + v->status_);
        }
        return v;
    };
    auto v = run(Op::OPEN);
    Require(v->bones_.size() == 3 && v->preview_ && !v->bound_, "Initial chain");
    auto joint = v->bones_[0].tail_;
    v          = run(Op::FIELD, 3, 2.5);
    Require(
        v->bones_[0].tail_ == v->bones_[1].head_ && v->bones_[1].head_.x == 2.5, "Connected edit");
    Require(run(Op::UNDO)->bones_[0].tail_ == joint, "Joint undo");
    (void)editor.Run({.op_ = Op::PRESS, .index_ = 0, .part_ = C::TAIL, .extrude_ = true});
    (void)editor.Run({
        .op_ = Op::MOVE, .delta_ = {10, 0, 0}
    });
    v = run(Op::ABORT);
    Require(v->bones_.size() == 3 && v->active_ == 0, "Abort extrude");
    (void)editor.Run({.op_ = Op::PRESS, .index_ = 0, .part_ = C::TAIL, .extrude_ = true});
    (void)editor.Run({
        .op_ = Op::MOVE, .delta_ = {10, 0, 0}
    });
    (void)editor.Run({
        .op_ = Op::MOVE, .delta_ = {20, 0, 0}
    });
    auto extruded = run(Op::RELEASE, 1);
    Require(
        extruded->bones_.size() == 4 && extruded->Connected() && extruded->active_ == 3 &&
            extruded->bones_[3].head_ == joint &&
            extruded->bones_[3].tail_ == joint + glm::vec3(20, 0, 0),
        "E creates one connected child");
    v = run(Op::UNDO);
    Require(v->active_ == 0 && v->bones_.size() == 3, "Undo extrude");
    // Blender 5.1.2: scaling a complete edit bone acts about the shared joints' median.
    const float unit = glm::length(v->bones_[2].tail_ - v->bones_[2].head_);
    (void)editor.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = C::SHAFT, .tool_ = Tool::SCALE});
    (void)editor.Run({.op_ = Op::MOVE, .value_ = 1.5, .factors_ = glm::dvec3(1.5)});
    v = run(Op::RELEASE, 1);
    Require(
        std::abs(v->length_ / unit - 1.5) < 1e-5 &&
            std::abs((v->bones_[1].head_.z - joint.z) / unit + .25) < 1e-5 &&
            v->bones_[0].tail_ == v->bones_[1].head_ && v->bones_[1].tail_ == v->bones_[2].head_,
        "Edit scale retains both shared joints");
    run(Op::UNDO);
    run(Op::SELECT, 1);
    v = run(Op::FIELD, 18, unit * 1.25);
    Require(
        v->bones_[1].tail_ == v->bones_[2].head_ && v->bones_[1].head_ == joint,
        "Length moves shared tip");
    run(Op::UNDO);
    run(Op::SELECT, 0);
    run(Op::CHILD);
    Require(run(Op::REMOVE)->bones_.size() == 3, "Branch edit");
    v = run(Op::BIND);
    Require(
        v->bound_ && v->invalid_ == 0 && v->unweighted_ == 0 && v->Painting(), "Bind and inspect");
    Require(v->preview_->display_->Colors().size() == initial.size(), "Heat attributes");
    run(Op::SELECT, 1);
    run(Op::LOCK);
    RigRequest dab{Op::PRESS};
    dab.ray_ = {
        {70., 70., 400.},
        { 0.,  0.,  -1.}
    };
    dab.radius_ = 225;
    Require(!editor.Run(dab)->status_.empty(), "Lock");
    auto before = run(Op::LOCK)->preview_;
    (void)editor.Run(dab);
    v            = run(Op::RELEASE);
    bool changed = false;
    auto a       = before->display_->Colors();
    auto b       = v->preview_->display_->Colors();
    for (size_t i = 0; i < a.size(); ++i) {
        changed |= a[i].r_ != b[i].r_ || a[i].g_ != b[i].g_ || a[i].b_ != b[i].b_;
    }
    Require(changed, "Ray stroke");
    v = run(Op::UNDO);
    for (size_t i = 0; i < a.size(); ++i) {
        Require(a[i].g_ == v->preview_->display_->Colors()[i].g_, "Stroke undo");
    }
    run(Op::REDO);
    run(Op::DUAL);
    run(Op::ANIMATION);
    run(Op::KEY_ALL);
    run(Op::SEEK, 24);
    run(Op::FIELD, 3, 12);
    v = run(Op::INSERT);
    Require(v->keys_ == std::vector<int>{0, 24}, "Key insertion");
    v = run(Op::SEEK, 12);
    Require(std::abs(v->channels_[3] - 6) < 1e-4, "Interpolation");
    v = run(Op::SHIFT_KEY, 24, 30);
    Require(v->frame_ == 30 && v->keys_.back() == 30, "Move key");
    run(Op::ERASE);
    Require(run(Op::UNDO)->keys_.size() == 2, "Delete undo");
    run(Op::PLAY);
    Require(run(Op::TICK)->frame_ == 31, "Playback");
    run(Op::PLAY);
    v = run(Op::IK);
    Require(v->HasIK() && v->bones_[1].pole_.has_value(), "IK snap and bend pole");
    auto start = v->bones_[1].tail_;
    (void)editor.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = N::BoneControl::GOAL});
    (void)editor.Run({
        .op_ = Op::MOVE, .delta_ = {.4, 0, -1.}
    });
    v = run(Op::RELEASE, 1);
    Require(glm::distance(start, v->bones_[1].tail_) > .1f, "IK target drag");
    auto      ikVersion = run(Op::APPLY)->preview_;
    RigEditor articulated(ikVersion->cage_, true, ikVersion->rig_);
    (void)articulated.Run({Op::OPEN});
    Require(articulated.Run({Op::SELECT, 1})->HasIK(), "Restored IK");
    auto fk = articulated.Run({Op::IK});
    Require(!fk->HasIK() && fk->status_.empty(), "FK snap");
    auto      detached = articulated.Run({Op::APPLY})->preview_;
    RigEditor disabled(detached->cage_, true, detached->rig_);
    Require(disabled.Run({Op::OPEN})->bound_, "Read disabled constraint");
    run(Op::UNDO);
    run(Op::UNDO);
    v          = run(Op::APPLY);
    auto final = v->preview_;
    Require(
        final->rig_ && cage->points_ == initial && final->cage_->points_ != initial,
        "Isolated application");
    auto path =
        std::filesystem::temp_directory_path() /
        ("sr3d-rig-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".sr3d");
    ProjectPart part{.cage_ = final->cage_, .version_ = final, .name_ = "Rig"};
    Require(SaveProject({part}, path), "Save");
    auto project = LoadProject(path);
    std::filesystem::remove(path);
    Require(project && project->size() == 1 && project->front().version_->rig_, "Open");
    RigEditor restored(project->front().cage_, true, project->front().version_->rig_);
    v = restored.Run({Op::OPEN});
    Require(v->bound_ && v->dual_ && v->frame_ == 31, "Restore state");
    v = restored.Run({Op::SELECT, 1});
    Require(v->keys_ == std::vector<int>{0, 30}, "Restore keys");
    v = restored.Run({Op::SEEK, 15});
    Require(std::abs(v->channels_[3] - 6) < 1e-4, "Restore sample");
    v = restored.Run({Op::UNBIND});
    Require(!v->bound_, "Unbind");
    Require(restored.Run({Op::UNDO})->bound_, "Recover binding");
    auto first = restored.Sample(0), end = restored.Sample(30. / 24.);
    Require(first && end && first != end, "Scene sample");
    bool moves = false;
    for (size_t i = 0; i < first->Vertices().size(); ++i) {
        auto x = first->Vertices()[i].position_, y = end->Vertices()[i].position_;
        moves |= std::abs(x.x_ - y.x_) + std::abs(x.y_ - y.y_) + std::abs(x.z_ - y.z_) > .001f;
    }
    Require(moves, "Deformed scene samples");
    // A connected bone stretches along its posed local Y, even under a rotated parent.
    run(Op::ANIMATION);
    v = run(Op::NEW_CLIP);
    Require(
        v->clip_ == 1 && v->clips_->size() == 2 && v->keys_.empty() && v->frame_ == 0,
        "New action");
    v = editor.Run({.op_ = Op::RENAME_CLIP, .name_ = "Reach"});
    Require((*v->clips_)[1] == "Reach", "Rename action");
    run(Op::FIELD, 15, 48);
    run(Op::FIELD, 16, 30);
    run(Op::SELECT, 0);
    run(Op::FIELD, 3, 8);
    run(Op::SELECT, 1);
    run(Op::KEY_ALL);
    run(Op::SEEK, 12);
    run(Op::TRANSLATE);
    v = run(Op::FIELD, 0, 5);
    Require(
        v->Connected() && v->ActiveTool() == Tool::ROTATE && v->channels_[0] == 0 &&
            v->bones_[0].tail_ == v->bones_[1].head_,
        "Connected location locked");
    auto base = v->bones_[1];
    (void)editor.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = C::SHAFT, .tool_ = Tool::MOVE});
    (void)editor.Run({
        .op_ = Op::MOVE, .value_ = .12, .delta_ = {1, 0, 0}
    });
    v = run(Op::RELEASE, 1);
    Require(
        glm::distance(base.head_, v->bones_[1].head_) < 1.e-4 &&
            glm::distance(base.tail_, v->bones_[1].tail_) > 1 &&
            std::abs(
                glm::distance(base.head_, base.tail_) -
                glm::distance(v->bones_[1].head_, v->bones_[1].tail_)) < 1e-4,
        "G pivots around connected head");
    run(Op::UNDO);
    run(Op::SCALE);
    v                      = run(Op::AUTO_KEY);
    const auto jointBefore = v->bones_[1].head_, parentBefore = v->bones_[0].head_;
    (void)editor.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = C::SCALE_HANDLE, .axis_ = 1});
    (void)editor.Run({
        .op_ = Op::MOVE, .value_ = 1.2, .axis_ = 1, .factors_ = {1, 1.2, 1},
                   .local_axis_ = true
    });
    (void)editor.Run({
        .op_ = Op::MOVE, .value_ = 1.5, .axis_ = 1, .factors_ = {1, 1.5, 1},
                   .local_axis_ = true
    });
    v = run(Op::RELEASE, 1);
    Require(
        glm::distance(v->bones_[1].head_, jointBefore) < 1e-4 &&
            glm::distance(v->bones_[1].tail_, jointBefore + 1.5f * (base.tail_ - jointBefore)) <
                1e-4 &&
            glm::distance(v->bones_[1].tail_, v->bones_[2].head_) < 1e-4 &&
            glm::distance(v->bones_[2].tail_, jointBefore + 3.f * (base.tail_ - jointBefore)) <
                1e-4 &&
            v->channels_[6] == 1 && v->channels_[7] == 1.5 && v->channels_[8] == 1 &&
            v->bones_[0].head_ == parentBefore && v->keys_.back() == 12,
        "Local Y stretch, inherited scale and auto-key");
    Require(run(Op::UNDO)->channels_[7] == 1, "Undo drag in one step");
    run(Op::REDO);
    v = editor.Run({
        .op_ = Op::TRACK_DUPLICATE, .index_ = 6, .value_ = 18, .selection_ = {{1, 12}, {0, 0}}
    });
    Require(
        v->frame_ == 18 && v->keys_ == std::vector<int>{0, 12, 18} && (*v->tracks_)[0].back() == 6,
        "Group duplicate");
    v = editor.Run({
        .op_ = Op::TRACK_MOVE, .index_ = -6, .value_ = 12, .selection_ = {{1, 18}, {0, 6}}
    });
    Require(v->status_ == "@timeConflict" && v->keys_.back() == 18, "Reject key collision");
    v = editor.Run({
        .op_ = Op::TRACK_MOVE, .index_ = 2, .value_ = 20, .selection_ = {{1, 18}, {0, 6}}
    });
    Require(v->keys_.back() == 20 && (*v->tracks_)[0].back() == 8, "Move selected keys");
    v = run(Op::COPY_CLIP);
    Require(v->clip_ == 2 && v->keys_.back() == 20 && v->fps_ == 30, "Copy action");
    v = editor.Run(
        {.op_ = Op::TRACK_DUPLICATE, .index_ = 36, .value_ = 56, .selection_ = {{1, 20}}});
    Require(v->end_ == 56 && v->keys_.back() == 56, "Copy past end extends the active action");
    v = run(Op::UNDO);
    Require(v->end_ == 48 && v->frame_ == 20, "Undo extended range");
    (void)editor.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = N::BoneControl::SHAFT});
    (void)editor.Run({
        .op_ = Op::MOVE, .value_ = .7, .factors_ = {1, .7, 1}
    });
    auto canceled = run(Op::ABORT);
    Require(
        canceled->bones_[1].tail_ == v->bones_[1].tail_ && canceled->keys_ == v->keys_,
        "Cancel scale");
    run(Op::ERASE);
    Require(run(Op::SELECT_CLIP, 1)->keys_.back() == 20, "Independent tracks");
    v = run(Op::SELECT_CLIP, 0);
    Require(
        v->keys_ == std::vector<int>{0, 30} && v->fps_ == 24 && v->end_ == 120 && v->dual_,
        "Restore original action");
    v = run(Op::SELECT_CLIP, 1);
    run(Op::PREVIEW_RANGE, 12, 20);
    run(Op::PLAY);
    Require(run(Op::TICK)->frame_ == 13, "Play preview range");
    run(Op::PLAY);
    run(Op::REVERSE);
    Require(run(Op::TICK)->frame_ == 12 && run(Op::TICK)->frame_ == 20, "Reverse range loop");
    run(Op::PLAY);
    v                 = run(Op::APPLY);
    auto      archive = v->preview_->rig_;
    RigEditor multi(v->preview_->cage_, true, archive);
    v = multi.Run({Op::OPEN});
    Require(
        v->bound_ && v->clip_ == 1 && (*v->clips_)[1] == "Reach" && v->fps_ == 30 && v->end_ == 48,
        "Load actions");
    Require(multi.Run({Op::SELECT, 1})->keys_.back() == 20, "Load stretched action");
    v = multi.Run({Op::SEEK, 6});
    Require(
        std::abs(v->channels_[7] - 1.25) < 1e-5 && v->bones_[1].tail_ == v->bones_[2].head_,
        "Interpolate connected stretch");
    Require(multi.Run({Op::SELECT_CLIP, 2})->keys_.back() == 12, "Load independent copy");
    Require(
        multi.Run({Op::REMOVE_CLIP})->clips_->size() == 2 &&
            multi.Run({Op::UNDO})->clips_->size() == 3,
        "Recover deleted action");
    Require(
        multi.Run({Op::SELECT_CLIP, 0})->keys_.back() == 30, "Original keys survive round trip");
    auto damaged = std::make_shared<std::string>(*archive);
    damaged->pop_back();
    RigEditor incomplete(cage, true, damaged);
    Require(!incomplete.Run({Op::OPEN})->bound_, "Reject truncated action");
    RigEditor broken(cage, true, std::make_shared<std::string>("bad"));
    Require(!broken.Run({Op::OPEN})->status_.empty(), "Invalid payload");
    // Rest edits preserve all actions. A shared joint can become independent
    // without introducing any artificial spatial offset.
    {
        // A moving root stretches the straight limb beyond reach. The editor
        // must not quietly accept the solver's clamped endpoint as a foot lock.
        RigEditor plant(cage, true);
        auto      step = [&](Op op, int i = 0, double x = 0) { return plant.Run({op, i, x}); };
        step(Op::OPEN);
        step(Op::BIND);
        step(Op::ANIMATION);
        step(Op::SELECT, 0);
        step(Op::INSERT);
        step(Op::SEEK, 6);
        step(Op::FIELD, 1, -2.);
        step(Op::INSERT);
        step(Op::SEEK, 0);
        step(Op::SELECT, 2);
        step(Op::IK);
        step(Op::RANGE_IN);
        step(Op::SEEK, 6);
        step(Op::RANGE_OUT);
        v                 = step(Op::SEEK, 0);
        const auto before = v->bones_[2].tail_;
        v                 = step(Op::PIN_IK);
        Require(
            v->status_ == "@rigPinFail" && v->issue_frame_ >= 1 && v->frame_ == 0 &&
                v->keys_.empty() && v->bones_[2].tail_ == before,
            "Unreachable contact rejected without modifying the clip");
    }
    {
        RigEditor stage(cage, true);
        auto      doIt = [&](Op op, int index = 0, double value = 0.) {
            auto view = stage.Run({op, index, value});
            if (!view->status_.empty()) {
                throw std::runtime_error("Studio " + std::to_string(int(op)) + " " + view->status_);
            }
            return view;
        };
        doIt(Op::OPEN);
        doIt(Op::ROOT);
        doIt(Op::BIND);
        doIt(Op::ANIMATION);
        doIt(Op::SELECT, 0);
        doIt(Op::DESIGN);
        doIt(Op::CONTROL, 0, 4);
        doIt(Op::CONTROL, 1, 3);
        doIt(Op::CONTROL, 2, 2);
        doIt(Op::CONTROL, 4, 125);
        auto custom = doIt(Op::FIELD, 30, 135)->control_;
        Require(
            custom.form_ == C::Form::CHEST && custom.tint_ == 3 && custom.shift_ == 25 &&
                custom.size_ == 135,
            "Custom controller");
        doIt(Op::CONTROL, 3, 2);
        Require(doIt(Op::SELECT, 3)->bones_[0].hidden_, "Group visibility");
        doIt(Op::CONTROL, 3, 0);
        doIt(Op::SELECT, 0);
        doIt(Op::PICK_TARGET);
        v = doIt(Op::SELECT, 3);
        Require(
            v->active_ == 0 && v->target_ == 3 && !v->pick_target_,
            "Pick target without changing active bone");
        const auto anchor = v->bones_[0].head_;
        v                 = doIt(Op::HOLD);
        Require(
            glm::distance(v->bones_[0].head_, anchor) < 1e-5 && v->bones_[0].target_ == 3,
            "Maintain attachment offset");
        doIt(Op::SELECT, 3);
        doIt(Op::INSERT);
        doIt(Op::SEEK, 8);
        doIt(Op::FIELD, 0, 1);
        v = doIt(Op::INSERT);
        Require(glm::distance(v->bones_[0].head_, anchor) > .95, "Driven by later bone");
        doIt(Op::PICK_TARGET);
        doIt(Op::SELECT, 0);
        v = stage.Run({Op::FOLLOW_ROTATION});
        Require(
            v->status_ == "@rigLinkConflict" && v->bones_[3].target_ < 0 &&
                v->bones_[0].target_ == 3,
            "Cycle rejected");
        doIt(Op::SELECT, 1);
        doIt(Op::PICK_TARGET);
        doIt(Op::SELECT, 3);
        Require(
            stage.Run({Op::HOLD})->status_ == "@rigLinkConflict",
            "Cannot translate a connected joint");
        doIt(Op::FOLLOW_ROTATION);
        doIt(Op::SELECT, 0);
        doIt(Op::FIELD, 31, 50);
        v = doIt(Op::SEEK, 4);
        Require(
            std::abs(glm::distance(v->bones_[0].head_, anchor) - .25f) < 1e-4,
            "Partial attachment");
        doIt(Op::UNLINK);
        Require(doIt(Op::UNDO)->follow_ == 2, "Undo detachment");
        auto      stored = doIt(Op::APPLY)->preview_;
        RigEditor loaded(stored->cage_, true, stored->rig_);
        (void)loaded.Run({Op::OPEN});
        v = loaded.Run({Op::SELECT, 0});
        Require(
            v->control_ == custom && v->target_ == 3 && v->follow_strength_ == 50,
            "Controller and constraint archive");
        v = loaded.Run({Op::SEEK, 8});
        Require(
            std::abs(glm::distance(v->bones_[0].head_, anchor) - .5f) < 1e-4,
            "Attachment after reload");
        v = loaded.Run({Op::NEW_CLIP});
        Require(
            v->control_ == custom && v->bones_[0].target_ < 0,
            "Shared controls, independent constraints");
        doIt(Op::SEEK, 0);
        doIt(Op::FIELD, 31, 0);
        doIt(Op::KEY_FOLLOW);
        doIt(Op::SEEK, 8);
        doIt(Op::FIELD, 31, 100);
        v = doIt(Op::KEY_FOLLOW);
        Require(v->follow_key_ && v->keys_ == std::vector<int>{0, 8}, "Key strength alone");
        v = doIt(Op::SEEK, 4);
        Require(
            !v->follow_key_ && v->follow_strength_ == 50 &&
                std::abs(glm::distance(v->bones_[0].head_, anchor) - .25f) < 1e-4,
            "Animated influence");
        v = doIt(Op::SHIFT_KEY, 8, 12);
        Require(
            v->keys_ == std::vector<int>{0, 12} && doIt(Op::SEEK, 6)->follow_strength_ == 50,
            "Move attachment key");
        v = doIt(Op::APPLY);
        RigEditor keyedLink(v->preview_->cage_, true, v->preview_->rig_);
        (void)keyedLink.Run({Op::OPEN});
        (void)keyedLink.Run({Op::SELECT, 0});
        Require(keyedLink.Run({Op::SEEK, 9})->follow_strength_ == 75, "Reload keyed constraint");
        auto beforeMix = keyedLink.Run({Op::SEEK, 9})->bones_[0].head_;
        (void)keyedLink.Run({Op::SEQUENCE});
        auto mix = keyedLink.Run({Op::SEEK, 9});
        Require(
            mix->Sequence() && glm::distance(mix->bones_[0].head_, beforeMix) < 1e-5,
            "Attachment survives action mixing");
        (void)stage.Run({
            .op_ = Op::COPY_KEYS, .selection_ = {{0, 0}, {0, 12}}
        });
        doIt(Op::SEEK, 20);
        v = doIt(Op::PASTE_KEYS);
        Require(
            v->keys_ == std::vector<int>{0, 12, 20, 32} &&
                doIt(Op::SEEK, 29)->follow_strength_ == 75,
            "Copy constraint keys on timeline");
        doIt(Op::UNDO);
        doIt(Op::SEEK, 12);
        v = doIt(Op::ERASE);
        Require(
            !v->follow_key_ && v->follow_strength_ == 0 && v->keys_ == std::vector<int>{0},
            "Erase only constraint key");
        doIt(Op::UNDO);
        doIt(Op::SELECT, 3);
        doIt(Op::PICK_TARGET);
        doIt(Op::SELECT, 2);
        Require(stage.Run({Op::AIM})->status_ == "@rigLinkConflict", "Descendant loop rejected");
    }
    {
        RigEditor switcher(cage, true);
        auto      change = [&](Op op, int index = 0, double value = 0.) {
            auto view = switcher.Run({op, index, value});
            if (!view->status_.empty()) {
                throw std::runtime_error(
                    "Handoff " + std::to_string(int(op)) + " " + view->status_);
            }
            return view;
        };
        change(Op::OPEN);
        change(Op::BIND);
        change(Op::ANIMATION);
        change(Op::SELECT, 2);
        change(Op::SEEK, 8);
        v            = change(Op::FIELD, 3, 9.);
        const auto a = v->bones_[2].tail_;
        v            = change(Op::SWITCH_IK);
        Require(
            v->HasIK() && glm::distance(v->bones_[2].tail_, a) < 1e-5 && v->modified_.empty(),
            "Match and key IK");
        Require(!change(Op::SEEK, 7)->HasIK(), "Guard FK before switch");
        v = change(Op::SEEK, 8);
        Require(v->HasIK() && glm::distance(v->bones_[2].tail_, a) < 1e-5, "Seek IK start");
        change(Op::SEEK, 14);
        v            = change(Op::FIELD, 9, v->channels_[9] + .5);
        const auto b = v->bones_[2].tail_;
        v            = change(Op::SWITCH_IK);
        Require(!v->HasIK() && glm::distance(v->bones_[2].tail_, b) < 1e-5, "Match and key FK");
        Require(change(Op::UNDO)->HasIK() && !change(Op::REDO)->HasIK(), "One history step");
        Require(change(Op::SEEK, 13)->HasIK(), "Guard IK before switch");
        v = change(Op::SEEK, 14);
        Require(
            !v->HasIK() && glm::distance(v->bones_[2].tail_, b) < 1e-5, "FK persists after seek");
        Require(
            v->drive_ ==
                std::vector<std::pair<int, bool>>{
                    { 0, false},
                    { 8,  true},
                    {14, false}
        },
            "Timeline shows each mode interval");
        auto      stored = change(Op::APPLY)->preview_;
        RigEditor loaded(stored->cage_, true, stored->rig_);
        (void)loaded.Run({Op::OPEN});
        (void)loaded.Run({Op::SELECT, 2});
        Require(
            loaded.Run({Op::SEEK, 8})->HasIK() && !loaded.Run({Op::SEEK, 14})->HasIK(),
            "Switches survive reload");
    }
    RigEditor limb(cage, true);
    (void)limb.Run({Op::OPEN});
    (void)limb.Run({Op::BIND});
    (void)limb.Run({Op::ANIMATION});
    (void)limb.Run({Op::SELECT, 2});
    v = limb.Run({Op::IK});
    Require(v->ik_max_ == 3 && v->ik_length_ == 2, "Initial IK chain");
    auto pole = v->channels_[12];
    v         = limb.Run({Op::FIELD, 23, pole + .01});
    Require(std::abs(v->channels_[12] - pole - .01) < 1.e-6, "Numeric pole");
    v = limb.Run({Op::FIELD, 21, 3});
    Require(v->ik_length_ == 3 && v->status_.empty(), "Long IK chain");
    v = limb.Run({Op::FIELD, 22, 65});
    Require(v->ik_influence_ == 65, "IK influence");
    (void)limb.Run({Op::INSERT});
    (void)limb.Run({Op::SEEK, 10});
    (void)limb.Run({Op::FIELD, 22, 15});
    (void)limb.Run({Op::INSERT});
    v = limb.Run({Op::SEEK, 5});
    Require(v->ik_influence_ == 40, "Animated IK influence");
    Require(limb.Run({Op::PIN_IK})->status_ == "@rigPinRange", "Explicit contact range required");
    (void)limb.Run({Op::PREVIEW_RANGE, 3, 7});
    v = limb.Run({Op::PIN_IK});
    Require(
        v->status_.empty() && v->ik_influence_ == 100 &&
            v->keys_ == std::vector<int>{0, 2, 3, 5, 7, 8, 10},
        "Plant IK including guard keys");
    const auto planted = v->bones_[2].tail_;
    for (int f = 3; f <= 7; ++f) {
        v = limb.Run({Op::SEEK, f});
        Require(
            v->ik_influence_ == 100 && glm::distance(planted, v->bones_[2].tail_) < 1.e-5,
            "Stationary foot throughout contact");
    }
    Require(limb.Run({Op::SEEK, 8})->ik_influence_ == 25, "Resume keyed influence outside range");
    v = limb.Run({Op::UNDO});
    Require(
        v->frame_ == 5 && v->ik_influence_ == 40 && v->keys_.size() == 2,
        "Single undo for contact");
    auto      savedLimb = limb.Run({Op::APPLY})->preview_;
    RigEditor restoredLimb(savedLimb->cage_, true, savedLimb->rig_);
    (void)restoredLimb.Run({Op::OPEN});
    v = restoredLimb.Run({Op::SELECT, 2});
    Require(
        v->ik_length_ == 3 && v->ik_influence_ == 40 &&
            std::abs(v->channels_[12] - pole - .01) < 1.e-6,
        "Saved IK chain and controls");

    {
        RigEditor poses(cage, true);
        auto      act = [&](Op op, int i = 0, double x = 0) {
            auto sample = poses.Run({op, i, x});
            Require(sample->status_.empty(), sample->status_.c_str());
            return sample;
        };
        act(Op::OPEN);
        act(Op::SELECT, 1);
        (void)poses.Run({.op_ = Op::RENAME, .name_ = "Arm.L"});
        act(Op::SELECT, 2);
        (void)poses.Run({.op_ = Op::RENAME, .name_ = "Arm.R"});
        act(Op::BIND);
        act(Op::ANIMATION);
        act(Op::SELECT, 1);
        act(Op::MIRROR_EDIT);
        v = act(Op::ISOLATE);
        Require(
            v->Focused() && v->bones_[0].hidden_ && !v->bones_[1].hidden_ &&
                v->bones_[2].side_ == 1,
            "Pose isolation and side detection");
        act(Op::ISOLATE);
        act(Op::SEEK, 16);
        (void)poses.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = C::RING, .axis_ = 2});
        (void)poses.Run({.op_ = Op::MOVE, .value_ = .09, .axis_ = 2, .local_axis_ = true});
        v = act(Op::RELEASE, 1);
        Require(v->modified_ == std::vector<int>{1, 2} && v->keys_.empty(), "Manual pair");
        const double angle = v->channels_[5];
        Require(
            angle > 1 && std::abs(act(Op::SELECT, 2)->channels_[5] + angle) < 1.e-5,
            "Mirrored drag matches on paired bone");
        Require(act(Op::SEEK, 16)->modified_.size() == 2, "Reselect same frame");
        act(Op::SEEK, 33);
        v = act(Op::SEEK, 57);
        Require(v->recover_ == 16 && v->modified_.empty(), "Scrub preserves pending changes");
        v = act(Op::RECOVER_POSE);
        Require(
            v->frame_ == 16 && v->modified_.size() == 2 &&
                std::abs(v->channels_[5] + angle) < 1.e-5,
            "Recover exact live values and frame");
        v = act(Op::KEY_CHANGES);
        Require(
            v->modified_.empty() && v->tracks_->at(0).empty() &&
                v->tracks_->at(1) == std::vector<int>{16} &&
                v->tracks_->at(2) == std::vector<int>{16},
            "Key only pending bones");
        Require(
            act(Op::UNDO)->modified_.size() == 2 && act(Op::REDO)->modified_.empty(),
            "Pending edits are undoable");
        Require(
            act(Op::CANCEL)->confirm_exit_ && !act(Op::KEEP_EDITING)->confirm_exit_,
            "Cancel confirmation preserves changes");
        act(Op::FIELD, 15, 48);
        act(Op::SEQUENCE);
        act(Op::FIELD, 27, 2);
        act(Op::STRIP_REVERSE);
        act(Op::PREVIEW_RANGE, 12, 38);
        v = act(Op::STRIP_SOLO);
        Require(v->preview_end_ == 38, "Keep preview while editing strip");
        v = poses.Run({.op_ = Op::OPEN_SOURCE, .index_ = 0, .pivot_ = 30});
        Require(v->source_.parent_ == 1 && v->frame_ == 36, "Source frame on reversed repeat");
        act(Op::SEEK, 3);
        v = act(Op::RETURN_SEQUENCE);
        Require(
            v->Sequence() && v->frame_ == 30 && v->preview_start_ == 12 && v->preview_end_ == 38 &&
                v->source_.parent_ == -1,
            "Return to sequence context");
    }
    {
        RigEditor draft(cage, true);
        auto      notify = [&](Op op, int i = 0, double x = 0) {
            auto sample = draft.Run({op, i, x});
            Require(sample->status_.empty(), sample->status_.c_str());
            return sample;
        };
        notify(Op::OPEN);
        notify(Op::BIND);
        notify(Op::ANIMATION);
        notify(Op::SELECT, 1);
        notify(Op::INSERT);
        notify(Op::SEEK, 20);
        notify(Op::FIELD, 3, 20.);
        notify(Op::INSERT);
        notify(Op::SEEK, 10);
        notify(Op::PREVIEW_RANGE, 8, 14);
        notify(Op::PLAY);
        Require(notify(Op::TICK, 6)->frame_ == 9, "Maintain elapsed time across playback wrap");
        Require(notify(Op::PLAY, -1)->frame_ == 10, "Escape returns to start of preview");
        notify(Op::REVERSE);
        Require(notify(Op::TICK, 5)->frame_ == 12, "Reverse frame skipping");
        notify(Op::PLAY, -1);
        notify(Op::CLEAR_RANGE);
        notify(Op::MOTION_PATH);
        auto reference = notify(Op::GHOSTS);
        Require(
            reference->motion_ && reference->motion_->path_.size() == 71 &&
                reference->prev_pose_ == 0 && reference->next_pose_ == 20 &&
                reference->motion_->past_.size() == 3 && reference->motion_->future_.size() == 3,
            "Read-only motion samples");
        auto begin = [&](RigTweenMode mode) {
            return draft.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = C::SHAFT, .tween_ = mode});
        };
        auto angle = [&](double value, double expected) {
            auto pose = notify(Op::MOVE, 0, value);
            Require(
                std::abs(pose->channels_[3] - expected) < 1e-5 &&
                    pose->bones_[1].tail_ == pose->bones_[2].head_,
                "Interactive pose blend");
        };
        begin(RigTweenMode::BREAKDOWN);
        angle(.3, 6);
        angle(.65, 13);
        v = notify(Op::ABORT);
        Require(std::abs(v->channels_[3] - 10) < 1.e-5 && v->keys_.size() == 2, "Cancel breakdown");
        begin(RigTweenMode::BREAKDOWN);
        angle(.3, 6);
        v = draft.Run({.op_ = Op::RELEASE, .index_ = 1, .modifier_ = 1});
        Require(v->keys_.size() == 3 && v->motion_->path_[10].key_, "Confirm and key");
        begin(RigTweenMode::PUSH);
        angle(.5, 4);
        notify(Op::ABORT);
        begin(RigTweenMode::RELAX);
        angle(.5, 8);
        notify(Op::ABORT);
        begin(RigTweenMode::NEIGHBOR);
        angle(-.5, 3);
        angle(.5, 13);
        notify(Op::ABORT);
        v = notify(Op::UNDO);
        Require(v->keys_.size() == 2, "One undo for the whole breakdown");
        notify(Op::REDO);
        notify(Op::SEEK, 0);
        Require(
            begin(RigTweenMode::BREAKDOWN)->status_ == "@rigNeedKeys",
            "Reject missing previous key");
        RigRequest copy{Op::COPY_KEYS};
        copy.selection_ = {
            {1,  0},
            {1, 10},
            {1, 20}
        };
        Require(draft.Run(copy)->keys_copied_, "Key clipboard");
        notify(Op::NEW_CLIP);
        notify(Op::SEEK, 109);
        v = notify(Op::PASTE_KEYS);
        Require(
            v->pasted_ && v->pasted_->size() == 3 && v->end_ == 129 &&
                v->keys_ == std::vector<int>{109, 119, 129},
            "Cross-action paste");
        Require(draft.Run({Op::PASTE_KEYS})->status_ == "@timeConflict", "Occupied key retained");
        Require(std::abs(notify(Op::SEEK, 119)->channels_[3] - 6) < 1e-5, "Pasted value");
        v = notify(Op::UNDO);
        Require(v->keys_.empty() && v->end_ == 120, "Revert paste and duration");
        notify(Op::SELECT_CLIP, 0);
        notify(Op::FIELD, 15, 20);
        notify(Op::SEQUENCE);
        notify(Op::FIELD, 27, 2);
        notify(Op::FIELD, 26, 50);
        v = notify(Op::SEEK, 5);
        Require(std::abs(v->channels_[3] - 3) < 1e-5, "Repeat and influence");
        v = notify(Op::STRIP_REVERSE);
        Require(std::abs(notify(Op::SEEK, 0)->channels_[3] - 10) < 1.e-5, "Reverse repeat");
        notify(Op::STRIP_AUTO);
        notify(Op::FIELD, 28, 4);
        notify(Op::FIELD, 29, 4);
        Require(notify(Op::SEEK, 0)->channels_[3] == 0, "Manual fade");
        notify(Op::STRIP_ADD);
        v = notify(Op::COPY_STRIP);
        Require(
            v->strips_.back().additive_ && v->strips_.back().reverse_ &&
                v->strips_.back().fade_out_ == 4,
            "Copy strip settings");
        RigRequest layer{Op::EDIT_STRIP, 1, 20};
        v = draft.Run(layer);
        notify(Op::SEEK, 5);
        v = notify(Op::STRIP_SOLO);
        Require(v->solo_ == 1 && std::abs(v->channels_[3] - 3) < 1.e-5, "Solo layer");
        v = notify(Op::STRIP_SOLO);
        Require(std::abs(v->channels_[3] - 6) < 1e-5, "Two additive layers");
        auto      out = notify(Op::APPLY)->preview_;
        RigEditor restored(out->cage_, true, out->rig_);
        v = restored.Run({Op::OPEN});
        Require(
            v->Sequence() && v->strips_.back().reverse_ && v->strips_.back().repeat_ == 2 &&
                v->strips_.back().influence_ == 50 && !v->strips_.back().auto_blend_ &&
                v->strips_.back().fade_in_ == 4,
            "Read strip settings");
        (void)restored.Run({Op::SELECT, 1});
        Require(
            std::abs(restored.Run({Op::SEEK, 5})->channels_[3] - 6) < 1e-5,
            "Layered pose roundtrip");
    }
    RigEditor work(cage, true);
    auto      edit = [&](Op op, int i = 0, double x = 0) {
        auto r = work.Run({op, i, x});
        Require(r->status_.empty(), r->status_.c_str());
        return r;
    };
    edit(Op::OPEN);
    edit(Op::BIND);
    edit(Op::ANIMATION);
    edit(Op::SELECT, 1);
    edit(Op::LOCK);
    edit(Op::INSERT);
    edit(Op::SEEK, 20);
    edit(Op::FIELD, 3, 12);
    edit(Op::INSERT);
    edit(Op::COPY_CLIP);
    auto rest = edit(Op::STRUCTURE);
    Require(!rest->bound_ && rest->editing_rest_, "Editable rest");
    v = edit(Op::DISCONNECT);
    Require(!v->Connected() && v->bones_[1].head_ == v->bones_[0].tail_, "Explicit offset");
    edit(Op::CONNECT);
    edit(Op::FIELD, 18, rest->length_ * .99);
    edit(Op::CHILD);
    v = edit(Op::ANIMATION);
    Require(v->bound_ && v->bones_.size() == 4 && v->clips_->size() == 2, "Rebind clips");
    v = edit(Op::SELECT, 1);
    Require(v->locked_ && v->keys_.size() == 2 && v->Connected(), "Keep locks and keys");
    v = edit(Op::SELECT_CLIP, 0);
    Require(v->keys_.size() == 2 && std::abs(v->channels_[3] - 12) < 1e-5, "Keep inactive clip");
    auto keys = v->keys_;
    edit(Op::COPY_POSE);
    edit(Op::RESET);
    v = edit(Op::PASTE_POSE);
    Require(std::abs(v->channels_[3] - 12) < 1e-6, "Pose paste");
    v = edit(Op::FLIP_POSE);
    Require(std::abs(v->channels_[3] - 12) < 1e-6, "Mirror twist");
    v = edit(Op::CURVES);
    Require(v->curves_ && (*v->curves_)[3].size() == 2, "FK curve data");
    RigRequest handle{Op::EDIT_CURVE, 0, 0};
    handle.axis_       = 3;
    handle.pivot_      = 0;
    handle.local_axis_ = true;
    handle.delta_      = {1. / 3., 0, 0};
    handle.factors_    = {1. / 3., 0, 0};
    Require(work.Run(handle)->status_.empty(), "Bezier handle");
    RigRequest rekey{Op::EDIT_CURVE, 0, 1};
    rekey.modifier_ = 2;
    rekey.axis_     = 3;
    v               = work.Run(rekey);
    Require(v->curves_->at(3).front().bezier_, "Inserting again preserves handles");
    edit(Op::UNDO);
    RigRequest duplicate = handle;
    duplicate.modifier_  = 3;
    duplicate.pivot_     = 5;
    v                    = work.Run(duplicate);
    Require(
        v->curves_->at(3).size() == 3 && v->curves_->at(4).size() == 2, "Duplicate one curve only");
    duplicate.pivot_ = 20;
    Require(work.Run(duplicate)->status_ == "@timeConflict", "Curve collision");
    edit(Op::UNDO);
    v = edit(Op::SEEK, 10);
    Require(std::abs(v->channels_[3] - 4.5) < 1e-5, "Cubic sample");
    RigRequest knot{Op::EDIT_CURVE, 20, 12};
    knot.axis_    = 3;
    knot.pivot_   = 16;
    knot.delta_   = {1. / 3., 0, 0};
    knot.factors_ = {1. / 3., 0, 0};
    v             = work.Run(knot);
    Require(
        v->status_.empty() && (*v->curves_)[3].back().frame_ == 16 &&
            (*v->curves_)[4].back().frame_ == 20,
        "Sparse key timing");
    v = edit(Op::SEEK, 8);
    Require(std::abs(v->channels_[3] - 4.5) < 1e-5, "Independent curve");
    auto      stored = edit(Op::APPLY)->preview_;
    RigEditor reload(stored->cage_, true, stored->rig_);
    Require(reload.Run({Op::OPEN})->bound_, "Sparse archive");
    (void)reload.Run({Op::SELECT, 1});
    Require(
        std::abs(reload.Run({Op::SEEK, 8})->channels_[3] - 4.5) < 1e-5, "Sparse archive sample");
    edit(Op::UNDO);
    v = edit(Op::UNDO);
    Require(v->keys_ == keys, "Curve undo");
    RigRequest timing{Op::TRACK_SCALE};
    timing.pivot_     = 0;
    timing.scale_     = 1.5;
    timing.selection_ = {
        {1,  0},
        {1, 20}
    };
    v = work.Run(timing);
    Require(v->keys_ == std::vector<int>{0, 30}, "Retime");
    timing.selection_ = {
        {1,  0},
        {1, 30}
    };
    timing.scale_ = 0;
    v             = work.Run(timing);
    Require(!v->status_.empty() && v->keys_.size() == 2, "Reject time collision");
    edit(Op::SEEK, 0);
    RigRequest group{Op::SELECT_GROUP};
    group.selection_ = {
        {0, 0},
        {1, 0}
    };
    v = work.Run(group);
    Require(v->selected_.size() == 2 && v->active_ == 1, "Multiple selection");
    (void)work.Run({.op_ = Op::PRESS, .index_ = 1, .part_ = C::SHAFT, .tool_ = Tool::ROTATE});
    (void)work.Run({.op_ = Op::MOVE, .value_ = .03, .axis_ = 0, .local_axis_ = true});
    v = edit(Op::RELEASE, 1);
    Require(v->channels_[3] > 1 && v->bones_[0].tail_ == v->bones_[1].head_, "Group rotation");
    Require(edit(Op::SELECT, 0)->channels_[3] > 1, "Group parent rotation");
    edit(Op::UNDO);
    edit(Op::STRUCTURE);
    (void)work.Run(group);
    Require(work.Run({Op::CONNECT})->status_ == "@rigCycle", "Reject parent cycle");
    edit(Op::SELECT, 2);
    edit(Op::CLEAR_PARENT);
    group.selection_ = {
        {0, 0},
        {2, 0}
    };
    (void)work.Run(group);
    v = edit(Op::OFFSET);
    Require(
        v->bones_[0].parent_ < 0 && v->bones_[1].parent_ == 0 && !v->bones_[1].connected_,
        "Parent-first reorder");
    v = edit(Op::ANIMATION);
    Require(
        v->clips_->size() == 2 && edit(Op::SELECT, 2)->keys_.size() == 2,
        "Remap tracks by identity");

    edit(Op::SELECT_CLIP, 0);
    v = edit(Op::SEQUENCE);
    Require(v->Sequence() && v->clips_->size() == 3 && v->strips_.size() == 1, "NLA from source");
    v = edit(Op::APPEND_STRIP, 1);
    Require(v->end_ == 240 && v->strips_.size() == 2, "Append action");
    edit(Op::FIELD, 19, 96);
    v = edit(Op::FIELD, 20, 72);
    Require(
        v->keys_ == std::vector<int>{0, 96, 120, 168} && v->end_ == 168,
        "NLA edit and navigate boundaries");
    auto strip   = RigRequest{Op::EDIT_STRIP, 1, 90};
    strip.pivot_ = 92;
    v            = work.Run(strip);
    Require(v->end_ == 182 && v->strips_[1].start_ == 92, "Trim action strip");
    auto overlap = edit(Op::SEEK, 102);
    Require(overlap->channels_[3] > 1 && overlap->channels_[3] < 12, "Blend solved poses");
    edit(Op::MUTE_STRIP);
    v = edit(Op::SEEK, 148);
    Require(v->channels_[3] == 0, "Mute source");
    v = edit(Op::MUTE_STRIP);
    Require(std::abs(v->channels_[3] - 12) < 1e-5, "Unmute source");
    auto      savedSequence = edit(Op::APPLY)->preview_;
    RigEditor sequence(savedSequence->cage_, true, savedSequence->rig_);
    v = sequence.Run({Op::OPEN});
    Require(v->Sequence() && v->strips_[1].start_ == 92 && v->end_ == 182, "Reload strips");
    (void)sequence.Run({Op::SELECT, 2});
    v = sequence.Run({Op::SEEK, 102});
    Require(std::abs(v->channels_[3] - overlap->channels_[3]) < 1e-5, "Reload overlap");
    Require(bool(sequence.Sample(3.4)), "Playback NLA");
    v = edit(Op::SEQUENCE);
    Require(!v->Sequence() && v->clip_ == 1, "Open source action");
    Require(work.Run({Op::REMOVE_CLIP})->status_ == "@rigInUse", "Guard live strips");
    auto open = std::make_shared<Cage>(*cage);
    open->offsets_.pop_back();
    open->corners_.resize(open->offsets_.back());
    RigEditor unsafe(open, false);
    (void)unsafe.Run({Op::OPEN});
    Require(!unsafe.Run({Op::BIND})->bound_, "Reject open surface");
}

void Draw(N::Isolated& renderer, const N::Camera& camera) {
    using C = N::BoneControl;
    N::Scene overlay;
    overlay.guide_depth_ = true;
    overlay.background_  = N::Color{0, 0, 0, 0};
    renderer.SetClearColor({0, 0, 0, 0});
    auto guide    = overlay.CreateChild<N::ArmatureGuide>();
    guide->bones_ = {
        {{0, -.45, 0}, {0, 0, 0}, -1},
        {{0, 0, 0}, {.15, .38, 0}, 0, glm::vec3(.33, .35, 0)}
    };
    for (auto& b : guide->bones_) {
        b.basis_ = C::RestBasis(b.head_, b.tail_, .14f);
    }
    guide->bones_[1].pole_ = glm::vec3(-.42f, .1f, 0);
    guide->active_         = 1;
    guide->pose_           = true;
    N::Detail::CameraViewport lens{
        camera, 1, {320, 320}
    };
    auto p = C::Project(lens, guide->world_, {0, 0, 0});
    Require(bool(p), "Projection");
    auto hit = C::Pick(guide->bones_, 1, true, lens, guide->world_, *p);
    Require(hit.index_ == 1 && hit.part_ == C::HEAD, "Joint hit");
    for (int i = 1; i <= 7; ++i) {
        C test;
        test.widget_ = true;
        test.style_  = {C::Form(i), 2, 1, 145, 45};
        test.tail_   = {0, .35f, 0};
        auto q       = C::Project(lens, guide->world_, test.tail_);
        Require(bool(q), "Controller projection");
        auto shape = test.Widget(*p, *q);
        auto point = shape.rim_[0];
        Require(
            shape.Distance(point) < .001f && shape.Distance(point + glm::vec2(500, 500)) > 100,
            "Controller silhouette");
        Require(
            C::Pick(std::span(&test, 1), -1, true, lens, guide->world_, point).index_ == 0,
            "Controller contour hit");
        test.hidden_ = true;
        Require(
            C::Pick(std::span(&test, 1), -1, true, lens, guide->world_, point).index_ < 0,
            "Hidden controller");
    }
    auto& active = guide->bones_[1];
    auto  goal   = C::Project(lens, guide->world_, *active.goal_);
    auto  pole   = C::Project(lens, guide->world_, *active.pole_);
    Require(
        goal && C::Pick(guide->bones_, 1, true, lens, guide->world_, *goal).part_ == C::GOAL,
        "Target hit");
    Require(
        pole && C::Pick(guide->bones_, 1, true, lens, guide->world_, *pole).part_ == C::POLE,
        "Pole hit");
    auto image = [&]() {
        return renderer.RenderToImage(N::SceneView(overlay, camera), {320, 320});
    };
    auto ik = image().pixels_;
    C    goalHandle;
    goalHandle.head_ = *active.goal_;
    int axesHit      = 0;
    for (auto arrow : goalHandle.Arrows(lens, guide->world_)) {
        if (arrow.pixels_per_unit_ &&
            C::Pick(guide->bones_, 1, true, lens, guide->world_, *goal + arrow.direction_ * 52.f)
                    .part_ == C::ARROW) {
            ++axesHit;
        }
    }
    Require(axesHit >= 2, "Axis movement on IK controls");
    auto arcs = active.Rings(lens, guide->world_);
    for (const auto& arc : arcs) {
        for (auto d : arc.points_) {
            auto pick = C::Pick(guide->bones_, 1, true, lens, guide->world_, *p + glm::vec2(d));
            Require(pick.part_ != C::RING, "IK hides rotation handles from picking");
        }
    }
    active.goal_.reset();
    active.pole_.reset();
    active.connected_ = true;
    Require(active.Resolve(Tool::MOVE) == Tool::ROTATE, "Connected G switches to R");
    auto handles = active.ScaleHandles(lens, guide->world_);
    auto scale = C::Pick(guide->bones_, 1, true, lens, guide->world_, *p + handles[1], Tool::SCALE);
    Require(scale.part_ == C::SCALE_HANDLE && scale.axis_ == 1, "Local Y handle wins over joint");
    C::Arc sample{};
    sample.points_[0] = sample.points_[1] = {28, 0, -.5f};
    Require(!sample.Visible(1), "Rear ring segment hidden");
    sample.points_[0] = sample.points_[1] = {4, 3, .9f};
    Require(!sample.Visible(1), "Keep ring away from the joint");
    sample.points_[0] = sample.points_[1] = {28, 0, .5f};
    Require(sample.Visible(1), "Front ring segment visible");
    for (int axis = 0; axis < 3; ++axis) {
        bool reachable = false;
        for (size_t n = 1; n < arcs[axis].points_.size(); ++n) {
            if (!arcs[axis].Visible(n)) {
                continue;
            }
            const auto d = .5f * (arcs[axis].points_[n - 1] + arcs[axis].points_[n]);
            auto pick    = C::Pick(guide->bones_, 1, true, lens, guide->world_, *p + glm::vec2(d));
            if (pick.part_ == C::RING && pick.axis_ == axis) {
                reachable = true;
                break;
            }
        }
        Require(reachable, "Reachable rotation ring");
    }
    active.connected_ = false;
    auto arrows       = active.Arrows(lens, guide->world_);
    int  reached      = 0;
    for (int axis = 0; axis < 3; ++axis) {
        if (!arrows[axis].pixels_per_unit_) {
            continue;
        }
        auto drag = C::Pick(
            guide->bones_,
            1,
            true,
            lens,
            guide->world_,
            *p + arrows[axis].direction_ * 52.f,
            Tool::MOVE);
        reached += drag.part_ == C::ARROW && drag.axis_ == axis;
    }
    Require(reached >= 2, "Planar translation handles");
    auto travel = C::Travel(lens, guide->world_, {0, 0, 0}, {16, -8});
    auto to     = C::Project(lens, guide->world_, travel);
    Require(to && glm::distance(*to, *p + glm::vec2(16, -8)) < .01, "Travel");
    auto ray = C::LocalRay(lens, guide->world_, *to);
    Require(glm::length(glm::cross(travel - ray.origin_, ray.direction_)) < 1e-5, "Paint ray");
    auto pixels = image().pixels_;
    Require(ik != pixels, "Switch between IK and FK overlays");
    active.widget_ = true;
    auto outline   = image().pixels_;
    Require(outline != pixels, "Animator controls replace bones");
    auto stretch =
        C::Pick(guide->bones_, 1, true, lens, guide->world_, *p + handles[1], Tool::ROTATE);
    Require(
        stretch.part_ == C::SCALE_HANDLE && stretch.axis_ == 1, "Stretch without changing tools");
    auto screen =
        C::Pick(guide->bones_, 1, true, lens, guide->world_, *p + glm::vec2(-C::kViewRadius, 0));
    Require(screen.part_ == C::VIEW_RING, "View rotation outside the local rings");
    active.hidden_ = true;
    Require(
        C::Pick(guide->bones_, 1, true, lens, guide->world_, *p + handles[1]).index_ != 1 &&
            image().pixels_ != outline,
        "Hidden controls excluded from drawing and picking");
    active.hidden_ = active.widget_ = false;
    auto path                       = std::make_shared<N::MotionGuide>();
    path->time_                     = 1;
    path->path_                     = {
        {{-.45f, .25f, 0}, 0,  true},
        { {.15f, .38f, 0}, 1, false},
        { {.43f, .16f, 0}, 2,  true}
    };
    path->past_ = {
        {{0, 0, 0}, {-.45f, .25f, 0}, true}
    };
    guide->motion_ = path;
    auto review    = image().pixels_;
    Require(review != pixels, "Motion path and adjacent poses");
    guide->blend_ = .4f;
    Require(image().pixels_ != review, "Breakdown HUD");
    guide->motion_.reset();
    guide->blend_.reset();
    Require(image().pixels_ == pixels, "No residual motion overlays");
    int coverage = 0;
    for (size_t i = 3; i < pixels.size(); i += 4) {
        coverage += pixels[i] > 20;
    }
    Require(coverage > 160 && coverage < 15000, "Bone coverage");
    guide->hover_ = {1, C::RING, *p, 2};
    Require(image().pixels_ != pixels, "Hovered rotation arc");
    guide->hover_ = {};
    guide->tool_  = Tool::SCALE;
    Require(image().pixels_ != pixels, "Scale gizmo");
    guide->tool_ = Tool::MOVE;
    Require(image().pixels_ != pixels, "Move gizmo");
    guide->stick_ = true;
    guide->axes_  = true;
    Require(image().pixels_ != pixels, "Stick and axes");
    guide->pose_     = false;
    guide->painting_ = true;
    guide->cursor_   = {100, 100};
    guide->radius_   = 31;
    Require(image().pixels_ != pixels, "Brush overlay");
}
}

int main(int argc, char** argv) {
    try {
        Rig();
        if (argc > 1 && std::string_view(argv[1]) == "model") {
            return 0;
        }
        N::IsolatedOptions options;
        if (argc > 1) {
            std::string_view name = argv[1];
            if (name == "metal") {
                options.backend_ = N::Backend::METAL;
            } else if (name == "vulkan") {
                options.backend_ = N::Backend::VULKAN;
            } else if (name == "gles") {
                options.backend_ = N::Backend::GLES;
            } else if (name == "d3d12") {
                options.backend_ = N::Backend::D3D12;
            } else {
                throw std::runtime_error("Invalid backend");
            }
        }
        N::Isolated renderer(320, 320, options);
        Require(argc < 2 || renderer.GetBackend() == options.backend_, "Unexpected fallback");
        Draw(renderer, N::PerspectiveCamera());
        Draw(renderer, N::OrthographicCamera());
        std::cout << "Rig editor, archive, brush and guide tests passed on backend "
                  << int(renderer.GetBackend()) << '\n';
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
