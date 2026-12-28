/**
 * @file rig-editor.cc
 * @brief Rig transactions, animation sampling and isolated, indexed surface previews.
 */
#include "rig-editor.h"
#include "rig-rest.h"
#include "rig-islands.h"
#include "soup/doctor/doctor.h"
#include "rig-motion.h"
#include <numeric>
#include "soup/soup.h"
#include "tessellate.h"
#include "world-geometry.h"
#include "topology.h"
#include "components/nerion/scene/geometry.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <cctype>
#include <chrono>
#include <atomic>

namespace XOS::Sr3d::Detail {
namespace {
namespace R    = TS::Rig;
using Op       = RigOp;
using Control  = Nerion::BoneControl;
using Tool     = Control::Tool;
using Skeleton = std::vector<R::Bone>;

struct Structure {
    Skeleton                        bones_;
    int                             selected_ = 0;
    std::shared_ptr<R::Session>     binding_;
    R::Snapshot                     state_;
    std::shared_ptr<const RigClips> clips_;
    int                             end_, fps_, interpolation_;
    bool                            loop_;
    RigRest                         rest_;
    std::vector<int>                group_;
    RigStage                        stage_;
    std::vector<int>                modified_;
    RigSource                       source_;
    int                             strip_ = 0, lo_ = 0, hi_ = -1, recovery_ = -1;
};

Control::Style ResolveStyle(Control::Style style, std::string name, bool root) {
    using Form = Control::Form;
    for (char& ch : name) {
        ch = char(std::tolower(static_cast<unsigned char>(ch)));
    }
    auto has = [&](std::string_view word) { return name.find(word) != std::string::npos; };
    if (style.form_ == Form::AUTO) {
        if (has("head") || has("头部") || has("頭部")) {
            style.form_ = Form::HEAD;
        } else if (has("hand") || has("wrist") || has("手掌") || has("手腕")) {
            style.form_ = Form::HAND;
        } else if (has("foot") || has("ankle") || has("脚") || has("腳")) {
            style.form_ = Form::FOOT;
        } else if (has("hip") || has("pelvis") || has("骨盆")) {
            style.form_ = Form::PELVIS;
        } else if (has("chest") || has("胸")) {
            style.form_ = Form::CHEST;
        } else {
            style.form_ = root ? Form::MASTER : Form::LIMB;
        }
    }
    if (!style.group_) {
        if (style.form_ == Form::HEAD || has("eye") || has("眼") || has("jaw")) {
            style.group_ = 2;
        } else if (
            style.form_ == Form::HAND || has("arm") || has("臂") || has("指") || has("finger")) {
            style.group_ = 3;
        } else if (
            style.form_ == Form::FOOT || has("leg") || has("thigh") || has("shin") || has("腿")) {
            style.group_ = 4;
        } else {
            style.group_ = 1;
        }
    }
    return style;
}

int Side(const std::string& name) {
    if (name.size() <= 2 ||
        std::string_view("._- ").find(name[name.size() - 2]) == std::string_view::npos) {
        return 0;
    }
    char c = name.back();
    return c == 'L' || c == 'l' ? -1 : c == 'R' || c == 'r' ? 1 : 0;
}

std::string Counterpart(std::string name) {
    switch (Side(name)) {
    case -1: name.back() = name.back() == 'L' ? 'R' : 'r'; break;
    case 1:  name.back() = name.back() == 'R' ? 'L' : 'l'; break;
    }
    return name;
}

void Reflect(R::Pose& p) {
    p.translation_.x *= -1;
    p.rotation_.y *= -1;
    p.rotation_.z *= -1;
    if (p.quaternion_) {
        p.quaternion_->y *= -1;
        p.quaternion_->z *= -1;
    }
}

Nerion::Color Heat(float w) {
    constexpr glm::vec3 stops[] = {
        {.012, .036,  .19},
        { .02,  .33,  .96},
        {   0,  .88,  .51},
        {   1,  .74, .035},
        { .96, .045, .022}
    };
    float x = 4 * std::clamp(w, 0.f, 1.f);
    int   i = std::min(3, int(x));
    auto  c = glm::mix(stops[i], stops[i + 1], x - i);
    return {c.r, c.g, c.b, 1};
}

bool Valid(const Skeleton& bones) {
    return std::ranges::all_of(
        bones, [](const auto& b) { return glm::distance(b.head_, b.tail_) > 1e-7; });
}

void Joint(Skeleton& bones, int id, bool tail, glm::dvec3 value) {
    auto& b      = bones[id];
    auto  parent = tail ? uint32_t(id) : b.parent_;
    if (!tail && !RigConnected(bones, id)) {
        b.head_ = value;
        return;
    }
    auto prior          = bones[parent].tail_;
    bones[parent].tail_ = value;
    for (auto& child : bones) {
        if (!child.keep_offset_ && child.parent_ == parent && child.head_ == prior) {
            child.head_ = value;
        }
    }
}
}

struct RigEditor::Draft {
    std::shared_ptr<const Cage>        cage;
    bool                               smooth = false;
    std::shared_ptr<const std::string> saved;
    std::vector<uint32_t>              indices;
    RigView                            v;
    Skeleton                           bones;
    std::vector<Structure>             undo, redo;
    std::shared_ptr<R::Session>        s;
    bool                               valid = false, dirty = true, stroke = false, drag = false;
    std::shared_ptr<const TS::Soup>    last;
    Skeleton                           before;
    std::optional<int>                 extruding;
    std::shared_ptr<const RigClips>    clips = std::make_shared<RigClips>();
    R::Snapshot                        pressed;

    Tool tool     = Tool::MOVE;
    bool moveGoal = false, edited = false;
    int  previewOrigin = 0;
    bool recoverOnSeek = false;
    int  targetOwner   = -1;

    struct Pair {
        int         index;
        R::Pose     pose;
        R::IKTarget goal;
    };

    std::map<int, Pair> partners;
    std::vector<int>    keyed;

    void Modified(int index) {
        if (std::ranges::find(v.modified_, index) == v.modified_.end()) {
            v.modified_.push_back(index);
        }
    }

    R::IKTarget                                   goal;
    Control::Part                                 part = Control::NONE;
    std::set<int>                                 keys;
    std::shared_ptr<const R::Track>               graphSource;
    int                                           graphIndex = -1;
    RigRest                                       rest;
    RigMotion                                     motion;
    RigTween                                      tween;
    std::map<std::string, R::Pose>                clipboard;
    std::map<int, std::pair<R::Pose, glm::dmat3>> origins;
    std::vector<int>                              oldGroup;

    struct CopiedTrack {
        R::Track                              pose;
        R::IKTrack                            goals;
        R::Follow::Track                      strengths;
        std::optional<R::Follow>              follow;
        std::optional<R::AnimationClip::Goal> ik;
    };

    std::map<int, CopiedTrack> copied;
    Skeleton                   copiedBones;

    void Clipboard(const RigRequest& q) {
        if (!s || !v.Posing() || v.Sequence() || !v.tracks_) {
            return;
        }
        auto clip = s->CaptureClip();
        if (q.op_ == Op::COPY_KEYS) {
            if (q.selection_.empty()) {
                return;
            }
            int first =
                std::ranges::min_element(q.selection_, {}, &std::pair<int, int>::second)->second;
            std::map<int, CopiedTrack> buffer;
            for (auto [index, frame] : q.selection_) {
                if (unsigned(index) >= bones.size() ||
                    !std::ranges::binary_search(v.tracks_->at(index), frame)) {
                    return;
                }
                auto& track = buffer[index];
                auto& keys  = *clip.keys_[index];
                if (auto it = keys.find(frame); it != keys.end()) {
                    track.pose[frame - first] = it->second;
                }
                if (auto it = clip.follows_.find(index); it != clip.follows_.end()) {
                    auto& values = *it->second.keys_;
                    if (auto k = values.find(frame); k != values.end()) {
                        track.strengths[frame - first] = k->second;
                        track.follow                   = it->second;
                        track.follow->keys_.reset();
                    }
                }
                if (auto it = clip.goals_.find(index);
                    it != clip.goals_.end() && it->second.keys_) {
                    auto& goals = *it->second.keys_;
                    if (auto key = goals.find(frame); key != goals.end()) {
                        track.goals[frame - first] = key->second;
                        track.ik                   = it->second;
                        track.ik->keys_.reset();
                    }
                }
            }
            copied         = std::move(buffer);
            copiedBones    = bones;
            v.keys_copied_ = true;
            return;
        }
        if (copied.empty()) {
            return;
        }
        // The clipboard is local to this rig. Never paste onto reordered bones.
        if (bones.size() != copiedBones.size() ||
            !std::ranges::equal(bones, copiedBones, [](auto& a, auto& b) {
                return a.name_ == b.name_ && a.parent_ == b.parent_ &&
                       a.keep_offset_ == b.keep_offset_ && a.head_ == b.head_ &&
                       a.tail_ == b.tail_ && a.roll_ == b.roll_;
            })) {
            v.status_ = "@rigKeepFailed";
            return;
        }
        int                           end = v.end_;
        std::set<std::pair<int, int>> inserted;
        for (auto& [index, src] : copied) {
            auto merge = [&](auto& dest, auto& from) {
                auto next = std::make_shared<std::decay_t<decltype(from)>>(
                    dest ? *dest : std::decay_t<decltype(from)>{});
                for (auto& [offset, key] : from) {
                    int at = v.frame_ + int(offset);
                    if (at > 10000 || std::ranges::binary_search(v.tracks_->at(index), at)) {
                        v.status_ = at > 10000 ? "@rigInvalid" : "@timeConflict";
                        return false;
                    }
                    (*next)[at] = key;
                    end         = std::max(end, at);
                    inserted.emplace(index, at);
                }
                dest = next;
                return true;
            };
            if (!merge(clip.keys_[index], src.pose)) {
                return;
            }
            if (src.follow) {
                auto [it, fresh] = clip.follows_.try_emplace(index, *src.follow);
                if (!fresh && (it->second.target_ != src.follow->target_ ||
                               it->second.mode_ != src.follow->mode_)) {
                    v.status_ = "@rigLinkConflict";
                    return;
                }
                if (!merge(it->second.keys_, src.strengths)) {
                    return;
                }
            }
            if (src.ik) {
                auto [it, fresh] = clip.goals_.try_emplace(index, *src.ik);
                if (!fresh && it->second.constraint_.root_ != src.ik->constraint_.root_) {
                    v.status_ = "@rigIKFail";
                    return;
                }
                if (!merge(it->second.keys_, src.goals)) {
                    return;
                }
            }
        }
        if (inserted.empty()) {
            return;
        }
        Transaction([&] { return Accept(s->SetClip(clip)) && Accept(s->SetFrame(v.frame_)); });
        if (v.status_.empty()) {
            v.end_    = end;
            v.pasted_ = std::make_shared<const std::vector<std::pair<int, int>>>(
                inserted.begin(), inserted.end());
        }
    }

    void Select(int index) {
        v.active_      = index;
        v.selected_    = {index};
        v.joint_       = Control::SHAFT;
        v.parent_menu_ = false;
    }

    void Group(const RigRequest& q) {
        if (v.Painting()) {
            return;
        }
        std::vector<int> ids;
        if (q.op_ == Op::SELECT_ALL) {
            for (int i = 0; i < int(bones.size()); ++i) {
                ids.push_back(i);
            }
        } else if (q.op_ == Op::SELECT_CHAIN) {
            int root = id();
            while (RigConnected(bones, root)) {
                root = bones[root].parent_;
            }
            for (int i = root; i < int(bones.size()); ++i) {
                int a = i;
                while (a > root && RigConnected(bones, a)) {
                    a = bones[a].parent_;
                }
                if (a == root) {
                    ids.push_back(i);
                }
            }
        } else if (q.op_ == Op::SELECT_PARENT || q.op_ == Op::SELECT_CHILD) {
            int dest = -1;
            if (q.op_ == Op::SELECT_PARENT && bones[id()].parent_ != R::kNoBone) {
                dest = bones[id()].parent_;
            }
            if (q.op_ == Op::SELECT_CHILD) {
                for (int i = id() + 1; i < int(bones.size()); ++i) {
                    if (bones[i].parent_ == unsigned(id())) {
                        dest = i;
                        break;
                    }
                }
            }
            if (dest < 0) {
                return;
            }
            ids.push_back(dest);
        } else {
            for (auto [i, unused] : q.selection_) {
                if (unsigned(i) < bones.size()) {
                    ids.push_back(i);
                }
            }
        }
        if (ids.empty()) {
            return;
        }
        auto selected = q.modifier_ ? v.selected_ : std::vector<int>{};
        for (int i : ids) {
            auto it = std::ranges::find(selected, i);
            if (it != selected.end()) {
                if (q.modifier_ == 2 && selected.size() > 1) {
                    selected.erase(it);
                }
            } else {
                selected.push_back(i);
            }
        }
        if (!selected.empty()) {
            Select(selected.back());
            v.selected_ = std::move(selected);
        }
    }

    void Suspend() {
        rest.original_ = s->TakeSnapshot();
        rest.session_  = s;
        rest.source_.resize(bones.size());
        std::iota(rest.source_.begin(), rest.source_.end(), 0);
        clips = Capture();
        s.reset();
        v.stage_ = RigStage::STRUCTURE;
        dirty    = true;
    }

    bool Resume() {
        if (!rest.original_) {
            return false;
        }
        auto next    = std::make_shared<RigClips>(*clips);
        auto binding = rest.Restore(bones, *next, pieceEnds);
        if (!binding) {
            v.status_ = "@rigKeepFailed";
            return false;
        }
        next->controls_.clear();
        for (auto j : rest.source_) {
            next->controls_.push_back(
                j < clips->controls_.size() ? clips->controls_[j] : Control::Style{});
        }
        // Restore the dirty markers by source index if bones were reordered.
        for (auto& action : next->items_) {
            std::vector<int> ids;
            for (int i = 0; i < int(rest.source_.size()); ++i) {
                if (std::ranges::find(action.modified_, int(rest.source_[i])) !=
                    action.modified_.end()) {
                    ids.push_back(i);
                }
            }
            action.modified_ = std::move(ids);
        }
        clips = next;
        s     = std::move(binding);
        rest  = {};
        LoadSettings();
        dirty = true;
        return true;
    }

    int id() const {
        return v.active_;
    }

    Structure Save(R::Snapshot state) const {
        return {
            s ? Skeleton{} : bones,
            id(),
            s,
            std::move(state),
            clips,
            v.end_,
            v.fps_,
            v.interpolation_,
            v.loop_,
            rest,
            v.selected_,
            v.stage_,
            v.modified_,
            v.source_,
            v.strip_,
            v.preview_start_,
            v.preview_end_};
    }

    void Remember(Structure item) {
        if (undo.size() >= 64) {
            undo.erase(undo.begin());
        }
        undo.push_back(std::move(item));
        redo.clear();
    }

    void Push(const Skeleton& old) {
        auto item = Save(s ? s->TakeSnapshot() : nullptr);
        if (!s) {
            item.bones_ = old;
        }
        Remember(std::move(item));
    }

    void LoadSettings() {
        targetOwner      = -1;
        v.pick_target_   = false;
        v.clip_          = clips->active_;
        const auto& item = clips->items_[v.clip_];
        v.strips_        = item.strips_;
        v.modified_      = item.modified_;
        v.solo_          = -1;
        for (int i = 0; i < int(v.strips_.size()); ++i) {
            if (v.strips_[i].solo_) {
                v.solo_ = i;
            }
        }
        v.strip_ = std::clamp(v.strip_, 0, std::max(0, int(v.strips_.size()) - 1));
        if (v.Sequence()) {
            v.graph_ = false;
        }
        v.sequences_.clear();
        for (auto& clip : clips->items_) {
            v.sequences_.push_back(!clip.strips_.empty());
        }
        v.end_           = item.end_;
        v.fps_           = item.fps_;
        v.loop_          = item.loop_;
        v.interpolation_ = item.interpolation_;
        v.preview_end_   = -1;
        v.preview_start_ = 0;
        v.tracks_.reset();
        auto names = std::make_shared<std::vector<std::string>>();
        for (const auto& action : clips->items_) {
            names->push_back(action.name_);
        }
        v.clips_ = std::move(names);
    }

    std::shared_ptr<RigClips> Capture() const {
        auto  next          = std::make_shared<RigClips>(*clips);
        auto& item          = next->items_[next->active_];
        item.modified_      = v.modified_;
        item.end_           = v.end_;
        item.fps_           = v.fps_;
        item.loop_          = v.loop_;
        item.interpolation_ = v.interpolation_;
        item.data_          = std::make_shared<const R::AnimationClip>(s->CaptureClip());
        return next;
    }

