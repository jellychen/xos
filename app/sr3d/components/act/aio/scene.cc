/**
 * @file scene.cc
 * @brief Resolve hierarchy intents and retain renderer ordering across tree operations.
 */
#include "c.h"
#include "scene-clipboard.h"
#include "app/sr3d/event/scene-focus.h"
#include "app/sr3d/components/res/assets.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {
using Kind = SceneRequest::Kind;

/** @brief Collect selected leaves and the independent folder selection. */
std::set<SceneId> Selection(const State& state) {
    auto ids = state.scene_extra_;
    for (const auto& row : state.scene_.rows_) {
        if ((row.kind_ == SceneKind::OBJECT && state.selected_objects_.contains(row.index_)) ||
            (row.kind_ == SceneKind::LIGHT && state.active_light_ == row.index_)) {
            ids.insert(row.id_);
        }
    }
    return ids;
}

/** @brief Route only movable objects to the viewport transformer. */
void SelectRows(State& state, const std::set<SceneId>& ids, SceneId lead) {
    std::vector<int> selected;
    state.scene_extra_.clear();
    state.active_light_ = -1;
    state.tab_          = 0;
    for (const auto& row : state.scene_.rows_) {
        if (!ids.contains(row.id_)) {
            continue;
        }
        if (row.kind_ == SceneKind::OBJECT && state.Movable(row.index_)) {
            if (row.id_ == lead || selected.empty()) {
                state.active_ = row.index_;
            }
            selected.push_back(row.index_);
        } else if (row.kind_ == SceneKind::LIGHT && ids.size() == 1) {
            state.active_light_ = row.index_;
            state.tool_         = ViewportTool::SELECT;
            if (state.mode_ == Mode::RENDER) {
                state.render_guides_ = true;
            }
        } else {
            state.scene_extra_.insert(row.id_);
        }
    }
    state.selected_objects_ = ObjectIds(std::move(selected));
    if (!state.CanFinish()) {
        state.finish_split_ = 0;
        state.eyedropper_   = false;
    }
}

/** @brief Return a unique localized sibling name for the creation editor. */
std::string FolderName(const SceneOutline& tree) {
    const auto            base = Translate("@sceneFolder");
    std::set<std::string> names;
    for (const auto& row : tree.rows_) {
        if (row.kind_ == SceneKind::FOLDER) {
            names.insert(row.alias_);
        }
    }
    auto name = base;
    for (int n = 2; names.contains(name); ++n) {
        name = base + " " + std::to_string(n);
    }
    return name;
}
}

/**
 * @brief Keep UI changes and renderer changes on the same document transaction.
 * @param request Intent delivered on the UI sequence.
 */
