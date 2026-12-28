/** @file rig-rest.cc
 * @brief Validate every action on a private binding before replacing the live session.
 */
#include "rig-rest.h"
#include "soup/soup.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace R = TS::Rig;

std::shared_ptr<R::Session> RigRest::Restore(
    std::span<const R::Bone> bones,
    RigClips&                actions,
    std::span<const size_t>  ends) const {
    auto output = session_;
    if (!output || source_.size() != bones.size()) {
        return {};
    }
    if (output->TakeSnapshot() != original_ && !output->Rollback(original_)) {
        return {};
    }
    auto                   old = output->Bones();
    std::vector<R::BoneId> map(old.size(), R::kNoBone);
    bool                   same = old.size() == bones.size();
    for (uint32_t i = 0; i < bones.size(); ++i) {
        const auto id = source_[i];
        if (id == R::kNoBone) {
            same = false;
            continue;
        }
        if (id >= old.size() || map[id] != R::kNoBone) {
            return {};
        }
        map[id]       = i;
        const auto &a = old[id], &b = bones[i];
        same &= i == id && a.name_ == b.name_ && a.head_ == b.head_ && a.tail_ == b.tail_ &&
                a.roll_ == b.roll_ && a.parent_ == b.parent_ && a.keep_offset_ == b.keep_offset_;
    }
    if (!same) {
        auto                    next = std::make_shared<R::Session>();
        auto                    mesh = output->Rest();
        std::vector<R::Weights> weights(mesh->Vertices().View().size());
        for (size_t i = 0; i < weights.size(); ++i) {
            for (auto inf : output->GetWeights(i)) {
                inf.bone_ = map[inf.bone_];
                if (inf.bone_ == R::kNoBone) {
                    return {};
                }
                weights[i].push_back(inf);
            }
        }
        if (!next->BindObjects(*mesh, ends, bones, weights) || !next->BeginEdit() ||
            !next->SetSkinning(output->GetSkinning())) {
            return {};
        }
        for (uint32_t j = 0; j < map.size(); ++j) {
            if (output->IsLocked(j) && (map[j] == R::kNoBone || !next->Lock(map[j], true))) {
                return {};
            }
        }
        for (auto& action : actions.items_) {
            auto  data   = std::make_shared<R::AnimationClip>();
            auto& src    = *action.data_;
            data->frame_ = src.frame_;
            for (auto& [owner, follow] : src.follows_) {
                if (map[owner] == R::kNoBone || map[follow.target_] == R::kNoBone) {
                    return {};
                }
                auto& f = data->follows_[map[owner]] = follow;
                f.target_                            = map[follow.target_];
            }
            data->pose_.resize(bones.size());
            data->keys_.resize(bones.size(), std::make_shared<const R::Track>());
            for (uint32_t j = 0; j < map.size(); ++j) {
                auto i = map[j];
                if (i == R::kNoBone) {
                    if (!src.keys_[j]->empty() || src.goals_.contains(j)) {
                        return {};
                    }
                    continue;
                }
                if (RigConnected(bones, i) && !RigConnected(old, j)) {
                    if (src.pose_[j].translation_ != glm::dvec3(0)) {
                        return {};
                    }
                    for (const auto& [frame, key] : *src.keys_[j]) {
                        if (key.translation_ != glm::dvec3(0)) {
                            return {};
                        }
                        for (int axis = 0; axis < 3; ++axis) {
                            auto h = key.Handle(axis);
                            if (h.bezier_ && (h.in_.y != 0 || h.out_.y != 0)) {
                                return {};
                            }
                        }
                    }
                }
                data->pose_[i] = src.pose_[j];
                data->keys_[i] = src.keys_[j];
                if (auto found = src.goals_.find(j); found != src.goals_.end()) {
                    auto& goal = data->goals_[i] = found->second;
                    auto  root                   = map[goal.constraint_.root_];
                    if (root >= i) {
                        return {};
                    }
                    for (auto joint = i; joint != root; joint = bones[joint].parent_) {
                        if (!RigConnected(bones, joint)) {
                            return {};
                        }
                    }
                    goal.constraint_.root_ = root;
                }
            }
            if (!next->SetClip(*data)) {
                return {};
            }
            action.data_ = std::move(data);
        }
        if (!next->SetClip(*actions.items_[actions.active_].data_) || !next->EndEdit()) {
            return {};
        }
        output = std::move(next);
    }
    (void)output->RemoveOldestHistory(output->UndoCount());
    output->SetPlaybackCache(32u << 20);
    return output;
}
}