    bool Accept(R::Result r) {
        if (r) {
            return true;
        }
        v.playing_ = false;
        switch (r.status_) {
        case R::Status::NO_MATCH:      v.status_ = "@rigNoMatch"; break;
        case R::Status::UNSAFE_MESH:   v.status_ = s ? "@rigUnsafe" : "@rigRepair"; break;
        case R::Status::LOCKED:        v.status_ = "@rigLockHint"; break;
        case R::Status::UNREACHABLE:
        case R::Status::NOT_CONVERGED: v.status_ = "@rigIKFail"; break;
        default:                       v.status_ = "@rigInvalid";
        }
        return false;
    }

    std::vector<RigPart>     parts;
    std::vector<glm::mat4>   toLocal;
    std::optional<glm::mat4> playbackLocal;
    uint64_t                 group = 0;

    bool Compose() {
        if (parts.size() < 2 || parts.size() > 4096) {
            return false;
        }
        auto                   combined = std::make_shared<Cage>();
        const auto             world    = parts.front().world_;
        std::vector<RigMember> members;
        for (const auto& part : parts) {
            if (!part.cage_ || part.cage_->points_.empty() || part.cage_->offsets_.size() < 2 ||
                part.cage_->corners_.size() + combined->corners_.size() > UINT32_MAX ||
                part.cage_->points_.size() + combined->points_.size() > UINT32_MAX ||
                !(std::abs(glm::determinant(part.world_)) > 1.e-15f) ||
                bool(part.saved_) != bool(parts.front().saved_)) {
                return false;
            }
            auto local = toLocal.empty()
                             ? glm::mat4(1)
                             : glm::mat4(glm::inverse(glm::dmat4(part.world_)) * glm::dmat4(world));
            for (int i = 0; i < 4; ++i) {
                local[i][3] = i == 3 ? 1.f : 0.f;
            }
            if (!(glm::determinant(local) > 0) || !std::isfinite(glm::determinant(local))) {
                return false;
            }
            if (part.saved_) {
                auto member = RigMembership(*part.saved_);
                if (!member || member->vertices_ != part.cage_->points_.size()) {
                    return false;
                }
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        if (!(std::abs(local[i][j] - member->to_local_[i][j]) <=
                              1.e-4f * std::max(1.f, std::abs(local[i][j])))) {
                            return false;
                        }
                    }
                }
                local = member->to_local_;
                members.push_back(*member);
            }
            toLocal.push_back(local);
            auto       relative = glm::inverse(local);
            const auto start = combined->points_.size(), first = combined->corners_.size();
            for (auto p : part.cage_->points_) {
                combined->points_.emplace_back(relative * glm::vec4(p, 1));
            }
            for (auto i : part.cage_->corners_) {
                if (i >= part.cage_->points_.size()) {
                    return false;
                }
                combined->corners_.push_back(start + i);
            }
            for (size_t i = 1; i < part.cage_->offsets_.size(); ++i) {
                combined->offsets_.push_back(first + part.cage_->offsets_[i]);
            }
            pieceEnds.push_back(combined->points_.size());
            v.members_.push_back(part.index_);
        }
        if (!members.empty()) {
            group = members.front().group_;
            saved = JoinRig(members);
            if (!saved) {
                return false;
            }
        } else {
            static std::atomic<uint64_t> serial{
                uint64_t(std::chrono::system_clock::now().time_since_epoch().count())};
            group = ++serial;
        }
        cage = std::move(combined);
        return true;
    }

    void Open() {
        if (!parts.empty() && !Compose()) {
            v.status_ = "@rigGroupError";
            return;
        }
        if (!cage || cage->points_.empty()) {
            v.status_ = "@rigRepair";
            return;
        }
        if (saved) {
            if (auto member = RigMembership(*saved)) {
                playbackLocal = member->to_local_;
            }
            auto rest    = std::make_shared<Cage>(*cage);
            auto session = std::make_shared<R::Session>();
            auto loaded  = std::make_shared<RigClips>();
            if (!DecodeRig(*saved, *rest, *session, *loaded, pieceEnds)) {
                v.status_ = "@rigReadError";
                return;
            }
            clips = std::move(loaded);
            LoadSettings();
            cage = rest;
            s    = session;
            s->SetPlaybackCache(32u << 20);
            bones.assign(s->Bones().begin(), s->Bones().end());
            v.stage_ = RigStage::POSE;
        } else {
            auto lo = cage->points_.front(), hi = lo;
            for (auto p : cage->points_) {
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
            }
            auto size = hi - lo;
            int  axis = 2;
            if (size.y > size[axis]) {
                axis = 1;
            }
            if (size.x > size[axis]) {
                axis = 0;
            }
            glm::dvec3 step(0);
            step[axis]   = size[axis] * .28;
            glm::dvec3 p = glm::dvec3(lo + hi) * .5 - step * 1.5;
            for (int i = 0; i < 3; ++i) {
                bones.push_back(
                    {"Bone.00" + std::to_string(i + 1),
                     p,
                     p + step,
                     i ? uint32_t(i - 1) : R::kNoBone});
                p += step;
            }
        }
        TS::SoupTrianglesIndicesContainer t;
        if (!Tessellate(*cage, t) || !t.Indices().Count()) {
            v.status_ = "@rigRepair";
            return;
        }
        indices.assign(t.Indices().Data(), t.Indices().Data() + t.Indices().Count());
        v.vertices_ = cage->points_.size();
        valid       = true;
    }

    // Pose tests are disposable. The real session owns history and the action.
    // Reuse immutable weight pages across brush samples and only commit a
    // completed stroke, never the test rotation or its IK evaluation.
    std::shared_ptr<R::Session> trial;
    R::Snapshot                 trialBase;
    std::array<int, 3>          trialKey{};

    R::Session& PaintSession() {
        return trial ? *trial : *s;
    }

    std::vector<R::Weights> Rows(const R::Session& src) const {
        std::vector<R::Weights> rows(cage->points_.size());
        for (uint32_t i = 0; i < rows.size(); ++i) {
            auto row = src.GetWeights(i);
            rows[i].assign(row.begin(), row.end());
        }
        return rows;
    }

    std::shared_ptr<const Cage> isolated;
    std::vector<uint32_t>       isolatedIndices;
    int                         trialPart = -1;

    size_t PieceStart() const {
        return v.paint_part_ <= 0 ? 0 : pieceEnds[v.paint_part_ - 1];
    }

    size_t PieceEnd() const {
        return v.paint_part_ < 0 ? cage->points_.size() : pieceEnds[v.paint_part_];
    }

    const std::vector<uint32_t>& PaintIndices() const {
        return isolated ? isolatedIndices : indices;
    }

    bool CommitStroke() {
        if (!isolated) {
            return Accept(s->SetWeights(Rows(*trial)));
        }
        auto rows = Rows(*s);
        for (auto i = PieceStart(); i < PieceEnd(); ++i) {
            auto w = trial->GetWeights(uint32_t(i - PieceStart()));
            rows[i].assign(w.begin(), w.end());
        }
        return Accept(s->SetWeights(rows));
    }

    bool IsolatePart() {
        const auto start = PieceStart(), end = PieceEnd();
        auto       subset = std::make_shared<Cage>(*parts[v.paint_part_].cage_);
        subset->points_.assign(cage->points_.begin() + start, cage->points_.begin() + end);
        subset->channels_.reset();
        std::vector<R::Weights> rows(end - start);
        for (auto i = start; i < end; ++i) {
            auto row = s->GetWeights(uint32_t(i));
            rows[i - start].assign(row.begin(), row.end());
        }
        auto target = std::make_shared<R::Session>();
        if (!Accept(target->Bind(SoupFrom(*subset), bones, rows)) || !Accept(target->BeginEdit()) ||
            !Accept(target->SetSkinning(s->GetSkinning())) ||
            !Accept(target->SetClip(s->CaptureClip()))) {
            return false;
        }
        for (uint32_t i = 0; i < bones.size(); ++i) {
            if (s->IsLocked(i) && !Accept(target->Lock(i, true))) {
                return false;
            }
        }
        if (!Accept(target->EndEdit())) {
            return false;
        }
        isolatedIndices.clear();
        for (auto i : indices) {
            if (i >= start && i < end) {
                isolatedIndices.push_back(i - start);
            }
        }
        isolated = std::move(subset);
        trial    = std::move(target);
        return true;
    }

    void ResetTrial() {
        if (trial) {
            dirty = true;
        }
        trial.reset();
        trialBase.reset();
        isolated.reset();
        isolatedIndices.clear();
        trialPart = -1;
    }

    void UpdateTrial() {
        if (!s || !v.Painting()) {
            v.paint_part_ = -1;
            v.bend_       = 0;
        }
        if (!v.bend_ || unsigned(v.bend_bone_) >= bones.size()) {
            v.bend_bone_ = -1;
            v.bend_      = 0;
        }
        if (trialPart != v.paint_part_) {
            ResetTrial();
            v.sample_vertex_ = -1;
        }
        if (v.paint_part_ < 0 && !v.bend_) {
            ResetTrial();
            return;
        }
        const std::array key{v.bend_bone_, v.bend_axis_, v.bend_};
        if (trial && trialBase == s->TakeSnapshot() && trialKey == key) {
            return;
        }
        dirty = true;
        if (v.paint_part_ >= 0) {
            if (!IsolatePart()) {
                v.paint_part_ = -1;
                ResetTrial();
                UpdateTrial();
                return;
            }
        } else {
            if (!trial) {
                trial = std::make_shared<R::Session>();
            }
            if ((!trialBase &&
                 !Accept(trial->BindObjects(*s->Rest(), pieceEnds, bones, Rows(*s)))) ||
                !Accept(trial->Rollback(s->TakeSnapshot()))) {
                v.bend_ = 0;
                ResetTrial();
                UpdateTrial();
                return;
            }
        }
        if (v.bend_) {
            auto       p = *s->GetPose(v.bend_bone_);
            glm::dvec3 axis(0.);
            axis[v.bend_axis_] = 1;
            p.quaternion_      = glm::normalize(
                p.quaternion_.value_or(glm::dquat(p.rotation_)) *
                glm::angleAxis(glm::radians(double(v.bend_)), axis));
            if (!Accept(trial->SetPose(v.bend_bone_, p))) {
                v.bend_ = 0;
                UpdateTrial();
                return;
            }
        }
        (void)trial->RemoveOldestHistory(trial->UndoCount());
        trialBase = s->TakeSnapshot();
        trialPart = v.paint_part_;
        trialKey  = key;
    }

    void Surface() {
        auto mesh = s ? PaintSession().Preview() : nullptr;
        if (!dirty && last == mesh && v.preview_) {
            return;
        }
        last                              = mesh;
        dirty                             = false;
        std::span<const glm::vec3> points = cage->points_;
        if (mesh) {
            points = mesh->Vertices().View();
        }
        std::vector<Nerion::Vertex> verts(points.size());
        std::vector<Nerion::Color>  colors;
        if (v.Painting()) {
            colors.resize(points.size());
            v.influenced_ = 0;
            for (uint32_t i = 0; i < points.size(); ++i) {
                auto  row = PaintSession().GetWeights(i);
                float w   = 0;
                for (auto inf : row) {
                    if (inf.bone_ == uint32_t(id())) {
                        w = float(inf.weight_);
                        break;
                    }
                }
                if (w > 0) {
                    ++v.influenced_;
                }
                colors[i] = v.diagnostic_ ? (row.empty()      ? Nerion::Color{1, .03, .02}
                                             : row.size() > 4 ? Nerion::Color{1, .48, .01}
                                                              : Nerion::Color{.045, .11, .16})
                                          : Heat(w);
            }
            if (!stroke) {
                auto report   = PaintSession().InspectWeights(4);
                v.unweighted_ = report.unweighted_.size();
                v.excess_     = report.over_limit_.size();
                v.maximum_    = report.max_influences_;
                v.invalid_    = report.unnormalized_.size() + report.invalid_bones_.size() +
                             report.invalid_values_.size() + report.duplicates_.size();
                v.unused_.assign(report.unused_bones_.begin(), report.unused_bones_.end());
            }
        }
        auto lo = points.front(), hi = lo;
        for (size_t i = 0; i < points.size(); ++i) {
            auto p =
                playbackLocal ? glm::vec3(*playbackLocal * glm::vec4(points[i], 1)) : points[i];
            if (!i) {
                lo = hi = p;
            }
            lo                 = glm::min(lo, p);
            hi                 = glm::max(hi, p);
            verts[i].position_ = {p.x, p.y, p.z};
        }
        auto g = std::make_shared<Nerion::Geometry>(
            std::move(verts),
            std::vector<uint32_t>(PaintIndices()),
            std::vector<Nerion::SkinVertex>{},
            std::vector<Nerion::MorphTarget>{},
            std::vector<Nerion::Geometry::SecondaryUv>{},
            std::move(colors));
        g->ComputeVertexNormals();
        auto version      = std::make_shared<MeshVersion>();
        version->cage_    = isolated ? isolated : cage;
        version->display_ = g;
        version->center_  = (lo + hi) * .5f;
        auto span         = hi - lo;
        version->size_    = {span.x, span.y, span.z};
        version->smooth_  = true;
        v.preview_        = version;
    }

    void Describe() {
        v.bound_         = bool(s);
        v.editing_rest_  = bool(rest.original_);
        v.original_bone_ = rest.original_ && unsigned(id()) < rest.source_.size() &&
                           rest.source_[id()] != R::kNoBone;
        v.clipboard_ = !clipboard.empty();
        if (std::ranges::find(v.selected_, id()) == v.selected_.end()) {
            v.selected_ = {id()};
        }
        v.reconnected_ = s && clips->reconnected_;
        if (!s || !v.Posing() || v.Sequence()) {
            v.pick_target_ = v.design_ = false;
            targetOwner                = -1;
        }
        v.control_    = s && unsigned(id()) < clips->controls_.size() ? clips->controls_[id()]
                                                                      : Control::Style{};
        v.ik_enabled_ = s && s->GetIK(id()) && s->GetIK(id())->enabled_;
        const auto* f = s ? s->GetFollow(id()) : nullptr;
        v.drive_.clear();
        v.follow_key_      = f && f->keys_->contains(s->Frame());
        v.follow_strength_ = f ? int(std::lround(f->influence_ * 100)) : 100;
        if (targetOwner != id()) {
            v.target_      = f ? int(f->target_) : -1;
            v.pick_target_ = false;
            targetOwner    = id();
        }
        v.follow_ = f && int(f->target_) == v.target_ ? int(f->mode_) : -1;
        v.bones_.clear();
        v.names_.clear();
        v.leaf_    = true;
        v.undo_    = !undo.empty();
        v.recover_ = undo.empty() ? -1 : undo.back().recovery_;
        v.redo_    = !redo.empty();
        if (s && v.Posing() && !v.tracks_) {
            auto tracks = std::make_shared<RigLanes>(bones.size());
            for (size_t i = 0; i < bones.size(); ++i) {
                auto& lane = (*tracks)[i];
                for (auto& [f, _] : *s->GetKeys(i)) {
                    lane.push_back(int(f));
                }
                if (auto follow = s->GetFollow(i)) {
                    for (auto& [at, key] : *follow->keys_) {
                        lane.push_back(int(at));
                    }
                }
                if (auto goals = s->GetIKKeys(i); goals && !goals->empty()) {
                    for (auto& [f, _] : *goals) {
                        lane.push_back(int(f));
                    }
                }
                if (s->GetFollow(i) || s->GetIK(i)) {
                    std::ranges::sort(lane);
                    lane.erase(std::unique(lane.begin(), lane.end()), lane.end());
                }
            }
            v.tracks_ = std::move(tracks);
        }
        keys.clear();
        for (size_t i = 0; i < bones.size(); ++i) {
            auto& b = bones[i];
            v.names_.push_back(b.name_);
            auto& c      = v.bones_.emplace_back();
            c.parent_    = b.parent_ == R::kNoBone ? -1 : int(b.parent_);
            c.connected_ = RigConnected(bones, i);
            c.selected_  = std::ranges::find(v.selected_, int(i)) != v.selected_.end();
            c.configure_ = v.design_ && !v.transform_;
            c.widget_    = v.Posing() && !v.Sequence() && v.widgets_;
            c.hidden_    = v.Focused() && !c.selected_;
            c.side_      = Side(b.name_);
            if (c.parent_ == id()) {
                v.leaf_ = false;
            }
            if (s) {
                const auto style =
                    i < clips->controls_.size() ? clips->controls_[i] : Control::Style{};
                c.style_ = ResolveStyle(style, b.name_, c.parent_ < 0);
                if (auto link = s->GetFollow(i)) {
                    c.target_ = int(link->target_);
                }
                if (c.widget_ && !c.selected_ && (v.hidden_groups_ & (1 << c.style_.group_))) {
                    c.hidden_ = true;
                }
                auto& solved = PaintSession().EvaluatedBones()[i];
                c.head_      = solved.head_;
                c.tail_      = solved.tail_;
                for (int axis = 0; axis < 3; ++axis) {
                    c.basis_[axis] = glm::normalize(glm::vec3(solved.matrix_[axis]));
                }
                if (auto target = s->GetIKTarget(i);
                    target && s->GetIK(i)->enabled_ && target->influence_ > 0) {
                    c.goal_ = target->position_;
                    if (target->pole_) {
                        c.pole_ = *target->pole_;
                    }
                }
            } else {
                c.head_  = b.head_;
                c.tail_  = b.tail_;
                c.basis_ = Control::RestBasis(c.head_, c.tail_, float(b.roll_));
            }
        }
        auto& b   = bones[id()];
        v.length_ = glm::distance(b.head_, b.tail_);
        v.channels_.fill(0);
        if (s) {
            v.dual_      = s->GetSkinning() == R::Skinning::DUAL_QUATERNION;
            v.locked_    = s->IsLocked(id());
            v.frame_     = int(s->Frame());
            auto& p      = *s->GetPose(id());
            auto  rot    = p.quaternion_ ? glm::eulerAngles(*p.quaternion_) : p.rotation_;
            auto  target = s->GetIKTarget(id());
            v.ik_max_    = 1;
            if (target) {
                auto root = s->GetIK(id())->root_;
                for (auto joint = id(); RigConnected(bones, joint);) {
                    joint = bones[joint].parent_;
                    ++v.ik_max_;
                    if (joint == root) {
                        v.ik_length_ = v.ik_max_;
                    }
                }
                v.ik_influence_ = int(std::lround(target->influence_ * 100));
                if (target->pole_) {
                    for (int axis = 0; axis < 3; ++axis) {
                        v.channels_[12 + axis] = (*target->pole_)[axis];
                    }
                }
            }
            for (int a = 0; a < 3; ++a) {
                v.channels_[a]     = p.translation_[a];
                v.channels_[3 + a] = glm::degrees(rot[a]);
                v.channels_[6 + a] = p.scale_[a];
                if (target) {
                    v.channels_[9 + a] = target->position_[a];
                }
            }
            auto track = s->GetKeys(id());
            if (v.graph_ && (graphIndex != id() || graphSource != track)) {
                graphSource = track;
                graphIndex  = id();
                auto curves = std::make_shared<RigGraph>();
                for (auto& [time, key] : *track) {
                    for (int axis = 0; axis < 9; ++axis) {
                        auto h = key.Handle(axis);
                        if (!h.keyed_) {
                            continue;
                        }
                        auto unit = axis >= 3 && axis < 6 ? glm::degrees(1.) : 1.;
                        h.in_.y *= unit;
                        h.out_.y *= unit;
                        (*curves)[axis].push_back(
                            {int(time),
                             int(key.interpolation_),
                             unit * key.Channel(axis),
                             h.in_,
                             h.out_,
                             h.bezier_});
                    }
                }
                v.curves_ = curves;
            }
            if (auto it = track->find(v.frame_); it != track->end()) {
                v.interpolation_ = int(it->second.interpolation_);
            }
            for (auto& [f, _] : *track) {
                keys.insert(int(f));
            }
            if (f) {
                for (auto& [at, key] : *f->keys_) {
                    keys.insert(int(at));
                }
            }
            if (auto ik = s->GetIKKeys(id())) {
                for (auto& [at, target] : *ik) {
                    keys.insert(int(at));
                    const bool driven = target.influence_ > 0;
                    if (v.ik_enabled_ && (v.drive_.empty() || v.drive_.back().second != driven)) {
                        v.drive_.emplace_back(v.drive_.empty() ? 0 : int(at), driven);
                    }
                }
            }
        } else {
            for (int i = 0; i < 3; ++i) {
                v.channels_[i]     = b.head_[i];
                v.channels_[3 + i] = b.tail_[i];
            }
            v.channels_[6] = glm::degrees(b.roll_);
        }
        if (v.Sequence()) {
            keys.clear();
            for (auto& strip : v.strips_) {
                keys.insert(strip.start_);
                keys.insert(strip.End());
            }
        }
        v.keys_.assign(keys.begin(), keys.end());
        if (s) {
            motion.Describe(v, *s);
        } else {
            v.motion_.reset();
        }
    }

    void Apply() {
        if (!s) {
            v.status_ = "@rigBindFirst";
            return;
        }
        if (playbackLocal) {
            v.status_ = "@rigGroupError";
            return;
        }
        if (!parts.empty()) {
            auto      points = s->Preview()->Vertices().View();
            RigRanges ranges{pieceEnds, {}};
            auto      data = EncodeRig(*s, *Capture(), &ranges);
            std::vector<std::shared_ptr<const MeshVersion>> versions;
            size_t                                          start = 0;
            for (size_t i = 0; i < parts.size(); ++i) {
                auto posed = std::make_shared<Cage>(*parts[i].cage_);
                for (auto& p : posed->points_) {
                    p = glm::vec3(toLocal[i] * glm::vec4(points[start++], 1));
                }
                auto version = EvaluateMesh(posed, {.smooth_ = parts[i].smooth_});
                if (!version) {
                    v.status_ = "@rigUnsafe";
                    return;
                }
                auto final  = std::make_shared<MeshVersion>(*version);
                final->rig_ = SplitRig(*data, ranges, group, i, toLocal[i]);
                if (!final->rig_ || final->rig_->size() > (256u << 20)) {
                    v.status_ = "@rigInvalid";
                    return;
                }
                versions.push_back(std::move(final));
            }
            v.applied_ = std::move(versions);
            v.preview_ = v.applied_.front();
            return;
        }
        auto posed  = std::make_shared<Cage>(*cage);
        auto points = s->Preview()->Vertices().View();
        posed->points_.assign(points.begin(), points.end());
        auto version = EvaluateMesh(posed, {.smooth_ = smooth});
        if (!version) {
            v.status_ = "@rigUnsafe";
            return;
        }
        auto final  = std::make_shared<MeshVersion>(*version);
        final->rig_ = EncodeRig(*s, *Capture());
        if (final->rig_->size() > (256u << 20)) {
            v.status_ = "@rigInvalid";
            return;
        }
        v.preview_ = final;
    }

    void History(bool back) {
        auto& from = back ? undo : redo;
        auto& to   = back ? redo : undo;
        if (from.empty()) {
            return;
        }
        auto  current = Save(s ? s->TakeSnapshot() : nullptr);
        auto& next    = from.back();
        if (next.binding_ && next.binding_->TakeSnapshot() != next.state_) {
            if (!Accept(next.binding_->Rollback(next.state_))) {
                return;
            }
            (void)next.binding_->RemoveOldestHistory(next.binding_->UndoCount());
        }
        to.push_back(std::move(current));
        rest = next.rest_;
        s    = next.binding_;
        if (s) {
            bones.assign(s->Bones().begin(), s->Bones().end());
        } else {
            bones = std::move(next.bones_);
        }
        v.stage_ = next.stage_;
        Select(next.selected_);
        v.selected_ = next.group_;
        v.joint_    = Control::SHAFT;
        clips       = next.clips_;
        LoadSettings();
        v.source_        = next.source_;
        v.modified_      = next.modified_;
        v.strip_         = next.strip_;
        v.preview_start_ = next.lo_;
        v.preview_end_   = next.hi_;
        v.end_           = next.end_;
        v.fps_           = next.fps_;
        v.loop_          = next.loop_;
        v.interpolation_ = next.interpolation_;
        from.pop_back();
        dirty = true;
    }

    // Evaluate in timeline order. In an overlap the later strip fades in.
    // Outside the strips the rest pose is displayed, without baking source actions.
    bool Mix(const RigClips& list, int index, double frame, bool record) {
        const auto& action = list.items_[index];
        auto        output = std::make_shared<R::AnimationClip>();
        output->frame_     = frame;
        output->pose_.resize(bones.size());
        output->keys_.resize(bones.size(), std::make_shared<const R::Track>());
        auto solo = std::ranges::find(action.strips_, true, &RigStrip::solo_);
        std::vector<const RigStrip*> live;
        for (auto& strip : action.strips_) {
            if (!strip.muted_ && strip.influence_ &&
                (solo == action.strips_.end() || strip.solo_) && strip.start_ <= frame &&
                frame <= strip.End()) {
                live.push_back(&strip);
            }
        }
        // Base actions are composed first, then detail layers in chronological order.
        std::stable_sort(live.begin(), live.end(), [](auto a, auto b) {
            return a->additive_ != b->additive_ ? !a->additive_ : a->start_ < b->start_;
        });
        int previous = -1;
        for (auto strip : live) {
            const auto& source = list.items_[strip->source_];
            double      weight = strip->Weight(frame, previous);
            if (!strip->additive_) {
                previous = std::max(previous, strip->End());
            }
            if (weight <= 0) {
                continue;
            }
            std::vector<R::Pose> pose;
            if (!Accept(s->SampleAction(*source.data_, strip->Phase(frame) * source.end_, pose))) {
                return false;
            }
            for (size_t n = 0; n < pose.size(); ++n) {
                auto&       p        = output->pose_[n];
                const auto& q        = pose[n];
                auto        base     = p.quaternion_.value_or(glm::dquat(p.rotation_));
                auto        rotation = q.quaternion_.value_or(glm::dquat(q.rotation_));
                if (strip->additive_) {
                    p.translation_ += q.translation_ * weight;
                    p.scale_ *= glm::mix(glm::dvec3(1), q.scale_, weight);
                    p.quaternion_ =
                        glm::normalize(base * glm::slerp(glm::dquat(1, 0, 0, 0), rotation, weight));
                } else {
                    p.translation_ = glm::mix(p.translation_, q.translation_, weight);
                    p.scale_       = glm::mix(p.scale_, q.scale_, weight);
                    p.quaternion_  = glm::normalize(glm::slerp(base, rotation, weight));
                }
            }
        }
        if (!Accept(s->SetClip(*output))) {
            return false;
        }
        if (!record) {
            (void)s->RemoveOldestHistory(s->UndoCount());
        }
        return true;
    }

    void SequenceOp(const RigRequest& q) {
        if (!v.Posing()) {
            return;
        }
        if (q.op_ == Op::PICK_STRIP) {
            if (unsigned(q.index_) < v.strips_.size()) {
                v.strip_ = q.index_;
            }
            return;
        }
        if ((q.op_ == Op::SEQUENCE || q.op_ == Op::OPEN_SOURCE) && v.Sequence()) {
            const int selected = q.op_ == Op::SEQUENCE ? v.strip_ : q.index_;
            if (unsigned(selected) >= v.strips_.size()) {
                return;
            }
            const auto& strip = v.strips_[selected];
            const int   at    = q.op_ == Op::SEQUENCE ? v.frame_ : q.pivot_;
            const int local = int(std::round(strip.Phase(at) * clips->items_[strip.source_].end_));
            RigSource back{v.clip_, selected, at, v.preview_start_, v.preview_end_};
            EditClips({Op::OPEN_SOURCE, strip.source_, double(local)});
            if (!v.Sequence()) {
                v.source_ = back;
                // A detail action often drives just one hand. Expose its keys even
                // when a different control was selected in the full-body preview.
                const auto animated = [&](int i) {
                    auto goals = s->GetIKKeys(i);
                    return !s->GetKeys(i)->empty() || (goals && !goals->empty());
                };
                if (!animated(id())) {
                    for (int i = 0; i < int(bones.size()); ++i) {
                        if (animated(i)) {
                            Select(i);
                            break;
                        }
                    }
                }
            }
            return;
        }
        if (q.op_ == Op::RETURN_SEQUENCE && !v.Sequence() && v.source_.parent_ >= 0) {
            const auto back = v.source_;
            EditClips({Op::RETURN_SEQUENCE, back.parent_, double(back.time_)});
            if (v.Sequence()) {
                v.strip_         = back.strip_;
                v.preview_start_ = back.lo_;
                v.preview_end_   = back.hi_;
            }
            return;
        }
        auto   next     = Capture();
        int    selected = v.strip_;
        double at       = v.frame_;
        if (q.op_ == Op::SEQUENCE) {
            RigClip sequence;
            sequence.name_ = "NLA";
            int n          = 1;
            while (std::ranges::find(*v.clips_, sequence.name_) != v.clips_->end()) {
                sequence.name_ = "NLA." + std::to_string(n++);
            }
            sequence.fps_ = v.fps_;
            sequence.end_ = v.end_;
            sequence.strips_.push_back({v.clip_, 0, v.end_});
            next->active_ = int(next->items_.size());
            next->items_.push_back(std::move(sequence));
            selected = 0;
        } else if (!v.Sequence()) {
            return;
        }
        auto& item   = next->items_[next->active_];
        auto& strips = item.strips_;
        if (q.op_ == Op::APPEND_STRIP || q.op_ == Op::COPY_STRIP) {
            int source = q.op_ == Op::APPEND_STRIP ? q.index_ : strips[selected].source_;
            if (unsigned(source) >= next->items_.size() || !next->items_[source].strips_.empty() ||
                strips.size() >= 10000) {
                return;
            }
            const auto& clip = next->items_[source];
            int         length =
                q.op_ == Op::APPEND_STRIP
                            ? std::max(1, int(std::round(double(clip.end_) * item.fps_ / clip.fps_)))
                            : strips[selected].length_;
            if (item.end_ + length > 10000) {
                v.status_ = "@rigInvalid";
                return;
            }
            RigStrip added =
                q.op_ == Op::COPY_STRIP ? strips[selected] : RigStrip{source, 0, length};
            added.start_ = item.end_;
            added.solo_  = false;
            selected     = int(strips.size());
            strips.push_back(added);
            at = item.end_;
        }
        if (q.op_ == Op::EDIT_STRIP && unsigned(q.index_) < strips.size()) {
            selected = q.index_;
            if (q.pivot_ < 0 || q.pivot_ > 9999 ||
                !(q.value_ >= 1 && q.value_ <= 10000 - q.pivot_)) {
                return;
            }
            auto& strip        = strips[selected];
            strip.start_       = q.pivot_;
            const double ratio = q.value_ / strip.length_;
            strip.length_      = int(q.value_);
            strip.fade_in_  = std::clamp(int(std::round(strip.fade_in_ * ratio)), 0, strip.length_);
            strip.fade_out_ = std::clamp(
                int(std::round(strip.fade_out_ * ratio)), 0, strip.length_ - strip.fade_in_);
        }
        auto& current = strips[selected];
        if (q.op_ == Op::FIELD) {
            if (!std::isfinite(q.value_) || q.value_ < 0 || q.value_ > 10000) {
                return;
            }
            int n = int(std::round(q.value_));
            switch (q.index_) {
            case 26: current.influence_ = std::clamp(n, 0, 100); break;
            case 27: current.repeat_ = std::clamp(n, 1, 100); break;
            case 28: current.fade_in_ = std::min(n, current.length_ - current.fade_out_); break;
            case 29: current.fade_out_ = std::min(n, current.length_ - current.fade_in_); break;
            default: return;
            }
        }
        if (q.op_ == Op::STRIP_REVERSE) {
            current.reverse_ = !current.reverse_;
        }
        if (q.op_ == Op::STRIP_ADD) {
            current.additive_ = !current.additive_;
        }
        if (q.op_ == Op::STRIP_AUTO) {
            current.auto_blend_ = !current.auto_blend_;
        }
        if (q.op_ == Op::STRIP_SOLO) {
            bool enable = !current.solo_;
            for (auto& s : strips) {
                s.solo_ = false;
            }
            current.solo_  = enable;
            current.muted_ = false;
        }
        if (q.op_ == Op::MUTE_STRIP) {
            current.muted_ = !current.muted_;
            current.solo_  = false;
        }
        if (q.op_ == Op::REMOVE_STRIP) {
            if (strips.size() <= 1) {
                return;
            }
            strips.erase(strips.begin() + selected);
            selected = std::min(selected, int(strips.size()) - 1);
        }
        item.end_ = 0;
        for (auto& strip : strips) {
            item.end_ = std::max(item.end_, strip.End());
        }
        if (!Mix(*next, next->active_, std::min<double>(item.end_, at), true)) {
            return;
        }
        item.data_      = std::make_shared<const R::AnimationClip>(s->CaptureClip());
        const bool same = v.clip_ == next->active_;
        const int  lo = v.preview_start_, hi = v.preview_end_;
        clips     = next;
        v.strip_  = selected;
        v.source_ = {};
        LoadSettings();
        if (same && lo < v.end_ && hi > lo) {
            v.preview_start_ = lo;
            v.preview_end_   = std::min(hi, v.end_);
        }
    }

    // Only the active clip lives in the session. Inactive clips keep shared immutable tracks.
    void EditClips(const RigRequest& q) {
        if (!v.Posing()) {
            return;
        }
        int index = v.clip_;
        if (q.op_ == Op::SELECT_CLIP &&
            (unsigned(q.index_) >= clips->items_.size() || q.index_ == index)) {
            return;
        }
        if (q.op_ == Op::REMOVE_CLIP && clips->items_.size() == 1) {
            return;
        }
        auto  next   = Capture();
        auto& list   = next->items_;
        auto  exists = [&](const std::string& name) {
            return std::ranges::any_of(list, [&](const auto& item) { return item.name_ == name; });
        };
        if (q.op_ == Op::RENAME_CLIP) {
            auto       name  = q.name_;
            const auto start = name.find_first_not_of(" \r\n\t");
            if (start != std::string::npos) {
                name = name.substr(start, name.find_last_not_of(" \r\n\t") - start + 1);
            }
            if (name == list[index].name_) {
                return;
            }
            if (start == std::string::npos || name.size() > 256 || name.front() == '@' ||
                name.find_first_of("\r\n\t") != std::string::npos || exists(name)) {
                v.status_ = "@rigClipNameError";
                return;
            }
            list[index].name_ = std::move(name);
        } else {
            if (q.op_ == Op::NEW_CLIP || q.op_ == Op::COPY_CLIP) {
                RigClip    item = list[index];
                const bool copy = q.op_ == Op::COPY_CLIP;
                auto prefix = copy && item.name_.size() < 238 ? item.name_ : std::string("Action");
                int  seq    = copy ? 1 : int(list.size()) + 1;
                do {
                    auto number = std::to_string(seq++);
                    item.name_  = prefix + "." +
                                 std::string(number.size() < 3 ? 3 - number.size() : 0, '0') +
                                 number;
                } while (exists(item.name_));
                if (!copy) {
                    item.strips_.clear();
                    item.modified_.clear();
                    auto empty = std::make_shared<R::AnimationClip>();
                    empty->pose_.resize(bones.size());
                    empty->keys_.resize(bones.size(), std::make_shared<const R::Track>());
                    item.data_ = std::move(empty);
                }
                list.push_back(std::move(item));
                index = int(list.size()) - 1;
            } else if (q.op_ == Op::REMOVE_CLIP) {
                for (auto& item : list) {
                    for (auto& strip : item.strips_) {
                        if (strip.source_ == index) {
                            v.status_ = "@rigInUse";
                            return;
                        }
                        if (strip.source_ > index) {
                            --strip.source_;
                        }
                    }
                }
                list.erase(list.begin() + index);
                index = std::min(index, int(list.size()) - 1);
            } else {
                index = q.index_;
            }
            if (!list[index].strips_.empty()) {
                const double at =
                    q.op_ == Op::RETURN_SEQUENCE ? q.value_ : list[index].data_->frame_;
                if (!Mix(*next, index, std::clamp(at, 0., double(list[index].end_)), true)) {
                    return;
                }
            } else if (q.op_ == Op::OPEN_SOURCE && list[index].modified_.empty()) {
                if (!Accept(s->BeginEdit())) {
                    return;
                }
                if (!Accept(s->SetClip(*list[index].data_)) || !Accept(s->SetFrame(q.value_))) {
                    s->CancelEdit();
                    return;
                }
                if (!Accept(s->EndEdit())) {
                    return;
                }
            } else if (!Accept(s->SetClip(*list[index].data_))) {
                return;
            }
            next->active_ = index;
            v.source_     = {};
            dirty         = true;
        }
        clips = std::move(next);
        LoadSettings();
    }

    std::string NewName(const Skeleton& list) const {
        for (size_t n = list.size() + 1;; ++n) {
            auto name = "Bone." + std::to_string(n);
            if (!std::ranges::any_of(list, [&](const auto& b) { return b.name_ == name; })) {
                return name;
            }
        }
    }

    // Parent assignment uses selection order. The library expects every parent before
    // its children, so rebuild a stable topological order and remap both histories.
    void Parent(Op op) {
        auto       next   = bones;
        const bool assign = op == Op::CONNECT || op == Op::OFFSET;
        for (int i : v.selected_) {
            auto& b = next[i];
            if (assign && v.selected_.size() > 1) {
                if (i == id()) {
                    continue;
                }
                b.parent_ = id();
            }
            if (op == Op::CLEAR_PARENT) {
                b.parent_ = R::kNoBone;
            }
            b.keep_offset_ = b.parent_ != R::kNoBone && (op == Op::OFFSET || op == Op::DISCONNECT);
        }
        std::vector<uint32_t> map(bones.size(), R::kNoBone), source;
        Skeleton              ordered;
        while (ordered.size() < bones.size()) {
            const auto count = ordered.size();
            for (uint32_t i = 0; i < next.size(); ++i) {
                if (map[i] != R::kNoBone) {
                    continue;
                }
                auto b = next[i];
                if (b.parent_ != R::kNoBone) {
                    auto parent = map[b.parent_];
                    if (parent == R::kNoBone) {
                        continue;
                    }
                    bool changed = std::ranges::find(v.selected_, int(i)) != v.selected_.end() &&
                                   (v.selected_.size() == 1 || int(i) != id());
                    if ((assign && changed && !b.keep_offset_) ||
                        (!changed && RigConnected(bones, i))) {
                        b.tail_ += ordered[parent].tail_ - b.head_;
                        b.head_ = ordered[parent].tail_;
                    }
                    b.parent_ = parent;
                }
                map[i] = uint32_t(ordered.size());
                ordered.push_back(b);
                if (rest.original_) {
                    source.push_back(rest.source_[i]);
                }
            }
            if (count == ordered.size()) {
                v.status_ = "@rigCycle";
                return;
            }
        }
        Push(bones);
        bones        = std::move(ordered);
        rest.source_ = std::move(source);
        v.active_    = map[id()];
        for (auto& i : v.selected_) {
            i = map[i];
        }
        v.joint_       = Control::SHAFT;
        v.parent_menu_ = false;
    }

    void DuplicateBones() {
        if (bones.size() + v.selected_.size() > 512) {
            v.status_ = "@rigInvalid";
            return;
        }
        auto               next = bones;
        std::map<int, int> copies;
        for (int i : std::set<int>(v.selected_.begin(), v.selected_.end())) {
            auto b  = bones[i];
            b.name_ = NewName(next);
            if (b.parent_ != R::kNoBone) {
                if (copies.contains(b.parent_)) {
                    b.parent_ = copies[b.parent_];
                } else {
                    b.keep_offset_ = true;
                }
            }
            copies[i] = int(next.size());
            next.push_back(b);
        }
        Push(bones);
        bones = std::move(next);
        if (rest.original_) {
            rest.source_.resize(bones.size(), R::kNoBone);
        }
        for (auto& i : v.selected_) {
            i = copies[i];
        }
        v.active_ = copies.at(id());
        v.joint_  = Control::SHAFT;
    }

    // The first distinct front/back pair puts joints inside the closest shell.
    // Shared edges can yield several hits at the same depth. Do not average
    // across disconnected limbs, or snap to a back wall when we miss the mesh.
    std::optional<glm::dvec3> JointAt(const Control::Ray& ray, int* picked = nullptr) {
        const auto  points = picked ? PaintSession().Preview()->Vertices().View()
                                    : std::span<const glm::vec3>(cage->points_);
        const auto& faces  = PaintIndices();
        double      front = std::numeric_limits<double>::infinity(), back = front;
        const auto& d = ray.direction_;
        for (size_t i = 0; i + 2 < faces.size(); i += 3) {
            const glm::dvec3 a(points[faces[i]]);
            const auto       u   = glm::dvec3(points[faces[i + 1]]) - a;
            const auto       v   = glm::dvec3(points[faces[i + 2]]) - a;
            const auto       h   = glm::cross(d, v);
            const double     det = glm::dot(u, h);
            if (std::abs(det) <= 1.e-12 * glm::length(u) * glm::length(h)) {
                continue;
            }
            const auto   s = ray.origin_ - a;
            const double x = glm::dot(s, h) / det;
            if (x < -1.e-9 || x > 1. + 1.e-9) {
                continue;
            }
            const auto   w = glm::cross(s, u);
            const double y = glm::dot(d, w) / det;
            if (y < -1.e-9 || x + y > 1. + 1.e-9) {
                continue;
            }
            const double t = glm::dot(v, w) / det;
            if (!(t > 0.) || !std::isfinite(t)) {
                continue;
            }
            const double epsilon = 1.e-9 * std::max(1., t);
            if (t < front - epsilon) {
                back  = front;
                front = t;
                if (picked) {
                    const auto p       = ray.origin_ + d * t;
                    double     nearest = std::numeric_limits<double>::infinity();
                    for (size_t j = i; j < i + 3; ++j) {
                        const auto dist = glm::distance(p, glm::dvec3(points[faces[j]]));
                        if (dist < nearest) {
                            nearest = dist;
                            *picked = int(faces[j]);
                        }
                    }
                }
            } else if (t > front + epsilon && t < back) {
                back = t;
            }
        }
        if (!std::isfinite(front)) {
            return {};
        }
        return ray.origin_ + d * (std::isfinite(back) ? std::midpoint(front, back) : front);
    }

    void PlaceJoint(const Control::Ray& ray) {
        if (!v.drawing_chain_ || s || rest.original_) {
            return;
        }
        auto point = JointAt(ray);
        if (!point) {
            v.status_ = "@rigClickMesh";
            return;
        }
        if (undo.empty() && !v.first_joint_) {
            v.first_joint_ = point;
            return;
        }
        Skeleton next = v.first_joint_ ? Skeleton{} : bones;
        if (next.size() >= 512) {
            v.status_ = "@rigInvalid";
            return;
        }
        next.push_back(
            {NewName(next),
             v.first_joint_.value_or(bones[id()].tail_),
             *point,
             v.first_joint_ ? R::kNoBone : uint32_t(id())});
        if (!Valid(next)) {
            v.status_ = "@rigInvalid";
            return;
        }
        Push(bones);
        bones = std::move(next);
        v.first_joint_.reset();
        Select(int(bones.size()) - 1);
        v.joint_ = Control::TAIL;
    }

    // Local Z up, X left/right. This is an editable starting pose, not a detector.
    void Biped() {
        if (s || rest.original_ || !undo.empty()) {
            return;
        }
        auto lo = cage->points_.front(), hi = lo;
        for (auto p : cage->points_) {
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }
        const auto size = glm::dvec3(hi - lo);
        auto       pos  = [&](double x, double y, double z) {
            return glm::dvec3(lo) + size * glm::dvec3(.5 + x, .5 + y, z);
        };
        Skeleton next;
        auto     add = [&](std::string name, glm::dvec3 head, glm::dvec3 tail, uint32_t parent) {
            R::Bone b{std::move(name), head, tail, parent};
            b.keep_offset_ = parent != R::kNoBone && head != next[parent].tail_;
            next.push_back(b);
            return uint32_t(next.size() - 1);
        };
        auto hips  = add("Hips", pos(0, 0, .49), pos(0, 0, .56), R::kNoBone);
        auto chest = add("Spine", next[hips].tail_, pos(0, 0, .79), hips);
        auto neck  = add("Neck", next[chest].tail_, pos(0, 0, .86), chest);
        add("Head", next[neck].tail_, pos(0, 0, .98), neck);
        for (int sign : {1, -1}) {
            const std::string side = sign > 0 ? ".L" : ".R";
            auto              arm =
                add("UpperArm" + side, pos(.105 * sign, 0, .79), pos(.27 * sign, .04, .785), chest);
            auto fore = add("Forearm" + side, next[arm].tail_, pos(.417 * sign, 0, .78), arm);
            add("Hand" + side, next[fore].tail_, pos(.485 * sign, 0, .78), fore);
            auto leg =
                add("Thigh" + side, pos(.058 * sign, 0, .49), pos(.063 * sign, -.06, .27), hips);
            auto shin = add("Shin" + side, next[leg].tail_, pos(.066 * sign, 0, .055), leg);
            add("Foot" + side, next[shin].tail_, pos(.066 * sign, -.35, .024), shin);
        }
        if (!Valid(next)) {
            v.status_ = "@rigInvalid";
            return;
        }
        Push(bones);
        bones = std::move(next);
        Select(0);
        v.symmetry_ = true;
    }

    static glm::dvec3 Reflected(glm::dvec3 p) {
        p.x = -p.x;
        return p;
    }

    static int Peer(const Skeleton& list, int i) {
        const auto& name = list[i].name_;
        if (!Side(name)) {
            return -1;
        }
        auto it = std::ranges::find(list, Counterpart(name), &R::Bone::name_);
        return it == list.end() ? -1 : int(it - list.begin());
    }

    // Use the untouched input for both sides. A connected head is its parent's
    // tail, so editing either handle must update the same shared joint only once.
    void SymmetricEdit(const Skeleton& from, Skeleton& next) {
        if (!v.symmetry_) {
            return;
        }
        auto source = next;
        for (int i = 0; i < int(from.size()); ++i) {
            const auto& b   = source[i];
            const auto& old = from[i];
            if (b.head_ == old.head_ && b.tail_ == old.tail_ && b.roll_ == old.roll_) {
                continue;
            }
            int j = Peer(from, i);
            if (j < 0) {
                if (old.head_.x == 0 && old.tail_.x == 0) {
                    Joint(next, i, false, {0, b.head_.y, b.head_.z});
                    Joint(next, i, true, {0, b.tail_.y, b.tail_.z});
                }
                continue;
            }
            if (Side(from[j].name_) == Side(from[id()].name_) &&
                std::ranges::find(v.selected_, j) != v.selected_.end()) {
                continue;
            }
            if (b.head_ != old.head_) {
                Joint(next, j, false, Reflected(b.head_));
            }
            if (b.tail_ != old.tail_) {
                Joint(next, j, true, Reflected(b.tail_));
            }
            if (b.roll_ != old.roll_) {
                next[j].roll_ = -b.roll_;
            }
        }
    }

    // A single selection expands downwards, never into sibling branches. Reuse
    // named partners so repeating the command preserves indices and skin data.
    void MirrorChain() {
        auto              next = bones;
        std::vector<int>  targets;
        std::vector<bool> source(bones.size());
        for (int i : v.selected_) {
            source[i] = true;
        }
        if (v.selected_.size() == 1) {
            for (size_t i = 0; i < bones.size(); ++i) {
                const auto parent = bones[i].parent_;
                if (parent != R::kNoBone && source[parent]) {
                    source[i] = true;
                }
            }
        }
        int active = -1;
        for (int i = 0; i < int(bones.size()); ++i) {
            const auto parent = bones[i].parent_;
            if (!source[i]) {
                continue;
            }
            auto b = bones[i];
            if (std::abs(b.head_.x) < 1e-7 && std::abs(b.tail_.x) < 1e-7) {
                continue;
            }
            int peer = Peer(next, i);
            if (peer >= 0 && source[peer] &&
                (Side(bones[id()].name_) ? Side(b.name_) != Side(bones[id()].name_)
                                         : Side(b.name_) > 0)) {
                continue;
            }
            if (!Side(b.name_)) {
                auto name = b.name_;
                for (int n = 1;; ++n) {
                    auto base = n == 1 ? name : name + "." + std::to_string(n);
                    if (base.size() > 254) {
                        v.status_ = "@rigInvalid";
                        return;
                    }
                    if (std::ranges::find(next, base + ".L", &R::Bone::name_) != next.end() ||
                        std::ranges::find(next, base + ".R", &R::Bone::name_) != next.end()) {
                        continue;
                    }
                    next[i].name_ = base + (b.head_.x + b.tail_.x >= 0 ? ".L" : ".R");
                    break;
                }
            }
            b.name_ = Counterpart(next[i].name_);
            b.head_ = Reflected(b.head_);
            b.tail_ = Reflected(b.tail_);
            b.roll_ = -b.roll_;
            if (parent != R::kNoBone) {
                int match = Peer(next, parent);
                if (match >= 0) {
                    b.parent_ = uint32_t(match);
                } else if (Side(next[parent].name_)) {
                    v.status_ = "@rigMirrorParent";
                    return;
                }
                b.keep_offset_ = b.keep_offset_ || next[b.parent_].tail_ != b.head_;
            }
            if (peer < 0) {
                if (next.size() >= 512) {
                    v.status_ = "@rigInvalid";
                    return;
                }
                peer = int(next.size());
                next.push_back(b);
            } else {
                if (b.parent_ != R::kNoBone && b.parent_ >= uint32_t(peer)) {
                    v.status_ = "@rigMirrorParent";
                    return;
                }
                Joint(next, peer, true, b.tail_);
                next[peer] = b;
            }
            targets.push_back(peer);
            if (i == id()) {
                active = peer;
            }
        }
        if (targets.empty() || !Valid(next)) {
            v.status_ = "@rigMirrorParent";
            return;
        }
        Push(bones);
        if (rest.original_) {
            rest.source_.resize(next.size(), R::kNoBone);
        }
        bones = std::move(next);
        Select(active < 0 ? targets.front() : active);
        v.selected_ = std::move(targets);
        v.symmetry_ = true;
    }

    // Mirror in rest space. Reject ambiguous seams, cross-object and locked rows.
    std::vector<size_t> pieceEnds;

    void MirrorWeights() {
        if (Peer(bones, id()) < 0) {
            v.status_ = "@rigMirrorParent";
            return;
        }
        auto             rows = Rows(*s);
        std::vector<int> partner;
        for (int i = 0; i < int(bones.size()); ++i) {
            partner.push_back(Side(bones[i].name_) ? Peer(bones, i) : i);
        }
        const auto&  points  = cage->points_;
        const double sign    = bones[id()].head_.x + bones[id()].tail_.x < 0 ? -1 : 1;
        int          matches = 0, skipped = 0;
        auto         ends = pieceEnds;
        if (ends.empty()) {
            ends.push_back(points.size());
        }
        uint32_t start = 0;
        for (auto end : ends) {
            if (start < PieceStart() || end > PieceEnd()) {
                start = uint32_t(end);
                continue;
            }
            double extent = 0;
            for (auto i = start; i < end; ++i) {
                extent = std::max(extent, glm::length(glm::dvec3(points[i])));
            }
            const double eps = std::max(1e-8, extent * 2e-6);
            using Cell       = std::array<int, 3>;
            auto cell        = [&](glm::dvec3 p) {
                p = glm::floor(p / (2 * eps));
                return Cell{int(p.x), int(p.y), int(p.z)};
            };
            std::map<Cell, std::vector<uint32_t>> bins;
            for (auto i = start; i < end; ++i) {
                bins[cell(points[i])].push_back(i);
            }
            auto match = [&](glm::dvec3 p) -> int {
                auto lo = cell(p - eps), hi = cell(p + eps);
                int  found = -1;
                for (int x = lo[0]; x <= hi[0]; ++x) {
                    for (int y = lo[1]; y <= hi[1]; ++y) {
                        for (int z = lo[2]; z <= hi[2]; ++z) {
                            auto it = bins.find({x, y, z});
                            if (it == bins.end()) {
                                continue;
                            }
                            for (auto i : it->second) {
                                if (glm::distance(glm::dvec3(points[i]), p) > eps) {
                                    continue;
                                }
                                if (found != -1) {
                                    return -1;
                                }
                                found = int(i);
                            }
                        }
                    }
                }
                return found;
            };
            for (auto i = start; i < end; ++i) {
                if (points[i].x * sign <= eps || std::ranges::none_of(rows[i], [&](auto w) {
                        return w.bone_ == uint32_t(id()) && w.weight_ > 0;
                    })) {
                    continue;
                }
                int j = match(Reflected(points[i]));
                if (j < 0 || match(Reflected(points[j])) != int(i) ||
                    std::ranges::any_of(
                        rows[j], [&](auto w) { return s->IsLocked(w.bone_); }) ||
                    std::ranges::any_of(
                        rows[i],
                        [&](auto w) {
                            int target = partner[w.bone_];
                            return target < 0 || s->IsLocked(target);
                        })) {
                    ++skipped;
                    continue;
                }
                rows[j] = rows[i];
                for (auto& w : rows[j]) {
                    w.bone_ = partner[w.bone_];
                }
                std::ranges::sort(rows[j], {}, &R::Influence::bone_);
                ++matches;
            }
            start = uint32_t(end);
        }
        if (!matches) {
            v.status_ = "@rigNoPairs";
            return;
        }
        if (Accept(s->SetWeights(rows))) {
            dirty = true;
            if (skipped) {
                v.status_ = "@rigPartialMirror";
            }
        }
    }

    bool RefreshSkin(std::span<const uint32_t> region = {}) {
        auto result = region.empty() ? s->RefreshWeights() : s->RefreshWeights(region);
        if (result.status_ != R::Status::INVALID_WEIGHTS) {
            return Accept(result);
        }
        int                     rigid = 0;
        std::vector<R::Weights> weights;
        if (!Accept(BindIslands(*cage, bones, weights, rigid, s.get(), region)) ||
            !Accept(s->SetWeights(weights))) {
            return false;
        }
        v.rigid_shells_ = rigid;
        return true;
    }

    bool AutoSkin(R::Session& session) {
        const auto mesh   = SoupFrom(*cage);
        auto       result = session.BindObjects(mesh, pieceEnds, bones);
        v.rigid_shells_   = 0;
        if (result.status_ == R::Status::UNSAFE_MESH && !parts.empty()) {
            for (auto& p : parts) {
                auto piece = SoupFrom(*p.cage_);
                if (!piece.IsManifoldSurface(true) || !TS::SoupDoctor::Inspect(piece).IsClean()) {
                    v.issue_part_ = p.index_;
                    return Accept(result);
                }
            }
            v.status_ = "@rigGroupError";
            return false;
        }
        if (result.status_ != R::Status::INVALID_WEIGHTS) {
            return Accept(result);
        }
        std::vector<R::Weights> weights;
        int                     rigid = 0;
        if (!Accept(BindIslands(*cage, bones, weights, rigid)) ||
            !Accept(session.BindObjects(mesh, pieceEnds, bones, weights))) {
            return false;
        }
        v.rigid_shells_ = rigid;
        return true;
    }

    void StructureOp(const RigRequest& q) {
        if (s) {
            if (q.op_ == Op::UNBIND) {
                Push(bones);
                Suspend();
            }
            return;
        }
        if (q.op_ == Op::BIND && rest.original_) {
            if (Resume()) {
                v.stage_ = RigStage::POSE;
            }
            return;
        }
        if (q.op_ == Op::BIND) {
            auto session = std::make_shared<R::Session>();
            if (AutoSkin(*session)) {
                Push(bones);
                s = session;
                LoadSettings();
                s->SetPlaybackCache(32u << 20);
                v.stage_ = RigStage::WEIGHTS;
                dirty    = true;
            }
            return;
        }
        if (q.op_ >= Op::CONNECT && q.op_ <= Op::DISCONNECT) {
            Parent(q.op_);
            return;
        }
        if (q.op_ == Op::MIRROR) {
            MirrorChain();
            return;
        }
        if (q.op_ == Op::DUPLICATE_BONES) {
            DuplicateBones();
            return;
        }
        const auto b         = bones[id()];
        auto       candidate = bones;
        auto&      bone      = candidate[id()];
        int        selected  = id();
        switch (q.op_) {
        case Op::RENAME:
            if (q.name_.empty() || q.name_.size() > 256 ||
                (q.name_ != bone.name_ && std::ranges::find(v.names_, q.name_) != v.names_.end())) {
                v.status_ = "@rigInvalid";
                return;
            }
            bone.name_ = q.name_;
            break;
        case Op::FIELD:
            if (q.index_ >= 0 && q.index_ < 6) {
                auto pos          = q.index_ < 3 ? b.head_ : b.tail_;
                pos[q.index_ % 3] = q.value_;
                Joint(candidate, id(), q.index_ >= 3, pos);
            } else if (q.index_ == 6) {
                bone.roll_ = glm::radians(q.value_);
            } else if (q.index_ == 18 && q.value_ > 1e-7) {
                Joint(
                    candidate, id(), true, b.head_ + glm::normalize(b.tail_ - b.head_) * q.value_);
            } else {
                return;
            }
            break;
        case Op::REMOVE:
            if ((rest.original_ && rest.source_[id()] != R::kNoBone) || !v.leaf_ ||
                bones.size() <= 1) {
                return;
            }
            candidate.erase(candidate.begin() + id());
            for (auto& c : candidate) {
                if (c.parent_ != R::kNoBone && c.parent_ > uint32_t(id())) {
                    --c.parent_;
                }
            }
            selected = b.parent_ == R::kNoBone ? 0 : int(b.parent_);
            break;
        case Op::CHILD:
        case Op::ROOT:  {
            if (bones.size() >= 512) {
                v.status_ = "@rigInvalid";
                return;
            }
            auto n   = b;
            selected = int(bones.size());
            n.name_  = NewName(candidate);
            if (q.op_ == Op::CHILD) {
                n.keep_offset_ = false;
                n.parent_      = id();
                n.head_        = b.tail_;
                n.tail_ += b.tail_ - b.head_;
            } else {
                n.parent_ = R::kNoBone;
                n.head_.x += glm::distance(b.tail_, b.head_) * .6;
                n.tail_.x += glm::distance(b.tail_, b.head_) * .6;
            }
            candidate.push_back(n);
            break;
        }
        default: return;
        }
        if (q.op_ == Op::FIELD) {
            SymmetricEdit(bones, candidate);
        }
        if (!Valid(candidate)) {
            v.status_ = "@rigInvalid";
            return;
        }
        Push(bones);
        if (rest.original_) {
            if (q.op_ == Op::REMOVE) {
                rest.source_.erase(rest.source_.begin() + id());
            }
            rest.source_.resize(candidate.size(), R::kNoBone);
        }
        bones = std::move(candidate);
        if (q.op_ != Op::FIELD) {
            Select(selected);
        }
    }

    void KeyFollow(R::Follow& f) const {
        auto track         = std::make_shared<R::Follow::Track>(*f.keys_);
        (*track)[v.frame_] = {f.influence_, R::Interpolation(v.interpolation_)};
        f.keys_            = std::move(track);
    }

    bool Key(int index) {
        auto pose           = *s->GetPose(index);
        pose.interpolation_ = R::Interpolation(v.interpolation_);
        auto track          = s->GetKeys(index);
        if (auto it = track->find(v.frame_); it != track->end() && it->second.curves_) {
            auto curves = std::make_shared<R::Pose::Curves>(*it->second.curves_);
            for (auto& axis : *curves) {
                axis.keyed_ = true;
            }
            pose.curves_ = curves;
        }
        auto       target  = s->GetIKTarget(index);
        const bool keyGoal = target && s->GetIK(index)->enabled_;
        auto       g       = keyGoal ? *target : R::IKTarget{};
        if (!Accept(s->KeyPose(index, v.frame_, pose))) {
            return false;
        }
        if (s->GetFollow(index)) {
            auto clip = s->CaptureClip();
            KeyFollow(clip.follows_.at(index));
            if (!Accept(s->SetClip(clip))) {
                return false;
            }
        }
        keyed.push_back(index);
        if (keyGoal) {
            g.interpolation_ = pose.interpolation_;
            return Accept(s->KeyIK(index, v.frame_, g));
        }
        return true;
    }

    template <class Fn>
    void Transaction(Fn work) {
        if (!Accept(s->BeginEdit())) {
            return;
        }
        if (work()) {
            Accept(s->EndEdit());
        } else {
            s->CancelEdit();
        }
    }

    void Field(int i, double x) {
        if (!std::isfinite(x) || i < 0) {
            return;
        }
        int n = int(std::clamp(std::round(x), -100000., 100000.));
        if (i == 12) {
            v.radius_ = std::clamp(n, 3, 320);
            return;
        }
        if (i == 13) {
            v.strength_ = std::clamp(n, 1, 100);
            return;
        }
        if (i == 14) {
            v.weight_ = std::clamp(n, 0, 100);
            return;
        }
        if (i == 15) {
            v.end_ = std::clamp(n, std::max(1, v.frame_), 10000);
            if (v.preview_end_ > v.end_) {
                v.preview_start_ = 0;
                v.preview_end_   = -1;
            }
            return;
        }
        if (i == 17) {
            Seek(n);
            return;
        }
        if (i == 16) {
            v.fps_ = std::clamp(n, 1, 120);
            return;
        }
        if (!s) {
            StructureOp({Op::FIELD, i, x});
            return;
        }
        if (v.Posing() && v.ik_enabled_ && i >= 21 && i <= 25) {
            Transaction([&] {
                auto control = *s->GetIKTarget(id());
                auto ik      = *s->GetIK(id());
                auto track   = s->GetIKKeys(id());
                if (i == 21) {
                    if (n < 2 || n > v.ik_max_ || n == v.ik_length_) {
                        return false;
                    }
                    auto root = id();
                    for (int j = 1; j < n; ++j) {
                        root = bones[root].parent_;
                    }
                    ik.root_ = root;
                    // Preserve the live goal on keyed chains, including unsaved edits.
                    ik.target_ = control;
                    return Accept(s->SetIK(id(), ik)) && Accept(s->SetIKTarget(id(), control));
                }
                if (i == 22) {
                    control.influence_ = std::clamp(n, 0, 100) * .01;
                } else {
                    if (!control.pole_) {
                        return false;
                    }
                    (*control.pole_)[i - 23] = x;
                }
                if (!track || track->empty()) {
                    ik.target_ = control;
                    if (!Accept(s->SetIK(id(), ik))) {
                        return false;
                    }
                } else if (!Accept(s->SetIKTarget(id(), control))) {
                    return false;
                }
                return !v.auto_key_ || Key(id());
            });
            return;
        }
        if (!v.Posing() || i >= 12 || (i < 3 && RigConnected(bones, id()))) {
            return;
        }
        Transaction([&]() {
            if (i >= 9) {
                if (!v.HasIK()) {
                    return false;
                }
                auto t             = *s->GetIKTarget(id());
                t.position_[i - 9] = x;
                if (!Accept(s->SetIKTarget(id(), t))) {
                    return false;
                }
            } else {
                auto p = *s->GetPose(id());
                if (i < 3) {
                    p.translation_[i] = x;
                } else if (i < 6) {
                    if (p.quaternion_) {
                        p.rotation_ = glm::eulerAngles(*p.quaternion_);
                    }
                    p.quaternion_.reset();
                    p.rotation_[i - 3] = glm::radians(x);
                } else {
                    p.scale_[i - 6] = std::clamp(x, .001, 100.);
                }
                if (!Accept(s->SetPose(id(), p))) {
                    return false;
                }
            }
            return !v.auto_key_ || Key(id());
        });
    }

    void Dab(const RigRequest& q) {
        auto r =
            PaintSession().Dab(q.ray_.origin_, q.ray_.direction_, std::clamp(q.pressure_, 0., 1.));
        if (r) {
            dirty = true;
        } else if (r.status_ != R::Status::NO_MATCH) {
            Accept(r);
        }
    }

    // Edit mode transforms shared rest joints. Pose transforms always use the head pivot.
    void RestDrag(const RigRequest& q) {
        const auto& b    = before[extruding.value_or(id())];
        auto        next = before;
        if (extruding) {
            // Do not put a zero-length segment into the working armature, even for one frame.
            if (glm::length(q.delta_) <= 1.e-7) {
                bones     = before;
                v.active_ = *extruding;
                edited    = false;
                return;
            }
            next.push_back(
                {NewName(next), b.tail_, b.tail_ + q.delta_, uint32_t(*extruding), b.roll_});
        } else if (v.selected_.size() > 1) {
            std::set<int> joints;
            for (int i : v.selected_) {
                joints.insert(RigConnected(before, i) ? int(2 * before[i].parent_ + 1) : 2 * i);
                joints.insert(2 * i + 1);
            }
            auto point = [&](int joint) {
                return joint % 2 ? before[joint / 2].tail_ : before[joint / 2].head_;
            };
            glm::dvec3 center(0);
            for (int j : joints) {
                center += point(j);
            }
            center /= double(joints.size());
            auto basis = glm::dmat3(Control::RestBasis(b.head_, b.tail_, float(b.roll_)));
            for (int j : joints) {
                auto offset = point(j) - center;
                if (tool == Tool::MOVE) {
                    offset += q.delta_;
                } else if (tool == Tool::SCALE) {
                    if (q.local_axis_) {
                        offset = basis * (glm::transpose(basis) * offset * q.factors_);
                    } else {
                        offset *= q.factors_;
                    }
                } else if (glm::length(q.delta_) > 0) {
                    offset = glm::angleAxis(q.value_, glm::normalize(q.delta_)) * offset;
                }
                auto val = center + offset;
                if (j % 2) {
                    next[j / 2].tail_ = val;
                    for (int k = j / 2 + 1; k < int(next.size()); ++k) {
                        if (before[k].parent_ == uint32_t(j / 2) && RigConnected(before, k)) {
                            next[k].head_ = val;
                        }
                    }
                } else {
                    next[j / 2].head_ = val;
                }
            }
        } else if (tool == Tool::MOVE) {
            if (part != Control::TAIL) {
                Joint(next, id(), false, b.head_ + q.delta_);
            }
            if (part != Control::HEAD) {
                Joint(next, id(), true, b.tail_ + q.delta_);
            }
        } else {
            const auto center = (b.head_ + b.tail_) * .5;
            auto       half   = (b.tail_ - b.head_) * .5;
            if (tool == Tool::SCALE) {
                if (q.local_axis_) {
                    half *= q.factors_.y;
                } else if (q.axis_ >= 0) {
                    half += q.delta_ * .5;
                } else {
                    half *= q.factors_;
                }
            } else if (glm::length(q.delta_) > 0) {
                half = glm::angleAxis(q.value_, glm::normalize(q.delta_)) * half;
                if (q.local_axis_ && q.axis_ == 1) {
                    next[id()].roll_ += q.value_;
                }
            }
            Joint(next, id(), false, center - half);
            Joint(next, id(), true, center + half);
        }
        if (!extruding) {
            SymmetricEdit(before, next);
        }
        if (Valid(next)) {
            bones = std::move(next);
            if (extruding) {
                v.active_ = int(before.size());
            }
            edited = true;
        } else {
            v.status_ = "@rigInvalid";
        }
    }

    void PoseDrag(const RigRequest& q) {
        if (moveGoal) {
            auto g = goal;
            if (part == Control::POLE && g.pole_) {
                *g.pole_ += q.delta_;
            } else {
                g.position_ += q.delta_;
            }
            if (partners.contains(id())) {
                auto data                     = s->CaptureClip();
                data.goals_.at(id()).control_ = g;
                const auto& other             = partners.at(id());
                auto        paired            = other.goal;
                auto        delta             = q.delta_;
                delta.x *= -1;
                if (part != Control::POLE) {
                    paired.position_ += delta;
                } else if (paired.pole_) {
                    *paired.pole_ += delta;
                }
                data.goals_.at(other.index).control_ = paired;
                edited |= Accept(s->SetClip(data));
            } else {
                edited |= Accept(s->SetIKTarget(id(), g));
            }
            return;
        }
        if (tool == Tool::SCALE &&
            (glm::any(glm::lessThanEqual(q.factors_, glm::dvec3(0))) ||
             glm::any(glm::isnan(q.factors_)) || glm::any(glm::isinf(q.factors_)))) {
            v.status_ = "@rigInvalid";
            return;
        }
        const bool group = origins.size() > 1 || !partners.empty();
        auto       data  = group ? s->CaptureClip() : R::AnimationClip{};
        for (const auto& [index, origin] : origins) {
            auto        p     = origin.first;
            const auto& local = origin.second;
            if (tool == Tool::SCALE) {
                p.scale_ = glm::clamp(p.scale_ * q.factors_, .001, 100.);
            } else if (tool == Tool::MOVE) {
                if (RigConnected(bones, index)) {
                    continue;
                }
                p.translation_ += local * q.delta_;
            } else {
                const auto original = p.quaternion_.value_or(glm::dquat(p.rotation_));
                if (part == Control::RING || (q.local_axis_ && unsigned(q.axis_) < 3)) {
                    int axis = unsigned(q.axis_) < 3 ? q.axis_ : v.axis_;
                    p.quaternion_ =
                        glm::normalize(original * glm::angleAxis(q.value_, glm::dmat3(1)[axis]));
                } else if (glm::length(q.delta_) > 0) {
                    p.quaternion_ = glm::normalize(
                        glm::angleAxis(q.value_, glm::normalize(local * q.delta_)) * original);
                } else {
                    return;
                }
            }
            if (group) {
                data.pose_[index] = p;
                if (auto match = partners.find(index); match != partners.end()) {
                    // Mirror the gesture delta, not the whole pose. On asymmetric actions
                    // the unselected side must not jump to a different pose at press time.
                    const auto& other  = match->second;
                    auto        paired = other.pose;
                    if (tool == Tool::ROTATE) {
                        auto rotation = [](const R::Pose& pose) {
                            return pose.quaternion_.value_or(glm::dquat(pose.rotation_));
                        };
                        auto delta = glm::inverse(rotation(origin.first)) * rotation(p);
                        delta.y *= -1;
                        delta.z *= -1;
                        paired.quaternion_ = glm::normalize(rotation(paired) * delta);
                    } else if (tool == Tool::SCALE) {
                        paired.scale_ = glm::clamp(paired.scale_ * q.factors_, .001, 100.);
                    } else {
                        auto delta = p.translation_ - origin.first.translation_;
                        delta.x *= -1;
                        paired.translation_ += delta;
                    }
                    data.pose_[other.index] = paired;
                }
            } else {
                edited |= Accept(s->SetPose(index, p));
            }
        }
        if (group) {
            edited |= Accept(s->SetClip(data));
        }
    }

    void PoseCommand(Op op) {
        if (!v.Posing()) {
            return;
        }
        if (op == Op::COPY_POSE) {
            clipboard.clear();
            for (int i : v.selected_) {
                clipboard[bones[i].name_] = *s->GetPose(i);
            }
            return;
        }
        auto             data = s->CaptureClip();
        std::vector<int> changed;
        if (op == Op::PASTE_POSE || op == Op::FLIP_POSE) {
            for (const auto& [name, source] : clipboard) {
                auto    target = name;
                R::Pose p      = source;
                if (op == Op::FLIP_POSE) {
                    target = Counterpart(target);
                    Reflect(p);
                }
                auto it = std::ranges::find(v.names_, target);
                if (it == v.names_.end()) {
                    continue;
                }
                int i = int(it - v.names_.begin());
                if (RigConnected(bones, i)) {
                    p.translation_ = {};
                }
                data.pose_[i] = p;
                changed.push_back(i);
            }
        } else {
            for (int i : v.selected_) {
                auto& p = data.pose_[i];
                if (op == Op::RESET) {
                    p = {};
                }
                if (op == Op::CLEAR_LOCATION) {
                    p.translation_ = {};
                }
                if (op == Op::CLEAR_ROTATION) {
                    p.rotation_ = {};
                    p.quaternion_.reset();
                }
                if (op == Op::CLEAR_SCALE) {
                    p.scale_ = glm::dvec3(1);
                }
                changed.push_back(i);
            }
        }
        if (changed.empty()) {
            v.status_ = "@rigInvalid";
            return;
        }
        Transaction([&] {
            if (!Accept(s->SetClip(data))) {
                return false;
            }
            return !v.auto_key_ || std::ranges::all_of(changed, [&](int i) { return Key(i); });
        });
        if (s->UndoCount()) {
            for (int i : changed) {
                Modified(i);
            }
        }
    }

    void Pointer(const RigRequest& q) {
        if (q.op_ == Op::PRESS) {
            if (drag || stroke) {
                return;
            }
            if (v.Painting() && q.part_ == Control::NONE) {
                R::Brush brush{
                    q.modifier_ == 1   ? R::Tool::SMOOTH
                    : q.modifier_ == 2 ? R::Tool::SUBTRACT
                                       : R::Tool(v.brush_),
                    q.radius_,
                    v.strength_ * .01,
                    v.weight_ * .01};
                if (Accept(PaintSession().BeginStroke(id(), brush))) {
                    stroke = true;
                    Dab(q);
                }
                return;
            }
            if (q.index_ < 0 || q.index_ >= int(bones.size())) {
                return;
            }
            if (std::ranges::find(v.selected_, q.index_) == v.selected_.end() || v.Painting()) {
                Select(q.index_);
            } else {
                v.active_ = q.index_;
            }
            oldGroup = v.selected_;
            if (v.Painting()) {
                dirty = true;
                return;
            }
            if (s && v.stage_ == RigStage::STRUCTURE) {
                return;
            }
            part   = q.part_;
            edited = false;
            if (part == Control::RING && unsigned(q.axis_) < 3) {
                v.axis_ = q.axis_;
            }
            if (!s) {
                if (q.extrude_ && bones.size() >= 512) {
                    v.status_ = "@rigInvalid";
                    return;
                }
                if (q.extrude_) {
                    extruding = id();
                    Select(id());
                }
                before   = bones;
                v.joint_ = part;
                tool     = q.tool_.value_or(Tool::MOVE);
            } else {
                if (!Accept(s->BeginEdit())) {
                    return;
                }
                pressed = s->TakeSnapshot();
                partners.clear();
                if (q.tween_ != RigTweenMode::NONE) {
                    if (!tween.Begin(v, *s)) {
                        s->CancelEdit();
                        pressed.reset();
                        v.status_ = "@rigNeedKeys";
                        return;
                    }
                    drag          = true;
                    v.transform_  = Tool::MOVE;
                    v.constraint_ = -1;
                    v.tween_      = q.tween_;
                    v.amount_     = q.tween_ == RigTweenMode::BREAKDOWN ? .5 : 0.;
                    edited        = Accept(tween.Preview(*s, v.tween_, v.amount_));
                    return;
                }
                origins.clear();
                for (int index : v.selected_) {
                    const auto& b = bones[index];
                    if (v.bones_[index].goal_ && index != id()) {
                        continue;
                    }
                    auto parent = b.parent_ == R::kNoBone
                                      ? glm::dmat3(1)
                                      : glm::dmat3(s->EvaluatedBones()[b.parent_].deformation_);
                    auto basis  = glm::dmat3(Control::RestBasis(b.head_, b.tail_, float(b.roll_)));
                    origins[index] = {*s->GetPose(index), glm::inverse(parent * basis)};
                }
                tool = v.bones_[id()].Resolve(q.tool_.value_or(v.tool_));
                if (part == Control::RING) {
                    tool = Tool::ROTATE;
                }
                if (part == Control::SCALE_HANDLE) {
                    tool = Tool::SCALE;
                }
                moveGoal = v.bones_[id()].goal_.has_value();

                if (auto g = s->GetIKTarget(id())) {
                    goal = *g;
                }
                // Pair once per gesture. An explicitly selected counterpart remains
                // independent so that group edits never overwrite each other.
                if (v.mirror_edit_) {
                    for (const auto& [i, original] : origins) {
                        if ((moveGoal && i != id()) || !Side(bones[i].name_)) {
                            continue;
                        }
                        auto it = std::ranges::find(v.names_, Counterpart(bones[i].name_));
                        if (it == v.names_.end()) {
                            continue;
                        }
                        const int other = int(it - v.names_.begin());
                        if (v.bones_[other].selected_ ||
                            v.bones_[other].goal_.has_value() != moveGoal ||
                            (moveGoal && part == Control::POLE && !v.bones_[other].pole_) ||
                            (!moveGoal && tool == Tool::MOVE && RigConnected(bones, other))) {
                            continue;
                        }
                        partners[i] = {
                            other,
                            *s->GetPose(other),
                            moveGoal ? *s->GetIKTarget(other) : R::IKTarget{}};
                    }
                }
            }
            v.transform_  = tool;
            v.constraint_ = q.axis_;
            v.local_axis_ = q.local_axis_;
            v.amount_     = tool == Tool::SCALE ? 1. : 0.;
            drag          = true;
            return;
        }
        if (q.op_ == Op::MOVE) {
            if (stroke) {
                Dab(q);
            }
            if (!drag) {
                return;
            }
            if (v.tween_ != RigTweenMode::NONE) {
                double value =
                    std::clamp(q.value_, v.tween_ == RigTweenMode::NEIGHBOR ? -1. : 0., 1.);
                if (std::isfinite(value) && Accept(tween.Preview(*s, v.tween_, value))) {
                    edited    = true;
                    v.amount_ = value;
                } else {
                    edited = false;
                }
                return;
            }
            v.constraint_ = q.axis_;
            v.local_axis_ = q.local_axis_;
            v.amount_     = tool == Tool::ROTATE ? glm::degrees(q.value_) : q.value_;
            if (!s) {
                RestDrag(q);
            } else {
                PoseDrag(q);
            }
            return;
        }
        bool cancel = q.op_ == Op::ABORT;
        if (stroke) {
            if (cancel) {
                PaintSession().CancelStroke();
            } else if (Accept(PaintSession().EndStroke()) && trial && trial->UndoCount()) {
                // Even if deformed geometry fails validation at the original
                // pose, rebuild the trial from the last accepted weights.
                if (!CommitStroke()) {
                    trialKey = {};
                } else {
                    (void)trial->RemoveOldestHistory(trial->UndoCount());
                    trialBase = s->TakeSnapshot();
                }
            }
            dirty  = true;
            stroke = false;
        }
        if (drag) {
            if (s) {
                std::vector<int> changed;
                if (v.tween_ != RigTweenMode::NONE) {
                    changed.assign(tween.affected_.begin(), tween.affected_.end());
                } else {
                    for (const auto& [i, origin] : origins) {
                        if ((moveGoal && i != id()) ||
                            (!moveGoal && tool == Tool::MOVE && RigConnected(bones, i))) {
                            continue;
                        }
                        changed.push_back(i);
                        if (auto match = partners.find(i); match != partners.end()) {
                            changed.push_back(match->second.index);
                        }
                    }
                }
                if (cancel || !edited || !q.index_ ||
                    ((v.auto_key_ || q.modifier_ == 1) &&
                     !std::ranges::all_of(changed, [&](int i) { return Key(i); }))) {
                    s->CancelEdit();
                } else if (Accept(s->EndEdit())) {
                    for (int i : changed) {
                        Modified(i);
                    }
                }
            } else if (cancel || !q.index_) {
                bones = before;
                if (extruding) {
                    v.active_   = *extruding;
                    v.selected_ = oldGroup;
                }
            } else if (edited) {
                if (extruding) {
                    v.active_ = *extruding;
                }
                v.selected_ = oldGroup;
                Push(before);
                if (extruding) {
                    Select(int(before.size()));
                    if (rest.original_) {
                        rest.source_.push_back(R::kNoBone);
                    }
                }
            }
            if (!cancel && !q.index_ && !extruding) {
                Select(id());
            }
            extruding.reset();
            v.tween_ = RigTweenMode::NONE;
            tween    = {};
            v.transform_.reset();
            drag = false;
        }
    }

    // Sparse per-axis editing. Moving a point leaves other channels, including
    // coincident goal keys, at their original times.
    void EditCurve(const RigRequest& q) {
        if (!v.Posing() || unsigned(q.axis_) >= 9 || unsigned(q.index_) > unsigned(v.end_) ||
            q.pivot_ < 0 || q.pivot_ > v.end_ || (q.axis_ < 3 && v.Connected()) ||
            unsigned(q.modifier_) > 3 ||
            ((q.modifier_ == 1 || q.modifier_ == 2) && q.pivot_ != q.index_) ||
            (q.modifier_ == 3 && q.pivot_ == q.index_)) {
            return;
        }
        int    axis  = q.axis_;
        double unit  = axis >= 3 && axis < 6 ? glm::radians(1.) : 1.;
        auto   data  = s->CaptureClip();
        auto   track = std::make_shared<R::Track>(*data.keys_[id()]);
        auto   it    = track->find(q.index_);
        if (q.modifier_ != 2 && (it == track->end() || !it->second.Handle(axis).keyed_)) {
            return;
        }
        if (q.index_ != q.pivot_ && track->contains(q.pivot_) &&
            track->at(q.pivot_).Handle(axis).keyed_) {
            v.status_ = "@timeConflict";
            return;
        }
        auto shape = [](const R::Pose& p) {
            return p.curves_ ? std::make_shared<R::Pose::Curves>(*p.curves_)
                             : std::make_shared<R::Pose::Curves>();
        };
        if (q.modifier_ == 1 || (q.modifier_ != 3 && q.pivot_ != q.index_)) {
            auto axes            = shape(it->second);
            (*axes)[axis].keyed_ = false;
            if (std::ranges::none_of(*axes, [](auto& a) { return a.keyed_; })) {
                track->erase(it);
            } else {
                it->second.curves_ = axes;
            }
        }
        if (q.modifier_ != 1) {
            bool  fresh = !track->contains(q.pivot_);
            auto& p     = (*track)[q.pivot_];
            auto  axes  = shape(p);
            if (fresh) {
                for (auto& a : *axes) {
                    a.keyed_ = false;
                }
                p.interpolation_ = R::Interpolation(v.interpolation_);
            }
            auto& h  = (*axes)[axis];
            h.keyed_ = true;
            if (q.modifier_ != 2) {
                h.bezier_ = q.local_axis_;
                h.in_     = {q.delta_.x, unit * q.delta_.y};
                h.out_    = {q.factors_.x, unit * q.factors_.y};
            }
            if (axis >= 6 && q.value_ <= 0) {
                v.status_ = "@rigInvalid";
                return;
            }
            p.SetChannel(axis, q.value_ * unit);
            p.curves_ = axes;
        }
        data.keys_[id()] = track;
        Transaction([&] { return Accept(s->SetClip(data)) && Accept(s->SetFrame(q.pivot_)); });
    }

    void EditKeys(const RigRequest& q) {
        if (!v.Posing() || !v.tracks_ || q.selection_.empty()) {
            return;
        }
        const bool erase = q.op_ == Op::TRACK_ERASE, copy = q.op_ == Op::TRACK_DUPLICATE;
        const bool ease  = q.op_ == Op::TRACK_EASING;
        const bool scale = q.op_ == Op::TRACK_SCALE;
        if (scale && (!std::isfinite(q.scale_) || std::abs(q.scale_) > 10000 || q.pivot_ < 0 ||
                      q.pivot_ > v.end_)) {
            return;
        }
        auto destination = [&](int f) {
            if (erase || ease) {
                return f;
            }
            return scale ? q.pivot_ + int(std::round((f - q.pivot_) * q.scale_)) : f + q.index_;
        };
        if (ease && unsigned(q.index_) > 2) {
            return;
        }
        int                          newEnd = v.end_;
        std::map<int, std::set<int>> grouped;
        for (auto [row, f] : q.selection_) {
            if (unsigned(row) >= bones.size() ||
                !std::ranges::binary_search((*v.tracks_)[row], f) || destination(f) < 0 ||
                destination(f) > (copy ? 10000 : v.end_)) {
                return;
            }
            newEnd = std::max(newEnd, destination(f));
            grouped[row].insert(f);
        }
        auto data = s->CaptureClip();
        for (const auto& [row, times] : grouped) {
            std::set<int> occupied;
            for (int f : times) {
                auto to = destination(f);
                if (!occupied.insert(to).second ||
                    (std::ranges::binary_search((*v.tracks_)[row], to) &&
                     (copy || !times.contains(to)))) {
                    v.status_ = "@timeConflict";
                    return;
                }
            }
            auto modify = [&](auto& source) {
                using Track =
                    std::remove_const_t<typename std::decay_t<decltype(source)>::element_type>;
                auto dest = std::make_shared<Track>(*source);
                if (!copy) {
                    for (int f : times) {
                        dest->erase(f);
                    }
                }
                if (!erase) {
                    for (int f : times) {
                        if (auto it = source->find(f); it != source->end()) {
                            auto value = it->second;
                            if (ease) {
                                value.interpolation_ = R::Interpolation(q.index_);
                            }
                            if constexpr (std::is_same_v<Track, R::Track>) {
                                if (value.curves_ && (ease || (scale && q.scale_ < 0))) {
                                    auto axes = std::make_shared<R::Pose::Curves>(*value.curves_);
                                    for (auto& a : *axes) {
                                        if (ease) {
                                            a.bezier_ = false;
                                            a.in_ = a.out_ = {1. / 3., 0};
                                        } else {
                                            std::swap(a.in_, a.out_);
                                        }
                                    }
                                    value.curves_ = axes;
                                }
                            }
                            (*dest)[destination(f)] = value;
                        }
                    }
                }
                source = std::move(dest);
            };
            modify(data.keys_[row]);
            if (auto it = data.follows_.find(row); it != data.follows_.end()) {
                modify(it->second.keys_);
            }
            if (auto it = data.goals_.find(row); it != data.goals_.end()) {
                modify(it->second.keys_);
            }
        }
        const int at = erase || ease ? v.frame_ : std::clamp(int(q.value_), 0, newEnd);
        Transaction([&] { return Accept(s->SetClip(data)) && Accept(s->SetFrame(at)); });
        if (v.status_.empty()) {
            v.end_ = newEnd;
        }
        if (ease && v.status_.empty()) {
            v.interpolation_ = q.index_;
        }
    }

    // Pin the current effector in mesh space over the preview range. Work on
    // one candidate track and let the solver validate it before committing.
    void PinContact() {
        if (!v.Posing() || v.Sequence() || !v.HasIK()) {
            return;
        }
        const int lo = v.preview_start_, hi = v.preview_end_;
        if (hi <= lo || v.frame_ < lo || v.frame_ > hi) {
            v.status_ = "@rigPinRange";
            return;
        }
        auto  clip             = s->CaptureClip();
        auto& goal             = clip.goals_.at(id());
        auto  track            = std::make_shared<R::IKTrack>(*goal.keys_);
        auto  pin              = goal.control_;
        pin.position_          = s->EvaluatedBones()[id()].tail_;
        pin.influence_         = 1.;
        const double tolerance = std::max(goal.constraint_.tolerance_, 1.e-6 * v.length_);
        Transaction([&] {
            // Sample against the untouched clip, including the original constraint
            // if this is its first key. Keep both neighboring frames intact.
            for (int f : {lo - 1, lo, hi, hi + 1}) {
                if (f < 0 || f > v.end_ || track->contains(f)) {
                    continue;
                }
                if (!Accept(s->SetFrame(f))) {
                    v.issue_frame_ = f;
                    return false;
                }
                track->emplace(f, *s->GetIKTarget(id()));
            }
            for (auto it = track->lower_bound(lo); it != track->end() && it->first <= hi; ++it) {
                it->second.position_  = pin.position_;
                it->second.influence_ = 1.;
            }
            (*track)[v.frame_] = pin;
            goal.control_      = pin;
            goal.keys_         = track;
            if (!Accept(s->SetClip(clip))) {
                return false;
            }
            std::vector<R::BoneTransform> pose;
            for (int f = lo; f <= hi; ++f) {
                if (!s->Sample(f, pose) ||
                    glm::distance(pose[id()].tail_, pin.position_) > tolerance) {
                    v.issue_frame_ = f;
                    v.status_      = "@rigPinFail";
                    return false;
                }
            }
            return true;
        });
    }

    void Seek(int frame) {
        if (!s || !v.Posing()) {
            return;
        }
        if (v.Sequence()) {
            Mix(*clips, v.clip_, std::clamp(frame, 0, v.end_), false);
        } else {
            const int dest = std::clamp(frame, 0, v.end_);
            if (!v.modified_.empty() && !v.playing_ && dest == v.frame_) {
                return;
            }
            if (Accept(s->SetFrame(dest)) && !v.modified_.empty()) {
                recoverOnSeek = true;
                v.modified_.clear();
            }
        }
    }

    // The style belongs to the skeleton. Selection edits detach only the
    // small metadata array and share the immutable animation tracks.
    void Customize(const RigRequest& q) {
        if (!std::isfinite(q.value_) || std::abs(q.value_) > 1000) {
            return;
        }
        int n = int(std::round(q.value_));
        if (q.op_ == Op::CONTROL && q.index_ == 3) {
            if (n >= 1 && n <= 4) {
                v.hidden_groups_ ^= 1 << n;
            }
            if (n == 0) {
                v.hidden_groups_ = 0;
            }
            return;
        }
        auto next = std::make_shared<RigClips>(*clips);
        next->controls_.resize(bones.size());
        bool changed = false;
        for (auto i : v.selected_) {
            auto& style  = next->controls_[i];
            auto  before = style;
            if (q.op_ == Op::RESET_CONTROL) {
                style = {};
            } else if (q.op_ == Op::FIELD && q.index_ == 30) {
                style.size_ = std::clamp(n, 40, 200);
            } else if (q.index_ == 0 && unsigned(n) <= 7) {
                style.form_ = Control::Form(n);
            } else if (q.index_ == 1 && unsigned(n) <= 5) {
                style.tint_ = n;
            } else if (q.index_ == 2 && unsigned(n) <= 4) {
                style.group_ = n;
            } else if (q.index_ == 4 && unsigned(n) <= 200) {
                style.shift_ = n - 100;
            }
            changed |= style != before;
        }
        if (changed) {
            clips      = next;
            v.widgets_ = true;
            v.hidden_  = false;
        }
    }

    void Studio(const RigRequest& q) {
        if (!s || !v.Posing() || v.Sequence()) {
            return;
        }
        const auto op = q.op_;
        if (op == Op::DESIGN) {
            v.design_      = !v.design_;
            v.pick_target_ = false;
            if (v.design_) {
                v.widgets_ = true;
                v.hidden_  = false;
            }
        } else if (op == Op::PICK_TARGET) {
            v.pick_target_ = !v.pick_target_;
        } else if (op == Op::SWITCH_IK) {
            if (!v.Connected()) {
                v.status_ = "@rigIKFail";
                return;
            }
            if (auto result = s->SwitchIK(id()); Accept(result)) {
                const auto root = s->GetIK(id())->root_;
                for (auto i = unsigned(id());; i = bones[i].parent_) {
                    keyed.push_back(i);
                    if (i == root) {
                        break;
                    }
                }
            } else if (result.status_ == R::Status::CONFLICT) {
                v.status_ = "@rigLinkConflict";
            }
        } else if (op >= Op::AIM && op <= Op::HOLD) {
            if (unsigned(v.target_) >= bones.size() || v.target_ == id()) {
                return;
            }
            auto mode = R::Follow::Mode(int(op) - int(Op::AIM));
            if (v.follow_ == int(mode)) {
                return;
            }
            auto result = s->Attach(id(), v.target_, mode);
            if (!Accept(result) && result.status_ != R::Status::UNSAFE_MESH) {
                v.status_ = "@rigLinkConflict";
            }
        } else if (
            op == Op::UNLINK || op == Op::KEY_FOLLOW || (op == Op::FIELD && q.index_ == 31)) {
            if (!s->GetFollow(id()) || !std::isfinite(q.value_)) {
                return;
            }
            auto clip = s->CaptureClip();
            if (op == Op::UNLINK) {
                clip.follows_.erase(id());
            } else {
                auto& f = clip.follows_.at(id());
                if (op == Op::FIELD) {
                    f.influence_ = std::clamp(q.value_ * .01, 0., 1.);
                }
                if (op == Op::KEY_FOLLOW || v.auto_key_) {
                    KeyFollow(f);
                }
            }
            if (Accept(s->SetClip(clip))) {
                targetOwner = -1;
            }
        } else {
            Customize(q);
        }
    }

    void Execute(const RigRequest& q) {
        if (q.op_ == Op::OPEN) {
            if (!valid) {
                Open();
            }
            return;
        }
        if (!valid) {
            return;
        }
        auto op         = q.op_;
        v.confirm_exit_ = false;
        if (op == Op::CANCEL) {
            v.playing_      = false;
            v.confirm_exit_ = true;
            return;
        }
        if (op == Op::KEEP_EDITING) {
            return;
        }
        if (op == Op::MIRROR_EDIT && !s) {
            v.symmetry_ = !v.symmetry_;
            return;
        }
        if (op == Op::WIDGETS || op == Op::ISOLATE || op == Op::MIRROR_EDIT) {
            if (v.Posing() && !v.Sequence()) {
                auto& flag = op == Op::WIDGETS   ? v.widgets_
                             : op == Op::ISOLATE ? v.isolate_
                                                 : v.mirror_edit_;
                flag       = !flag;
                v.hidden_  = false;
            }
            return;
        }
        if (op == Op::HIDE_RIG || op == Op::MOTION_PATH || op == Op::GHOSTS) {
            if (v.Posing()) {
                if (op == Op::HIDE_RIG) {
                    v.hidden_ = !v.hidden_;
                } else {
                    v.hidden_  = false;
                    auto& flag = op == Op::MOTION_PATH ? v.path_ : v.ghosts_;
                    flag       = !flag;
                }
            }
            return;
        }
        if (op != Op::TICK && op != Op::PLAY && op != Op::REVERSE && op != Op::LOOP) {
            v.playing_ = false;
        }
        if ((stroke || drag) && op != Op::MOVE && op != Op::RELEASE && op != Op::ABORT) {
            return;
        }
        if (op == Op::PAINT_NEXT || op == Op::PAINT_PREVIOUS || op == Op::PAINT_ALL) {
            if (!s || !v.Painting() || parts.empty()) {
                return;
            }
            v.sampling_ = v.picking_bone_ = false;
            const int count               = int(parts.size());
            v.paint_part_                 = op == Op::PAINT_ALL    ? -1
                                            : op == Op::PAINT_NEXT ? (v.paint_part_ + 1) % count
                                            : v.paint_part_ <= 0   ? count - 1
                                                                   : v.paint_part_ - 1;
            return;
        }
        if (op == Op::SAMPLE_WEIGHTS) {
            if (!v.Painting() || !s) {
                return;
            }
            v.picking_bone_ = false;
            if (!q.index_) {
                v.sampling_      = !v.sampling_;
                v.sample_vertex_ = -1;
            } else if (JointAt(q.ray_, &v.sample_vertex_)) {
                v.sampling_ = false;
            } else {
                v.status_ = "@rigClickMesh";
            }
            return;
        }
        if (op != Op::MOVE && op != Op::RELEASE) {
            v.sampling_ = false;
        }
        if (op == Op::FLEX || op == Op::FLEX_RESET || op == Op::FLEX_AXIS || op == Op::LOCAL_BIND ||
            op == Op::MIRROR_WEIGHTS) {
            if (!v.Painting() || !s) {
                return;
            }
            v.picking_bone_ = false;
            if (op == Op::FLEX_RESET) {
                v.bend_ = 0;
            }
            if (op == Op::FLEX_AXIS) {
                v.bend_axis_ = v.bend_axis_ == 0 ? 2 : 0;
            }
            if (op == Op::FLEX && std::isfinite(q.value_)) {
                if (!v.bend_) {
                    v.bend_bone_ = id();
                }
                v.bend_ = int(std::clamp(q.value_, -135., 135.));
            }
            if (op == Op::LOCAL_BIND) {
                std::vector<uint32_t> vertices;
                for (uint32_t i = PieceStart(); i < PieceEnd(); ++i) {
                    if (std::ranges::any_of(s->GetWeights(i), [&](auto w) {
                            return w.bone_ == uint32_t(id()) && w.weight_ > 0;
                        })) {
                        vertices.push_back(i);
                    }
                }
                if (vertices.empty()) {
                    v.status_ = "@rigNoPairs";
                } else {
                    dirty = RefreshSkin(vertices);
                }
            }
            if (op == Op::MIRROR_WEIGHTS) {
                MirrorWeights();
            }
            return;
        }
        if (op == Op::PICK_WEIGHT_BONE) {
            if (v.Painting()) {
                v.picking_bone_ = !v.picking_bone_;
            }
            return;
        }
        if (op == Op::PLACE_JOINT) {
            PlaceJoint(q.ray_);
            return;
        }
        if (op == Op::DRAW_CHAIN) {
            if (!s && !rest.original_) {
                v.drawing_chain_ = !v.drawing_chain_;
                v.first_joint_.reset();
            }
            return;
        }
        if (op != Op::MOVE && op != Op::RELEASE) {
            v.picking_bone_  = false;
            v.drawing_chain_ = false;
            v.first_joint_.reset();
        }
        if (op == Op::BIPED) {
            Biped();
            return;
        }
        if (op >= Op::DESIGN || (op == Op::FIELD && (q.index_ == 30 || q.index_ == 31))) {
            Studio(q);
            return;
        }
        if (op == Op::SELECT && v.pick_target_) {
            if (unsigned(q.index_) < bones.size() && q.index_ != id()) {
                v.target_      = q.index_;
                v.pick_target_ = false;
            }
            return;
        }
        if (v.Sequence() && v.Posing()) {
            if ((op >= Op::STRIP_REVERSE && op <= Op::STRIP_SOLO) ||
                (op == Op::FIELD && q.index_ >= 26 && q.index_ <= 29)) {
                SequenceOp(q);
                return;
            }
            if (op == Op::FIELD && (q.index_ == 19 || q.index_ == 20)) {
                auto& strip = v.strips_[v.strip_];
                if (!std::isfinite(q.value_) || q.value_ < 0 || q.value_ > 10000) {
                    return;
                }
                int        value = int(std::round(q.value_));
                RigRequest change{
                    Op::EDIT_STRIP, v.strip_, double(q.index_ == 20 ? value : strip.length_)};
                change.pivot_ = q.index_ == 19 ? value : strip.start_;
                SequenceOp(change);
                return;
            }
            if (op == Op::PRESS && unsigned(q.index_) < bones.size()) {
                Select(q.index_);
                return;
            }
            if ((op >= Op::PRESS && op <= Op::ABORT) ||
                (op >= Op::TRANSLATE && op <= Op::CLEAR_SCALE) ||
                (op >= Op::COPY_POSE && op <= Op::TRACK_SCALE) || op == Op::FIELD || op == Op::IK ||
                op == Op::RESET || (op >= Op::INSERT && op <= Op::AUTO_KEY) ||
                (op >= Op::TRACK_MOVE && op <= Op::TRACK_EASING)) {
                return;
            }
        }
        if ((op >= Op::SEQUENCE && op <= Op::COPY_STRIP) || op == Op::OPEN_SOURCE ||
            op == Op::RETURN_SEQUENCE) {
            SequenceOp(q);
            return;
        }
        if (op >= Op::PRESS && op <= Op::ABORT) {
            Pointer(q);
            return;
        }
        if (op >= Op::STRUCTURE && op <= Op::ANIMATION) {
            auto stage     = RigStage(int(op) - int(Op::STRUCTURE));
            v.parent_menu_ = false;
            v.hidden_      = false;
            if (stage == RigStage::STRUCTURE && s) {
                Suspend();
            }
            if (stage != RigStage::STRUCTURE && !s && rest.original_ && !Resume()) {
                return;
            }
            if (stage == RigStage::WEIGHTS) {
                Select(id());
            }
            if (stage != RigStage::STRUCTURE && !s) {
                v.status_ = "@rigBindFirst";
                return;
            }
            v.stage_ = stage;
            dirty    = true;
            return;
        }
        switch (op) {
        case Op::SELECT:
            if (q.index_ >= 0 && q.index_ < int(bones.size())) {
                Select(q.index_);
                dirty |= v.Painting();
            }
            return;
        case Op::FIELD: Field(q.index_, q.value_); return;
        case Op::APPLY:
            if (rest.original_) {
                if (!Resume()) {
                    return;
                }
                v.stage_ = RigStage::POSE;
            }
            Apply();
            return;
        case Op::SELECT_GROUP:
        case Op::SELECT_ALL:
        case Op::SELECT_PARENT:
        case Op::SELECT_CHILD:
        case Op::SELECT_CHAIN:  Group(q); return;
        case Op::PARENT_MENU:   v.parent_menu_ = !v.parent_menu_; return;
        case Op::CURVES:        v.graph_ = !v.graph_; return;
        case Op::RECOVER_POSE:
            if (v.recover_ >= 0) {
                History(true);
            }
            return;
        case Op::UNDO:
        case Op::REDO: History(op == Op::UNDO); return;
        default:       break;
        }
        if (op == Op::STICK) {
            v.stick_ = !v.stick_;
            return;
        }
        if (op == Op::AXES) {
            v.axes_ = !v.axes_;
            return;
        }
        if (!s || op == Op::UNBIND) {
            StructureOp(q);
            return;
        }
        if (op >= Op::NEW_CLIP && op <= Op::REMOVE_CLIP) {
            EditClips(q);
            return;
        }
        if (op == Op::TRANSLATE || op == Op::ROTATE || op == Op::SCALE) {
            v.tool_ = op == Op::SCALE ? Tool::SCALE : op == Op::ROTATE ? Tool::ROTATE : Tool::MOVE;
            return;
        }
        if (op == Op::RESET || (op >= Op::CLEAR_LOCATION && op <= Op::CLEAR_SCALE) ||
            (op >= Op::COPY_POSE && op <= Op::FLIP_POSE)) {
            PoseCommand(op);
            return;
        }
        if (op == Op::TRACK_SEEK) {
            if (unsigned(q.index_) < bones.size()) {
                Select(q.index_);
            }
            Seek(int(q.value_));
            return;
        }
        if (op == Op::COPY_KEYS || op == Op::PASTE_KEYS) {
            Clipboard(q);
            return;
        }
        if (op == Op::EDIT_CURVE) {
            EditCurve(q);
            return;
        }
        if ((op >= Op::TRACK_MOVE && op <= Op::TRACK_EASING) || op == Op::TRACK_SCALE) {
            EditKeys(q);
            return;
        }
        if (op == Op::PIN_IK) {
            PinContact();
            return;
        }
        if (op == Op::RANGE_IN || op == Op::RANGE_OUT) {
            if (op == Op::RANGE_IN) {
                v.preview_start_ = std::min(v.frame_, v.end_ - 1);
                if (v.preview_end_ <= v.preview_start_) {
                    v.preview_end_ = v.end_;
                }
            } else {
                v.preview_end_ = std::max(1, v.frame_);
                if (v.preview_start_ >= v.preview_end_) {
                    v.preview_start_ = 0;
                }
            }
            return;
        }
        if (op == Op::PREVIEW_RANGE || op == Op::CLEAR_RANGE) {
            v.preview_start_ = op == Op::CLEAR_RANGE ? 0 : std::clamp(q.index_, 0, v.end_ - 1);
            v.preview_end_   = op == Op::CLEAR_RANGE
                                   ? -1
                                   : std::clamp(int(q.value_), v.preview_start_ + 1, v.end_);
            return;
        }
        if (op >= Op::DRAW && op <= Op::SMOOTH) {
            v.brush_ = int(op) - int(Op::DRAW);
            return;
        }
        if (op >= Op::AXIS_X && op <= Op::AXIS_Z) {
            v.axis_ = int(op) - int(Op::AXIS_X);
            return;
        }
        if (op >= Op::LINEAR && op <= Op::EASE) {
            v.interpolation_ = int(op) - int(Op::LINEAR);
            if (keys.contains(v.frame_)) {
                Transaction([&] { return Key(id()); });
            }
            return;
        }
        switch (op) {
        case Op::DUAL:
            Accept(s->SetSkinning(v.dual_ ? R::Skinning::LINEAR : R::Skinning::DUAL_QUATERNION));
            break;
        case Op::LOCK: Accept(s->Lock(id(), !v.locked_)); break;
        case Op::REFRESH:
            if (v.paint_part_ < 0) {
                dirty = RefreshSkin();
            }
            break;
        case Op::DIAGNOSTIC:
            v.diagnostic_ = !v.diagnostic_;
            dirty         = true;
            break;
        case Op::IK:
            if (!v.Connected()) {
                v.status_ = "@rigIKFail";
                break;
            }
            Transaction([&] {
                if (s->GetIK(id())) {
                    if (v.ik_enabled_ && !v.HasIK() && !Accept(s->MatchIK(id(), false))) {
                        return false;
                    }
                    return Accept(s->MatchIK(id(), !v.HasIK()));
                }
                R::IKConstraint ik;
                ik.root_             = bones[id()].parent_;
                ik.target_.position_ = s->EvaluatedBones()[id()].tail_;
                ik.clamp_            = true;
                ik.enabled_          = false;
                if (!Accept(s->SetIK(id(), ik)) || !Accept(s->MatchIK(id(), true))) {
                    v.status_ = "@rigIKFail";
                    for (int i = id(); i >= 0; i = v.bones_[i].parent_) {
                        const auto scale = s->GetPose(i)->scale_;
                        if (std::abs(scale.x - scale.y) > 1.e-9 ||
                            std::abs(scale.x - scale.z) > 1.e-9) {
                            v.status_ = "@rigIKScale";
                            break;
                        }
                    }
                    return false;
                }
                // Use the matched pole and roll as the unkeyed target on subsequent seeks.
                ik.target_  = *s->GetIKTarget(id());
                ik.enabled_ = true;
                return Accept(s->SetIK(id(), ik));
            });
            break;
        case Op::SEEK:     Seek(q.index_); break;
        case Op::PREVIOUS: {
            auto it = keys.lower_bound(v.frame_);
            Seek(it == keys.begin() ? 0 : *std::prev(it));
            break;
        }
        case Op::NEXT: {
            auto it = keys.upper_bound(v.frame_);
            Seek(it == keys.end() ? v.end_ : *it);
            break;
        }
        case Op::KEY_CHANGES:
            if (!v.modified_.empty() && !v.Sequence() && v.Posing()) {
                Transaction([&] {
                    return std::ranges::all_of(v.modified_, [&](int i) { return Key(i); });
                });
            }
            break;
        case Op::INSERT:
        case Op::KEY_ALL:
            Transaction([&] {
                if (op == Op::INSERT) {
                    auto selected = v.selected_;
                    if (v.mirror_edit_) {
                        for (int i : v.modified_) {
                            if (std::ranges::find(v.selected_, i) == v.selected_.end() &&
                                std::ranges::any_of(v.selected_, [&](int n) {
                                    return Counterpart(bones[n].name_) == bones[i].name_;
                                })) {
                                selected.push_back(i);
                            }
                        }
                    }
                    return std::ranges::all_of(selected, [&](int i) { return Key(i); });
                }
                for (int i = 0; i < int(bones.size()); ++i) {
                    if (!Key(i)) {
                        return false;
                    }
                }
                return true;
            });
            break;
        case Op::ERASE:
        case Op::SHIFT_KEY: {
            int from = op == Op::ERASE ? v.frame_ : q.index_,
                to   = std::clamp(int(q.value_), 0, v.end_);
            if (!keys.contains(from) || (op == Op::SHIFT_KEY && keys.contains(to))) {
                break;
            }
            Transaction([&] {
                if (auto f = s->GetFollow(id()); f && f->keys_->contains(from)) {
                    auto  clip   = s->CaptureClip();
                    auto& follow = clip.follows_.at(id());
                    auto  track  = std::make_shared<R::Follow::Track>(*follow.keys_);
                    auto  key    = track->extract(from);
                    if (op == Op::SHIFT_KEY) {
                        key.key() = to;
                        track->insert(std::move(key));
                    }
                    follow.keys_      = track;
                    follow.influence_ = follow.At(v.frame_);
                    if (!Accept(s->SetClip(clip))) {
                        return false;
                    }
                }
                auto ik = s->GetIKKeys(id());
                if (s->GetKeys(id())->contains(from) &&
                    !Accept(
                        op == Op::ERASE ? s->DeleteKey(id(), from) : s->MoveKey(id(), from, to))) {
                    return false;
                }
                if (ik && ik->contains(from) &&
                    !Accept(
                        op == Op::ERASE ? s->DeleteIKKey(id(), from)
                                        : s->MoveIKKey(id(), from, to))) {
                    return false;
                }
                return op == Op::ERASE || Accept(s->SetFrame(to));
            });
            break;
        }
        case Op::AUTO_KEY: v.auto_key_ = !v.auto_key_; break;
        case Op::LOOP:     v.loop_ = !v.loop_; break;
        case Op::PLAY:
        case Op::REVERSE:  {
            v.playing_ = !v.playing_;
            if (!v.playing_ && q.index_ == -1) {
                Seek(previewOrigin);
            }
            if (v.playing_) {
                previewOrigin = v.frame_;
                v.reverse_    = op == Op::REVERSE;
                const auto lo = v.preview_start_, hi = v.preview_end_ < 0 ? v.end_ : v.preview_end_;
                int        from = v.frame_;
                if (from < lo || from > hi || from == (v.reverse_ ? lo : hi)) {
                    from = v.reverse_ ? hi : lo;
                }
                Seek(from);
            }
            break;
        }
        case Op::TICK:
            if (v.playing_) {
                const int lo = v.preview_start_, hi = v.preview_end_ < 0 ? v.end_ : v.preview_end_;
                const int step = std::clamp(q.index_, 1, 10000);
                const int next = v.frame_ + (v.reverse_ ? -step : step);
                if (next >= lo && next <= hi) {
                    Seek(next);
                } else if (v.loop_) {
                    const int count = hi - lo + 1;
                    Seek(lo + ((next - lo) % count + count) % count);
                } else {
                    if (v.frame_ != (v.reverse_ ? lo : hi)) {
                        Seek(v.reverse_ ? lo : hi);
                    }
                    v.playing_ = false;
                }
            }
            break;
        default: break;
        }
    }

    std::shared_ptr<const RigView> Run(const RigRequest& q) {
        v.pasted_.reset();
        const bool history = q.op_ == Op::UNDO || q.op_ == Op::REDO || q.op_ == Op::RECOVER_POSE;
        keyed.clear();
        recoverOnSeek       = false;
        const auto previous = s;
        auto       beforeEdit =
            s ? Save(q.op_ == Op::RELEASE && pressed ? pressed : s->TakeSnapshot()) : Structure{};
        if (valid && q.op_ != Op::RELEASE) {
            v.status_.clear();
            v.issue_part_  = -1;
            v.issue_frame_ = -1;
        }
        Execute(q);
        if (valid) {
            if (s && s == previous && !history) {
                const bool recorded = s->UndoCount() != 0;
                if (recoverOnSeek) {
                    beforeEdit.recovery_ = v.frame_;
                }
                if (recorded && v.Posing() && !v.Sequence()) {
                    if (q.op_ == Op::FIELD &&
                        (unsigned(q.index_) < 12 || (q.index_ >= 22 && q.index_ <= 25))) {
                        Modified(id());
                    }
                    for (int index : keyed) {
                        std::erase(v.modified_, index);
                    }
                    if (q.op_ == Op::TRACK_MOVE || q.op_ == Op::TRACK_SCALE ||
                        q.op_ == Op::TRACK_ERASE || q.op_ == Op::TRACK_EASING ||
                        q.op_ == Op::TRACK_DUPLICATE || q.op_ == Op::EDIT_CURVE ||
                        q.op_ == Op::PASTE_KEYS || q.op_ == Op::SHIFT_KEY) {
                        v.modified_.clear();
                    }
                    if (q.op_ == Op::ERASE) {
                        std::erase(v.modified_, id());
                    }
                }
                if (recoverOnSeek || recorded || clips != beforeEdit.clips_ ||
                    v.end_ != beforeEdit.end_ || v.fps_ != beforeEdit.fps_ ||
                    v.loop_ != beforeEdit.loop_) {
                    Remember(std::move(beforeEdit));
                }
                if (recorded) {
                    (void)s->RemoveOldestHistory(s->UndoCount());
                    v.tracks_.reset();
                }
            }
            if (q.op_ == Op::RELEASE || q.op_ == Op::ABORT) {
                pressed.reset();
            }
            UpdateTrial();
            Describe();
            v.influences_.clear();
            if (v.Painting() && s && unsigned(v.sample_vertex_) < PieceEnd() - PieceStart()) {
                for (auto w : PaintSession().GetWeights(v.sample_vertex_)) {
                    v.influences_.emplace_back(int(w.bone_), w.weight_);
                }
                std::ranges::sort(
                    v.influences_, [](auto a, auto b) { return a.second > b.second; });
            } else if (!v.Painting() || !s) {
                v.sample_vertex_ = -1;
                v.sampling_      = false;
            }
            if (q.op_ != Op::APPLY || !v.status_.empty()) {
                Surface();
            }
        }
        return std::make_shared<const RigView>(v);
    }
};