void AioController::ManageScene(const SceneRequest& request) {
    const auto bus = events_.lock();
    if (!bus || replaying_) {
        return;
    }
    if (request.kind_ == Kind::READ) {
        view_->PublishScene();
        return;
    }
    auto      state  = model_.Get();
    auto&     tree   = state.scene_;
    auto      target = request.target_;
    auto      ids    = request.ids_;
    const int index  = tree.Find(target);
    if ((target && index < 0) || state.project_busy_ || state.mesh_busy_ || state.preview_) {
        return;
    }
    const auto kind = request.kind_;
    if (kind == Kind::REVEAL) {
        if (!target) {
            target = state.LampSelected() ? tree.Id(SceneKind::LIGHT, state.active_light_)
                     : !state.selected_objects_.empty() ? tree.Id(SceneKind::OBJECT, state.active_)
                     : !state.scene_extra_.empty()      ? *state.scene_extra_.begin()
                                                        : 0;
        }
        if (!tree.Reveal(target)) {
            return;
        }
        state.expanded_ = true;
        state.filter_   = 0;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        bus->Publish(SceneFocus{target});
        return;
    }
    if (kind == Kind::EXPAND) {
        if (index < 0 || tree.rows_[index].kind_ != SceneKind::FOLDER) {
            return;
        }
        auto& row     = tree.rows_[index];
        row.expanded_ = !row.expanded_;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (!state.ViewportReady() || state.eyedropper_ ||
        (!state.ObjectReady() &&
         (kind == Kind::MOVE || kind == Kind::CREATE || kind == Kind::REMOVE ||
          kind == Kind::COPY || kind == Kind::PASTE || kind == Kind::GROUP))) {
        return;
    }
    if (!ids.empty() && std::ranges::count_if(tree.rows_, [&](const auto& row) {
                            return ids.contains(row.id_);
                        }) != std::ptrdiff_t(ids.size())) {
        return;
    }
    std::shared_ptr<ObjectRemoval> removal;
    auto                           before = state;
    switch (kind) {
    case Kind::SELECT:
        SelectRows(state, ids, target);
        /*
         * Queued selection requests can arrive after the tree or another publisher
         * already applied the same selection. Preserve the live inspector and history.
         */
        if (state.active_ == before.active_ &&
            state.selected_objects_ == before.selected_objects_ &&
            state.scene_extra_ == before.scene_extra_ &&
            state.active_light_ == before.active_light_ && state.tab_ == before.tab_ &&
            state.tool_ == before.tool_ && state.render_guides_ == before.render_guides_ &&
            state.finish_split_ == before.finish_split_ &&
            state.eyedropper_ == before.eyedropper_) {
            return;
        }
        break;
    case Kind::COPY: {
        if (ids.empty()) {
            return;
        }
        auto copy = std::make_shared<SceneClipboard>();
        for (int i = 0; i < int(tree.rows_.size());) {
            const auto& rows = std::as_const(tree.rows_);
            if (!ids.contains(rows[i].id_)) {
                ++i;
                continue;
            }
            const int base = rows[i].depth_;
            const int end = tree.End(i);
            for (; i < end; ++i) {
                auto row = rows[i];
                row.depth_ -= base;
                const auto source = row.index_;
                if (row.kind_ == SceneKind::OBJECT) {
                    const auto& item = before.objects_[source];
                    row.index_ = int(copy->objects_.size());
                    bus->Publish(ReadSceneCopy{source, [&](ModelImport data, SavedTransform pose) {
                        data.name_ = item.name_;
                        data.reference_ = item.reference_;
                        copy->geometry_.push_back(std::move(data));
                        copy->poses_.push_back(pose);
                    }});
                    if (copy->poses_.size() != copy->objects_.size() + 1) {
                        return;
                    }
                    copy->objects_.push_back(item);
                } else if (row.kind_ == SceneKind::LIGHT) {
                    row.index_ = int(copy->lamps_.size());
                    copy->lamps_.push_back(state.lighting_.lamps_[source]);
                }
                copy->rows_.push_back(std::move(row));
            }
        }
        scene_clipboard_ = std::move(copy);
        return;
    }
    case Kind::PASTE: {
        const auto copy = scene_clipboard_;
        if (!copy || copy->lamps_.size() + state.lighting_.lamps_.size() > Lighting::kLimit) {
            return;
        }
        const int first = int(state.objects_.size());
        const int light = int(state.lighting_.lamps_.size());
        const bool folder = index >= 0 && tree.rows_[index].kind_ == SceneKind::FOLDER;
        std::set<SceneId> roots;
        SceneId lead = 0;
        for (auto row : copy->rows_) {
            row.id_ = SceneOutline::NewId();
            if (!row.depth_) {
                roots.insert(row.id_);
                if (!lead) {
                    lead = row.id_;
                }
            }
            if (row.kind_ == SceneKind::OBJECT) {
                row.index_ += first;
            } else if (row.kind_ == SceneKind::LIGHT) {
                row.index_ += light;
            }
            tree.rows_.push_back(std::move(row));
        }
        if ((target && !tree.Move(roots, target, folder ? SceneDrop::INSIDE : SceneDrop::AFTER)) ||
            !tree.Valid(first + int(copy->objects_.size()), light + int(copy->lamps_.size()))) {
            return;
        }
        for (const auto& lamp : copy->lamps_) {
            state.lighting_.lamps_.push_back(lamp);
        }
        RestoreTransforms transforms;
        if (!copy->objects_.empty()) {
            removal = std::make_shared<ObjectRemoval>();
            removal->insertion_ = true;
            std::vector<int> added;
            for (std::size_t i = 0; i < copy->objects_.size(); ++i) {
                const auto& item = copy->objects_[i];
                const int at = int(state.objects_.size());
                added.push_back(at);
                state.objects_.push_back(item);
                state.vertices_ += item.vertices_;
                state.triangles_ += item.triangles_;
                state.file_bytes_ += item.bytes_;
                transforms.values_.push_back(copy->poses_[i]);
                transforms.values_.back().index_ = at;
            }
            removal->indices_ = ObjectIds(std::move(added));
            for (const auto& data : copy->geometry_) {
                if (!bus->Publish(PrimitiveAdded{data})) {
                    bus->Publish(TrimDocument{std::size_t(first)});
                    return;
                }
            }
            if (!bus->Publish(transforms)) {
                bus->Publish(TrimDocument{std::size_t(first)});
                return;
            }
        }
        state.solo_objects_.clear();
        state.expanded_ = true;
        state.filter_ = 0;
        SelectRows(state, roots, lead);
        target = lead;
        break;
    }
    case Kind::GROUP: {
        if (ids.empty() || index < 0) {
            return;
        }
        // Keep the original sibling position. Climb out of any selected ancestor.
        int anchor = index;
        int depth = tree.rows_[index].depth_;
        for (int i = index - 1; i >= 0 && depth; --i) {
            if (tree.rows_[i].depth_ < depth) {
                depth = tree.rows_[i].depth_;
                if (ids.contains(tree.rows_[i].id_)) {
                    anchor = i;
                }
            }
        }
        const auto sibling = tree.rows_[anchor].id_;
        target = tree.Insert(SceneKind::FOLDER, -1, 0, FolderName(tree));
        if (!target || !tree.Move({target}, sibling, SceneDrop::BEFORE) ||
            !tree.Move(ids, target, SceneDrop::INSIDE)) {
            return;
        }
        state.expanded_ = true;
        state.filter_ = 0;
        SelectRows(state, {target}, target);
        break;
    }
    case Kind::CREATE: {
        if (!target && state.scene_extra_.size() == 1 && state.selected_objects_.empty()) {
            const auto folder = tree.Find(*state.scene_extra_.begin());
            if (folder >= 0 && tree.rows_[folder].kind_ == SceneKind::FOLDER) {
                target = tree.rows_[folder].id_;
            }
        }
        target = tree.Insert(
            SceneKind::FOLDER,
            -1,
            target,
            request.name_.empty() ? FolderName(tree) : request.name_);
        if (!target) {
            return;
        }
        state.expanded_ = true;
        state.filter_   = 0;
        SelectRows(state, {target}, target);
        break;
    }
    case Kind::RENAME: {
        auto name = request.name_;
        name.erase(0, name.find_first_not_of(" \t\r\n"));
        name.erase(name.find_last_not_of(" \t\r\n") + 1);
        if (index < 0 || name.empty() || name.size() > 4096 ||
            name.find_first_of("\r\n") != std::string::npos ||
            name.find('\0') != std::string::npos) {
            return;
        }
        tree.rows_[index].alias_ = std::move(name);
        break;
    }
    case Kind::MOVE:
        if (!tree.Move(ids, target, request.placement_)) {
            return;
        }
        SelectRows(state, ids, *ids.begin());
        break;
    case Kind::LOCK:
    case Kind::VISIBILITY: {
        if (index < 0) {
            return;
        }
        const bool lock = kind == Kind::LOCK;
        if (ids.empty()) {
            ids.insert(target);
        }
        const auto all     = tree.Descendants(ids);
        const auto subtree = tree.Descendants({target});
        bool       enable  = false;
        for (const auto& row : tree.rows_) {
            if (!subtree.contains(row.id_)) {
                continue;
            }
            if (row.kind_ == SceneKind::OBJECT) {
                const auto& item = std::as_const(state.objects_)[row.index_];
                enable |= !(lock ? item.locked_ : item.hidden_);
            } else if (!lock && row.kind_ == SceneKind::LIGHT) {
                enable |= !state.lighting_.lamps_[row.index_].hidden_;
            }
        }
        const auto lead     = state.active_;
        const auto leadId   = tree.Id(SceneKind::OBJECT, lead);
        auto       selected = Selection(state);
        bool       refresh  = false;
        for (const auto& row : tree.rows_) {
            if (!all.contains(row.id_)) {
                continue;
            }
            if (row.kind_ == SceneKind::OBJECT) {
                auto& item                           = state.objects_[row.index_];
                (lock ? item.locked_ : item.hidden_) = enable;
                if (enable) {
                    refresh |= selected.erase(row.id_) != 0;
                } else if (selected.contains(row.id_) && state.Movable(row.index_)) {
                    refresh |= state.scene_extra_.contains(row.id_);
                }
            } else if (!lock && row.kind_ == SceneKind::LIGHT) {
                state.lighting_.lamps_[row.index_].hidden_ = enable;
            }
        }
        if (state.ObjectSolo() && !state.HasVisibleObjects()) {
            state.solo_objects_.clear();
        }
        if (refresh) {
            SelectRows(state, selected, leadId);
        }
        break;
    }
    case Kind::REMOVE: {
        if (ids.empty()) {
            ids = Selection(state);
        }
        const auto        all = tree.Descendants(ids);
        std::set<int>     meshes, lights;
        std::set<SceneId> folders;
        for (const auto& row : tree.rows_) {
            if (!all.contains(row.id_)) {
                continue;
            }
            if (row.kind_ == SceneKind::OBJECT) {
                if (state.objects_[row.index_].locked_ || state.Excluded(row.index_)) {
                    return;
                }
                meshes.insert(row.index_);
            } else if (row.kind_ == SceneKind::LIGHT) {
                lights.insert(row.index_);
            } else {
                folders.insert(row.id_);
            }
        }
        if (all.empty()) {
            return;
        }
        if (!meshes.empty()) {
            removal           = std::make_shared<ObjectRemoval>();
            removal->indices_ = meshes;
            bus->Publish(ChangeRoots{removal, false});
            if (!removal->detached_) {
                return;
            }
            preparation_worker_.request_stop();
            sculpt_cache_ = std::make_shared<SculptCache>();
        }
        tree.Erase(folders);
        state.scene_extra_.clear();
        state.selected_objects_ = meshes;
        state.active_light_     = -1;
        for (int i : meshes) {
            state.objects_[i].hidden_ = false;
        }
        model_.Restore(std::move(state));
        if (!meshes.empty()) {
            model_.Apply(Command::DELETE_SELECTED, 0);
        }
        for (auto it = lights.rbegin(); it != lights.rend(); ++it) {
            model_.Apply(Command::REMOVE_LIGHT, *it);
        }
        Remember(std::move(before), {}, std::move(removal));
        view_->Update(model_.Get());
        return;
    }
    default: return;
    }
    model_.Restore(std::move(state));
    Remember(std::move(before), {}, std::move(removal));
    view_->Update(model_.Get());
    if (kind == Kind::PASTE) {
        bus->Publish(SceneFocus{target});
    } else if (kind == Kind::CREATE || kind == Kind::GROUP) {
        bus->Publish(SceneFocus{target, request.name_.empty()});
    }
}
}