RigEditor::RigEditor(
    std::shared_ptr<const Cage>        cage,
    bool                               smooth,
    std::shared_ptr<const std::string> saved)
    : draft_(std::make_unique<Draft>()) {
    draft_->cage   = std::move(cage);
    draft_->smooth = smooth;
    draft_->saved  = std::move(saved);
}

RigEditor::RigEditor(std::vector<RigPart> parts) : draft_(std::make_unique<Draft>()) {
    draft_->parts = std::move(parts);
}

RigEditor::~RigEditor() = default;

std::shared_ptr<const Nerion::Geometry> RigEditor::Sample(double seconds) {
    auto& draft = *draft_;
    if (!draft.valid || !draft.s || !std::isfinite(seconds)) {
        return {};
    }
    auto& session  = *draft.s;
    bool  animated = draft.v.Sequence();
    for (size_t i = 0; i < draft.bones.size(); ++i) {
        auto track = session.GetIKKeys(i);
        auto f     = session.GetFollow(i);
        if (!session.GetKeys(i)->empty() || (track && !track->empty()) ||
            (f && !f->keys_->empty())) {
            animated = true;
            break;
        }
    }
    if (!animated) {
        return {};
    }
    auto time = std::max(0., seconds * draft.v.fps_);
    if (draft.v.loop_ && time >= draft.v.end_ + 1) {
        time = std::fmod(time, draft.v.end_ + 1.);
    }
    time = std::min(time, double(draft.v.end_));
    if (draft.v.Sequence() ? !draft.Mix(*draft.clips, draft.v.clip_, time, false)
                           : !session.SetFrame(time)) {
        return {};
    }
    draft.Surface();
    return draft.v.preview_->display_;
}

std::shared_ptr<const RigView> RigEditor::Paint(std::span<const RigRequest> samples) {
    if (samples.empty() || !draft_->stroke) {
        return std::make_shared<const RigView>(draft_->v);
    }
    for (auto& sample : samples.first(samples.size() - 1)) {
        draft_->Dab(sample);
    }
    return draft_->Run(samples.back());
}

std::shared_ptr<const RigView> RigEditor::Run(const RigRequest& q) {
    return draft_->Run(q);
}
}
