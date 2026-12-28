/**
 * @file m.cc
 * @brief Apply mode changes and bounded inspector edits.
 */

#include "m.h"
#include "../../module/base/toolbar-menu.h"
#include "app/sr3d/model/mesh-version.h"
#include "app/sr3d/event/light-preview.h"
#include "app/sr3d/model/sculpt-matcap.h"
#include <algorithm>

#include "finish.h"
#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief Close the popup while keeping the old document visible.
 */
void AioModel::BeginImport() {
    state_.file_status_.clear();
    state_.importing_     = true;
    state_.import_failed_ = false;
    state_.menu_          = Menu::NONE;
}

/**
 * @brief Keep global counts and scene selection in sync on insertion.
 * @param kind Menu choice.
 * @param data New object.
 */
void AioModel::Append(int kind, const ModelImport& data) {
    if (!data.geometry_ || kind < 0 || kind >= 8 || state_.importing_ ||
        state_.mode_ != Mode::OBJECT || state_.page_ != Page::OBJECT) {
        return;
    }
    Apply(Command::ADD, kind);
    auto& item      = state_.objects_[state_.active_];
    item.vertices_  = data.vertices_;
    item.triangles_ = data.triangles_;
    state_.vertices_ += data.vertices_;
    state_.triangles_ += data.triangles_;
}

/**
 * @brief Keep document statistics consistent with the retained generator.
 * @param parameters Current generated dimensions.
 * @param mesh Successfully triangulated mesh.
 */
void AioModel::Revise(const Primitive& parameters, const ModelImport& mesh) {
    if (state_.objects_.empty()) {
        return;
    }
    auto& item = state_.objects_[state_.active_];
    if (!state_.Single() || !item.generator_ || !mesh.geometry_ || parameters.kind_ != item.kind_) {
        return;
    }
    state_.vertices_  = state_.vertices_ - item.vertices_ + mesh.vertices_;
    state_.triangles_ = state_.triangles_ - item.triangles_ + mesh.triangles_;
    item.vertices_    = mesh.vertices_;
    item.triangles_   = mesh.triangles_;
    item.generator_   = parameters;
}

/**
 * @brief Append an import without replacing any earlier roots or preferences.
 * @param result Completed file load.
 */
void AioModel::EndImport(const ModelImport& result) {
    state_.importing_     = false;
    state_.import_failed_ = !result.geometry_ && !result.reference_failed_;
    if (result.reference_failed_) {
        state_.file_status_ = "@imageError";
    }
    if (!result.geometry_) {
        return;
    }
    state_.ClearReview();
    state_.solo_objects_.clear();
    state_.active_light_ = -1;
    if (!result.reference_) {
        state_.filename_ = result.filename_;
    }
    state_.file_bytes_ += result.file_bytes_;
    state_.vertices_ += result.vertices_;
    state_.triangles_ += result.triangles_;
    state_.active_ = static_cast<int>(state_.objects_.size());
    state_.objects_.push_back(
        {.name_ = result.name_, .vertices_ = result.vertices_, .triangles_ = result.triangles_});
    state_.scene_.Insert(SceneKind::OBJECT, state_.active_);
    state_.scene_extra_.clear();
    state_.objects_.back().reference_ = result.reference_;
    state_.objects_.back().version_ = result.exact_;
    state_.surface_ = {};
    state_.objects_.back().bytes_     = result.file_bytes_;
    state_.selected_objects_          = {state_.active_};
    state_.mode_                      = Mode::OBJECT;
    state_.page_                      = Page::OBJECT;
    state_.menu_                      = Menu::NONE;
    state_.filter_                    = 0;
    state_.expanded_                  = true;
    state_.repaired_                  = false;
    state_.tool_                      = ViewportTool::SELECT;
}

/**
 * @brief Copy platform preferences at attachment time.
 * @param clientChrome Whether client controls are needed.
 * @param animate Whether motion is allowed.
 */
void AioModel::Configure(bool clientChrome, bool animate) {
    state_.client_chrome_ = clientChrome;
    state_.animate_       = animate;
}

/**
 * @brief Resolve a pick or rectangle against the current document.
 * @param selection Distinct hit indices and the modifier sampled at press time.
 * @return Whether the interface must display a changed selection.
 */
bool AioModel::Select(const ObjectSelection& selection) {
    auto&      state  = state_;
    const bool render = state.mode_ == Mode::RENDER;
    if (!state.ObjectViewport() || (selection.toggle_ && selection.hits_.empty())) {
        return false;
    }
    // Sampling uses the hit as a source and preserves the destination selection.
    if (render && state.eyedropper_ && !selection.hits_.empty()) {
        if (selection.hits_.size() != 1 || !state.Movable(selection.hits_.front())) {
            return false;
        }
        const int index = selection.hits_.front();
        if (state.objects_[index].reference_) {
            return false;
        }
        Apply(Command::PART, index == 0 ? 0 : index + 2);
        return true;
    }
    std::vector<int> hits;
    hits.reserve(selection.hits_.size());
    for (const auto index : selection.hits_) {
        if (state.Movable(index)) {
            hits.push_back(index);
        }
    }
    if (hits.empty() && !selection.hits_.empty()) {
        return false;
    }
    /*
     * Keep the most recently added hit active, independent of document order.
     * A Shift marquee toggles whole sorted ranges in one linear merge.
     */
    int active = state.active_;
    for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
        if (!selection.toggle_ || !state.selected_objects_.contains(*it)) {
            active = *it;
            break;
        }
    }
    ObjectIds next(std::move(hits));
    if (selection.toggle_ && !state.selected_objects_.empty()) {
        std::vector<int> merged;
        merged.reserve(state.selected_objects_.size() + next.size());
        std::set_symmetric_difference(
            state.selected_objects_.begin(),
            state.selected_objects_.end(),
            next.begin(),
            next.end(),
            std::back_inserter(merged));
        next = ObjectIds(std::move(merged));
    }
    const bool showMaterials = render && next.size() == 1 && state.tab_ != 0;
    if (next == state.selected_objects_ && !state.LampSelected() &&
        state.scene_extra_.empty() && !showMaterials) {
        return false;
    }
    state.scene_extra_.clear();
    state.active_light_     = -1;
    state.selected_objects_ = std::move(next);
    if (!state.selected_objects_.empty()) {
        state.active_ =
            state.selected_objects_.contains(active) ? active : *state.selected_objects_.begin();
    }
    if (!state.selected_objects_.empty()) {
        state.expanded_ = true;
        state.filter_   = 0;
        state.scene_.Reveal(state.scene_.Id(SceneKind::OBJECT, state.active_));
    }
    if (showMaterials) {
        state.tab_ = 0;
    }
    if (render && !state.CanFinish()) {
        state.eyedropper_   = false;
        state.finish_split_ = 0;
    }
    return true;
}

/**
 * @brief Reduce one UI event into the current snapshot.
 * @param command Action emitted by a slot.
 * @param value Option index or delta.
 */
void AioModel::Apply(Command command, int value) {
    /*
     * A menu selection always dismisses its previous popup before navigation.
     */
    auto& s = state_;
    /*
     * A popup opened before changing workspaces can still deliver its last action.
     * Never detach a retained sculpt, repair, rig or CAD subject on dismissal.
     */
    if (command == Command::DESELECT_ALL &&
        ((!s.ObjectViewport() && !s.MeshEditing()) || s.RepairActive())) {
        return;
    }
    if (s.SurfaceEditing() && ((command >= Command::MESH_ACTION && command <= Command::MESH_XRAY) ||
        command == Command::VERTEX || command == Command::EDGE || command == Command::FACE ||
        command == Command::OPERATOR || command == Command::CONVERT_MESH)) return;
    if (command == Command::THEME_MENU || command == Command::THEME ||
        (command == Command::DISMISS && s.menu_ == Menu::THEME)) {
        s.menu_ = command == Command::THEME_MENU ? Menu::THEME : Menu::NONE;
        return;
    }
    if (command == Command::REPAIR_OPEN || command == Command::REPAIR_EXIT) {
        if (s.ObjectReady() && s.CanEdit() && !s.HasSurface()) {
            s.menu_ = Menu::NONE;
            if (command == Command::REPAIR_OPEN) {
                s.repair_workspace_ = true;
            } else {
                s.LeaveRepair();
            }
        }
        return;
    }
    if (command == Command::REPAIR_SCOPE || command == Command::REPAIR_LIMIT) {
        if (!s.RepairActive() || !s.ObjectReady() || !s.report_ || !s.report_->CanPatch() ||
            s.preview_ || s.auditing_) {
            return;
        }
        using Scope = RepairPlan::Scope;
        if (command == Command::REPAIR_LIMIT) {
            if (s.repair_plan_.scope_ != Scope::SMALL || value <= 0 ||
                value > RepairPlan::kMaxLimit) {
                return;
            }
            s.repair_plan_.limit_ = value;
        } else if (value >= 0 && value <= int(Scope::SMALL)) {
            s.repair_plan_.scope_ = static_cast<Scope>(value);
            // A size filter may exclude the focused hole. Return to the part overview
            // instead of leaving an unrelated marker centered above the new action.
            if (s.repair_plan_.scope_ == Scope::SMALL) {
                s.LeaveFinding();
            }
            if (s.repair_plan_.scope_ == Scope::SMALL && s.repair_plan_.limit_ == 0) {
                int limit = RepairPlan::kMaxLimit;
                for (const auto& site : s.report_->Sites(1)) {
                    limit = std::min(limit, RepairPlan::Threshold(site.diameter_));
                }
                s.repair_plan_.limit_ = limit;
            }
            if (s.repair_plan_.scope_ == Scope::CURRENT &&
                s.ActiveOpening() >= s.report_->openings_) {
                s.finding_row_   = 1;
                s.finding_index_ = 0;
            }
        }
        s.repair_failed_ = false;
        return;
    }
    if (command == Command::AUDIT_FOCUS) {
        if (value == -1 || s.finding_row_ == value) {
            s.LeaveFinding();
        } else if (
            s.ObjectReady() && s.CanEdit() && s.report_ && !s.report_->Sites(value).empty()) {
            s.finding_row_   = value;
            s.finding_index_ = 0;
            // Begin the locator on a hole that the proposed diameter would actually fill.
            if (value == 1 && s.repair_plan_.scope_ == RepairPlan::Scope::SMALL) {
                const auto sites = s.report_->Sites(1);
                for (std::size_t i = 0; i < sites.size(); ++i) {
                    if (s.repair_plan_.Includes(i, 0, sites[i].diameter_)) {
                        s.finding_index_ = i;
                        break;
                    }
                }
            }
        }
        return;
    }
    if (command == Command::AUDIT_STEP) {
        const auto count = s.Findings().size();
        if (count && (value == 1 || value == -1)) {
            s.finding_index_ = (s.finding_index_ + (value > 0 ? 1 : count - 1)) % count;
        }
        return;
    }
    if (command == Command::REVIEW_VOXEL) {
        if (!s.CanReviewVoxels()) {
            return;
        }
        command = Command::MODE;
        value = int(Mode::SCULPT);
    }
    if (command == Command::REVIEW_SCULPT_LAYER) {
        if (s.mode_ != Mode::OBJECT || !s.CanEdit() || s.mesh_busy_ || s.preview_ || !s.report_ ||
            !s.report_->complete_ || s.report_->clean_ ||
            (value != 37 && value != 38 && value != 48)) {
            return;
        }
        s.ChooseBrush(value);
        command = Command::MODE;
        value   = int(Mode::SCULPT);
    }
    if (command == Command::PART || command == Command::PICK_LIGHT || command == Command::MODE ||
        command == Command::DESELECT_ALL || command == Command::OBJECT_ALL ||
        command == Command::OBJECT_INVERT || command == Command::SELECT ||
        command == Command::OBJECT_HIDE || command == Command::DELETE_SELECTED ||
        command == Command::REMOVE_LIGHT || command == Command::ADD_LIGHT ||
        command == Command::ADD) {
        s.scene_extra_.clear();
    }
    s.import_failed_    = false;
    s.menu_             = Menu::NONE;
    const auto previous = s.active_;
    s.mesh_error_         = false;
    s.subdivision_failed_ = false;
    switch (command) {
    case Command::MESH_HANDLE: {
        if (s.mode_ != Mode::EDIT || value < 0 || value > static_cast<int>(MeshHandle::KNIFE)) {
            break;
        }
        const auto tool = static_cast<MeshHandle>(value);
        if (tool == MeshHandle::KNIFE) {
            if (s.MeshEditing() && s.CanEdit() && !s.Mirroring() &&
                !s.objects_[s.active_].generator_) {
                s.handle_tool_ = tool;
                s.operation_ = 0;
                s.tool_ = ViewportTool::SELECT;
            }
            break;
        }
        if (tool == MeshHandle::LOOP_CUT) {
            if (!s.CanEdit() || s.objects_[s.active_].generator_) {
                break;
            }
            if (s.selection_ != 1) {
                s.parts_.clear();
                s.selection_ = 1;
            }
            s.operation_ = 0;
        }
        if (tool != MeshHandle::NONE &&
            ((s.parts_.empty() && tool != MeshHandle::LOOP_CUT) ||
             ((tool == MeshHandle::EXTRUDE || tool == MeshHandle::INSET) != (s.selection_ == 2)) ||
             ((tool == MeshHandle::ROUND || tool == MeshHandle::LOOP_CUT) && s.selection_ != 1))) {
            break;
        }
        s.handle_tool_ = s.handle_tool_ == tool ? MeshHandle::NONE : tool;
        if (s.ProfileActive() || s.handle_tool_ == MeshHandle::LOOP_CUT) {
            s.bevel_segments_ = tool == MeshHandle::ROUND ? 4 : 1;
        }
        s.tool_ = ViewportTool::SELECT;
        break;
    }
    case Command::MESH_SEGMENTS:
        if (s.ProfileActive() || s.handle_tool_ == MeshHandle::LOOP_CUT) {
            s.bevel_segments_ = std::clamp(s.bevel_segments_ + value, 1, 16);
        }
        break;
    case Command::MESH_ISOLATE:
        if (s.SurfaceEditing()) {
            s.surface_.isolate_ = !s.surface_.isolate_;
        } else if (s.mode_ == Mode::SCULPT) {
            s.sculpt_isolate_ = !s.sculpt_isolate_;
        } else if (s.mode_ == Mode::EDIT) {
            s.isolate_ = !s.isolate_;
        }
        break;
    case Command::KNIFE_SHAPE:
        if (s.handle_tool_ == MeshHandle::KNIFE && value >= 0 && value <= 2) {
            s.knife_shape_ = value;
            s.mesh_error_ = false;
        }
        break;
    case Command::KNIFE_SIDES:
        if (s.handle_tool_ == MeshHandle::KNIFE && s.knife_shape_) {
            const bool circle = s.knife_shape_ == 1;
            auto& count = circle ? s.knife_segments_ : s.knife_sides_;
            count = std::clamp(count + (circle ? 4 : 1) * std::clamp(value, -1, 1),
                               circle ? 12 : 3, circle ? 128 : 32);
        }
        break;
    case Command::MESH_XRAY:
        if (s.mode_ == Mode::EDIT) {
            s.pick_through_ = !s.pick_through_;
        }
        break;
    case Command::MESH_CAGE:      s.show_cage_ = !s.show_cage_; break;
    case Command::MESH_CLEAR:     s.parts_.clear(); break;
    case Command::MESH_AXIS:      s.axis_ = std::clamp(value, 0, 2); break;
    case Command::MESH_SIDE:      s.positive_ = value == 0; break;
    case Command::MESH_DISTANCE:  s.distance_ = std::clamp(value, -1000000, 1000000); break;
    case Command::MESH_TOLERANCE: s.tolerance_ = std::clamp(s.tolerance_ + value, 0, 4); break;
    case Command::CONVERT_MESH:
        if (s.CanEdit() &&
            (s.mode_ == Mode::OBJECT || s.mode_ == Mode::EDIT || s.mode_ == Mode::SCULPT)) {
            auto& item=s.objects_[s.active_];
            item.generator_.reset();
            if(item.version_ && item.version_->text_) {
                auto baked=std::make_shared<MeshVersion>(*item.version_);
                baked->text_.reset();
                item.version_=std::move(baked);
            }
        }
        break;
    case Command::TRANSFORM_LINK:
        if (s.ObjectReady() && !s.selected_objects_.empty() && s.Movable(s.active_)) {
            s.scale_linked_ = !s.scale_linked_;
        }
        break;
    case Command::TRANSFORM_SPACE:
        if (s.Single()) {
            s.global_axes_ = value != 0;
        }
        break;
    case kPlacementMenu.command_:
        if (s.CanRemoveSelection()) {
            s.menu_ = kPlacementMenu.menu_;
        }
        break;
    case Command::MODE_MENU:     s.menu_ = Menu::MODE; break;
    case Command::APP_MENU:      s.menu_ = Menu::APP; break;
    case kEditMoreMenu.command_:
        if (s.MeshEditing() && !s.Mirroring()) s.menu_ = kEditMoreMenu.menu_;
        break;
    case kImportMenu.command_:    s.menu_ = kImportMenu.menu_; break;
    case kPrimitiveMenu.command_: s.menu_ = kPrimitiveMenu.menu_; break;
    case kLightMenu.command_:
        if (s.LightsReady() &&
            (s.mode_ == Mode::RENDER || s.lighting_.lamps_.size() < Lighting::kLimit)) {
            s.menu_ = kLightMenu.menu_;
        }
        break;
    case Command::ADD_LIGHT:
        if (s.LightsReady() && value >= Lamp::POINT && value <= Lamp::AREA &&
            s.lighting_.lamps_.size() < Lighting::kLimit) {
            const auto index = static_cast<int>(s.lighting_.lamps_.size());
            Lamp lamp;
            lamp.kind_ = static_cast<Lamp::Kind>(value);
            lamp.Place(index);
            s.lighting_.lamps_.push_back(lamp);
            s.scene_.Insert(SceneKind::LIGHT, index);
            s.lighting_.enabled_ = true;
            s.selected_objects_.clear();
            s.active_light_ = index;
            if (s.mode_ == Mode::RENDER) {
                s.render_guides_ = true;
            }
            s.tab_ = 0;
            s.expanded_ = true;
            s.filter_ = 0;
            s.tool_ = ViewportTool::SELECT;
        }
        break;
    case Command::PICK_LIGHT:
    case Command::SHOW_LIGHT:
    case Command::REMOVE_LIGHT: {
        auto& lights = s.lighting_.lamps_;
        if (!s.LightsReady() || value < 0 || value >= static_cast<int>(lights.size())) {
            break;
        }
        if (command == Command::REMOVE_LIGHT) {
            s.scene_.Erase({s.scene_.Id(SceneKind::LIGHT, value)});
            lights.erase(lights.begin() + value);
            if (s.active_light_ == value) {
                s.active_light_ = -1;
            } else if (s.active_light_ > value) {
                --s.active_light_;
            }
        } else if (command == Command::SHOW_LIGHT) {
            lights[value].hidden_ = !lights[value].hidden_;
        } else {
            s.selected_objects_.clear();
            s.active_light_ = value;
            s.scene_.Reveal(s.scene_.Id(SceneKind::LIGHT, value));
            s.expanded_ = true;
            s.filter_ = 0;
            if (s.mode_ == Mode::RENDER) {
                s.render_guides_ = true;
            }
            s.tab_ = 0;
            s.tool_ = ViewportTool::SELECT;
        }
        break;
    }
    case Command::COLOR_MENU:
        if (value == int(Command::LIGHT_COLOR) && s.LampSelected()) {
            s.menu_ = Menu::LAMP_TINT;
        } else if (value == int(Command::AMBIENT_COLOR)) {
            s.menu_ = Menu::AMBIENT_TINT;
        }
        break;
    case Command::LIGHT_COLOR:
        if (s.LightsReady() && s.LampSelected()) {
            s.lighting_.lamps_[s.active_light_].color_ = std::clamp(value,0,0xffffff);
            s.lighting_.enabled_ = true;
        }
        break;
    case Command::LIGHT_GUIDES:
        if (s.LightsReady()) {
            auto& guides = s.mode_ == Mode::RENDER ? s.render_guides_ : s.object_guides_;
            guides = !guides;
            if (s.mode_ == Mode::RENDER && !guides && s.tool_ != ViewportTool::HAND) {
                s.tool_ = ViewportTool::SELECT;
            }
        }
        break;
    case Command::LIGHT_RESET:
        if (s.LightsReady() && s.LampSelected()) {
            auto& lamp = s.lighting_.lamps_[s.active_light_];
            Lamp restored;
            restored.kind_ = lamp.kind_;
            restored.hidden_ = lamp.hidden_;
            restored.target_ = lamp.target_;
            restored.distance_ = lamp.Reference();
            restored.Place(s.active_light_);
            if (lamp.kind_ == Lamp::AREA) {
                restored.width_ = std::clamp(int(restored.distance_ * .50f), 1, 5000);
                restored.height_ = std::clamp(int(restored.distance_ * .32f), 1, 5000);
            }
            lamp = restored;
        }
        break;
    case Command::LIGHT_DISTANCE:
    case Command::LIGHT_ENERGY:
    case Command::LIGHT_HEADING:
    case Command::LIGHT_ELEVATION:
    case Command::LIGHT_CONE:
    case Command::LIGHT_WIDTH:
    case Command::LIGHT_HEIGHT:
        if (s.LightsReady()) {
            SetLightValue(s.lighting_,s.active_light_,command,value);
        }
        break;
    case Command::DOCUMENT_MENU: s.menu_ = Menu::DOCUMENT; break;
    case Command::LANGUAGE_MENU: s.menu_ = Menu::LANGUAGE; break;
    case Command::MODE:
        if (value == int(Mode::SCULPT) && s.HasSurface()) break;
        if (value == static_cast<int>(Mode::EDIT) && s.HasSculptLevels()) {
            break;
        }
        if (value >= 0 && value < 4 && ((value != 1 && value != 2) || s.CanEdit())) {
            if (static_cast<Mode>(value) != s.mode_) {
                s.LeaveRepair();
                if (value != static_cast<int>(Mode::RENDER) && value != static_cast<int>(Mode::OBJECT)) {
                    s.active_light_ = -1;
                }
                s.solo_objects_.clear();
                s.operation_ = 0;
                s.parts_.clear();
            }
            s.mode_ = static_cast<Mode>(value);
            if (s.mode_ == Mode::SCULPT && s.HasSculptLevels() && s.brush_ == 17) {
                s.ChooseBrush(6);
            }
            s.page_    = Page::OBJECT;
            s.tool_    = ViewportTool::SELECT;
            s.eyedropper_ = false;
            if (s.mode_ == Mode::RENDER) {
                s.tab_ = s.Single() || s.LampSelected() ? 0 : 2;
            }
            if (s.mode_ == Mode::SCULPT && !s.objects_.empty()) {
                s.selected_objects_           = {s.active_};
                s.objects_[s.active_].hidden_ = false;
            }
            s.filter_ = 0;
        }
        break;
    case Command::OBJECT_ALL:
    case Command::OBJECT_INVERT:
    case Command::SELECT:        {
        if (!s.ViewportReady()) {
            break;
        }
        s.active_light_ = -1;
        if (command == Command::SELECT && s.AllMovableSelected()) {
            s.selected_objects_.clear();
            break;
        }
        std::vector<int> next;
        auto             selected = s.selected_objects_.begin();
        for (int i = 0; i < static_cast<int>(s.objects_.size()); ++i) {
            const bool picked = selected != s.selected_objects_.end() && *selected == i;
            if (picked) {
                ++selected;
            }
            if (s.Movable(i) && (command != Command::OBJECT_INVERT || !picked)) {
                next.push_back(i);
            }
        }
        if (!next.empty() && !std::binary_search(next.begin(), next.end(), s.active_)) {
            s.active_ = *next.begin();
        }
        s.selected_objects_ = ObjectIds(std::move(next));
        break;
    }
    case Command::OBJECT_SOLO:
        if (s.ObjectReady() && s.ObjectSolo()) {
            s.solo_objects_.clear();
        } else if (s.CanRemoveSelection()) {
            s.solo_objects_.assign(s.objects_.size(), false);
            for (int index : s.selected_objects_) {
                s.solo_objects_[index] = true;
            }
        }
        break;
    case Command::OBJECT_HIDE:
        if (s.CanRemoveSelection()) {
            for (int index : s.selected_objects_) {
                s.objects_[index].hidden_ = true;
            }
            s.selected_objects_.clear();
            if (s.ObjectSolo() && !s.HasVisibleObjects()) {
                s.solo_objects_.clear();
            }
        }
        break;
    case Command::OBJECT_REVEAL:
        if (s.ViewportReady()) {
            s.solo_objects_.clear();
            for (std::size_t i = 0; i < s.objects_.size(); ++i) {
                s.objects_[i].hidden_ = false;
            }
        }
        break;
    case Command::PICK_OBJECT:     Select({{value}, false}); break;
    case Command::DELETE_SELECTED: {
        if (!s.CanRemoveSelection()) {
            break;
        }
        std::set<SceneId> erased;
        for (const auto& row : s.scene_.rows_) {
            if (row.kind_ == SceneKind::OBJECT && s.selected_objects_.contains(row.index_)) {
                erased.insert(row.id_);
            }
        }
        s.scene_.Erase(erased);
        std::size_t kept    = 0;
        auto        removed = s.selected_objects_.begin();
        for (std::size_t i = 0; i < s.objects_.size(); ++i) {
            auto& object = s.objects_[i];
            if (removed != s.selected_objects_.end() && i == std::size_t(*removed)) {
                s.vertices_ -= std::min(s.vertices_, object.vertices_);
                s.triangles_ -= std::min(s.triangles_, object.triangles_);
                s.file_bytes_ -= std::min(s.file_bytes_, object.bytes_);
                ++removed;
            } else {
                if (i != kept) {
                    s.objects_[kept] = std::move(object);
                    if (s.ObjectSolo()) {
                        s.solo_objects_[kept] = s.solo_objects_[i];
                    }
                }
                ++kept;
            }
        }
        s.objects_.resize(kept);
        if (s.ObjectSolo()) {
            s.solo_objects_.resize(kept);
            if (!s.HasVisibleObjects()) {
                s.solo_objects_.clear();
            }
        }
        s.selected_objects_.clear();
        s.active_ = 0;
        for (std::size_t i = 0; i < s.objects_.size(); ++i) {
            if (s.Movable(int(i))) {
                s.active_ = int(i);
                break;
            }
        }
        if (s.objects_.empty()) {
            s.filename_.clear();
        }
        s.parts_.clear();
        s.ClearReview();
        s.repaired_ = false;
        break;
    }
    case Command::DESELECT_ALL:
        s.active_light_ = -1;
        if (s.mode_ == Mode::EDIT) {
            s.parts_.clear();
        } else {
            s.selected_objects_.clear();
        }
        break;
    case Command::LOCKED:
    case Command::VISIBILITY:
        if (value >= 0 && value < static_cast<int>(s.objects_.size()) &&
            !(s.ObjectSolo() && s.Excluded(value))) {
            auto& object = s.objects_[value];
            if (command == Command::LOCKED) {
                object.locked_ = !object.locked_;
            } else {
                object.hidden_ = !object.hidden_;
                if (s.ObjectSolo() && !s.HasVisibleObjects()) {
                    s.solo_objects_.clear();
                }
            }
            if (object.hidden_ || (object.locked_ && !s.Single())) {
                s.selected_objects_.erase(value);
                if (value == s.active_ && !s.selected_objects_.empty()) {
                    s.active_ = *s.selected_objects_.begin();
                }
            }
        }
        break;
    case Command::TREE:              s.expanded_ = !s.expanded_; break;
    case Command::OUTLINE:           s.outline_ = !s.outline_; break;
    case Command::PATCH:             s.patch_ = !s.patch_; break;
    case Command::DETAIL:            s.detail_ = !s.detail_; break;
    case Command::ORIGINAL:          s.original_ = !s.original_; break;
    case Command::LOCK:              s.lock_ = !s.lock_; break;
    case Command::SURFACE_ONLY:      s.surface_only_ = !s.surface_only_; break;
    case Command::LOCK_BOUNDARY:     s.lock_boundary_ = !s.lock_boundary_; break;
    case Command::MASK_MODE:         s.mask_ = std::clamp(value, 0, 2); break;
    case Command::BRUSH_RADIUS:      s.radius_ = std::clamp(value, 1, 180); break;
    case Command::BRUSH_STRENGTH:    s.strength_ = std::clamp(value, 0, 100); break;
    case Command::BRUSH_SPACING:     s.spacing_ = std::clamp(value, 1, 100); break;
    case Command::BRUSH_FALLOFF:     s.falloff_ = std::clamp(value, 0, 100); break;
    case Command::BRUSH_DENSITY:     s.density_ = std::clamp(value, 5, 75); break;
    case Command::STABILIZER:        s.stabilizer_ = std::clamp(value, 0, 120); break;
    case Command::PRESSURE_STRENGTH: s.pressure_strength_ = !s.pressure_strength_; break;
    case Command::PRESSURE_RADIUS:   s.pressure_radius_ = !s.pressure_radius_; break;
    case Command::PAINT_GROUP:       s.paint_group_ = std::clamp(value, 1, 8); break;
    case Command::PAINT_COLOR:       s.paint_color_ = std::clamp(value, 0, 0xffffff); break;
    case Command::PAINT_RED:
    case Command::PAINT_GREEN:
    case Command::PAINT_BLUE:        {
        const int shift = command == Command::PAINT_RED     ? 16
                          : command == Command::PAINT_GREEN ? 8
                                                            : 0;
        s.paint_color_  = (s.paint_color_ & ~(255 << shift)) | (std::clamp(value, 0, 255) << shift);
        break;
    }
    case Command::ADAPTIVE:     s.adaptive_ = !s.adaptive_; break;
    case Command::INVERT_BRUSH: s.invert_brush_ = !s.invert_brush_; break;
    case Command::DENOISE:      s.denoise_ = !s.denoise_; break;
    case Command::RADIUS:       s.radius_ = std::clamp(s.radius_ + value * 5, 1, 180); break;
    case Command::STRENGTH:     s.strength_ = std::clamp(s.strength_ + value * 5, 0, 100); break;
    case Command::SPACING:      s.spacing_ = std::clamp(s.spacing_ + value * 5, 1, 100); break;
    case Command::FALLOFF:      s.falloff_ = std::clamp(s.falloff_ + value * 5, 0, 100); break;
    case Command::VOXEL_SOLID:
        s.voxel_solid_ = !s.voxel_solid_;
        s.mesh_error_  = false;
        break;
    case Command::VOXEL:   s.voxel_ = std::clamp(s.voxel_ + value, 0, 6); break;
    case Command::SCENE_LIGHTING: s.lighting_.enabled_ = !s.lighting_.enabled_; break;
    case Command::WORLD_GRAVITY_PRESET:
    case Command::WORLD_TOGGLE:
    case Command::WORLD_GRAVITY_X:
    case Command::WORLD_GRAVITY_Y:
    case Command::WORLD_GRAVITY_Z:
    case Command::WORLD_QUALITY:
    case Command::WORLD_GROUND:
    case Command::WORLD_FRICTION:
    case Command::WORLD_BOUNCE:
    case Command::WORLD_RESET:
    {
        if (!s.ViewportReady()) break;
        auto& world = s.simulation_;
        switch (command) {
        case Command::WORLD_TOGGLE: world.enabled_ = !world.enabled_; break;
        case Command::WORLD_GRAVITY_PRESET:
            if (unsigned(value) < Simulation::kGravity.size()) {
                world.gravity_ = Simulation::kGravity[value];
            }
            break;
        case Command::WORLD_GRAVITY_X: world.gravity_[0] = std::clamp(value, -5000, 5000); break;
        case Command::WORLD_GRAVITY_Y: world.gravity_[1] = std::clamp(value, -5000, 5000); break;
        case Command::WORLD_GRAVITY_Z: world.gravity_[2] = std::clamp(value, -5000, 5000); break;
        case Command::WORLD_QUALITY: world.quality_ = std::clamp(value, 0, 2); break;
        case Command::WORLD_GROUND: world.ground_ = !world.ground_; break;
        case Command::WORLD_FRICTION: world.friction_ = std::clamp(value, 0, 100); break;
        case Command::WORLD_BOUNCE: world.bounce_ = std::clamp(value, 0, 100); break;
        case Command::WORLD_RESET: {
            const bool enabled = world.enabled_;
            const auto range = world.range_;
            world = {};
            world.range_ = range;
            world.enabled_ = enabled;
            break;
        }
        default: break;
        }
        break;
    }
    case Command::PHYSICS_PIN:
        if (s.ViewportReady()) {
            s.physics_pinned_ = !s.physics_pinned_;
        }
        break;
    case Command::PHYSICS_SURFACE:
    case Command::PHYSICS_RESET:
    case Command::PHYSICS_ENABLED:
    case Command::PHYSICS_BODY:
    case Command::PHYSICS_SHAPE:
    case Command::PHYSICS_MASS:
    case Command::PHYSICS_FRICTION:
    case Command::PHYSICS_BOUNCE:
    case Command::PHYSICS_DRAG:
    case Command::PHYSICS_SPIN:
    {
        if (!s.ViewportReady() || !s.Single() || !s.selected_objects_.contains(s.active_) ||
            !s.Movable(s.active_) || s.objects_[s.active_].reference_) break;
        auto& motion = s.objects_[s.active_].motion_;
        switch (command) {
        case Command::PHYSICS_SURFACE:
            if (unsigned(value) < Motion::kSurfaces.size()) {
                const auto [friction, bounce] = Motion::kSurfaces[value];
                motion.friction_ = friction;
                motion.bounce_ = bounce;
            }
            break;
        case Command::PHYSICS_RESET:
            motion = Motion{motion.keys_, motion.enabled_, motion.body_, 0, 100, 50, 0, 5, 5,
                            motion.easing_, motion.baked_, motion.curves_};
            break;
        case Command::PHYSICS_ENABLED: motion.enabled_ = !motion.enabled_; break;
        case Command::PHYSICS_BODY: motion.body_ = std::clamp(value, 0, 2); break;
        case Command::PHYSICS_SHAPE: motion.shape_ = std::clamp(value, 0, 2); break;
        case Command::PHYSICS_MASS: motion.mass_ = std::clamp(value, 1, 10000); break;
        case Command::PHYSICS_FRICTION: motion.friction_ = std::clamp(value, 0, 100); break;
        case Command::PHYSICS_BOUNCE: motion.bounce_ = std::clamp(value, 0, 100); break;
        case Command::PHYSICS_DRAG: motion.drag_ = std::clamp(value, 0, 100); break;
        case Command::PHYSICS_SPIN: motion.spin_ = std::clamp(value, 0, 100); break;
        default: break;
        }
        break;
    }
    case Command::SHADE_MODE:
    case Command::SHADE_ANGLE:
        if (s.CanShadeSelection()) {
            const bool changeMode = command == Command::SHADE_MODE;
            if ((changeMode && value != 0 && value != 1) ||
                (!changeMode && (value < 0 || value > SurfaceShading::kMaximum))) {
                break;
            }
            for (int index : s.selected_objects_) {
                auto& shading = s.objects_[index].shading_;
                if (changeMode) {
                    shading.automatic_ = value != 0;
                } else if (shading.automatic_) {
                    shading.angle_ = value;
                }
            }
        }
        break;
    case Command::REFERENCE_OPACITY:
        if (s.ViewportReady() && s.Single() && s.selected_objects_.contains(s.active_) &&
            s.Movable(s.active_) && s.objects_[s.active_].reference_) {
            s.objects_[s.active_].reference_opacity_ = std::clamp(value, 0, 100);
        }
        break;
    case Command::IBL_CLEAR:
        if (s.LightsReady() && s.lighting_.panorama_) {
            s.lighting_.panorama_.reset();
            s.lighting_.rotation_   = 0;
            s.lighting_.ibl_energy_ = Lighting{}.ibl_energy_;
            s.lighting_.ibl_on_     = true;
        }
        break;
    case Command::AMBIENT_TOGGLE:
        s.lighting_.ambient_on_ = !s.lighting_.ambient_on_;
        s.lighting_.enabled_    = true;
        break;
    case Command::IBL_ROTATION:
    case Command::IBL_ENERGY:
    case Command::POWER:
        SetLightValue(s.lighting_,-1,command,value);
        break;
    case Command::AMBIENT_COLOR:
        s.lighting_.enabled_ = true;
        s.lighting_.ambient_ = std::clamp(value, 0, 0xffffff);
        break;
    case Command::PASSES:  s.passes_ = std::clamp(s.passes_ + value, 1, 32); break;
    case Command::LENGTH:  s.length_ = std::clamp(s.length_ + value * 25, 25, 1000); break;
    case Command::SMOOTH:  s.smooth_ = std::clamp(s.smooth_ + value * 5, 0, 100); break;
    case Command::BOUNCES: s.bounces_ = std::clamp(value, 1, 16); break;
    case Command::FINISH_COMPARE:
        if (s.CanFinish()) {
            s.finish_split_ = s.finish_split_ ? 0 : 500;
        }
        break;
    case Command::FINISH_SPLIT:
        if (s.finish_split_ && s.CanFinish()) {
            s.finish_split_ = std::clamp(value, 50, 950);
        }
        break;
    case Command::FINISH_KIND:
    case Command::FINISH_MENU:
    case Command::FINISH_VALUE:
    case Command::FINISH_PICKER:
    case Command::FINISH_COLOR:
    case Command::FINISH_MAP_MENU:
    case Command::FINISH_MAP:
    case Command::FINISH_RESET:
    case Command::FINISH_COPY:
    case Command::FINISH_PASTE:
    case Command::FINISH_SAMPLE:
    case Command::FINISH_BROWSE:   EditFinish(s, command, value); break;
    case Command::FILTER:
        if (value == -1) {
            s.menu_ = Menu::FILTER;
        } else {
            s.filter_ = value;
        }
        break;
    case Command::SEARCH: s.menu_ = Menu::FILTER; break;
    case Command::TOOL:
        if (value >= 0 && value <= static_cast<int>(ViewportTool::HAND)) {
            s.tool_ = static_cast<ViewportTool>(value);
            if (s.mode_ == Mode::RENDER && s.tool_ != ViewportTool::HAND) {
                s.eyedropper_ = false;
                if (s.tool_ != ViewportTool::SELECT) {
                    s.render_guides_ = true;
                    s.finish_split_  = 0;
                }
            }
        }
        break;
    case Command::TOOLS: s.snap_mm_ = !s.snap_mm_; break;
    case Command::ADD:
        if (value >= 0 && value < 8 && s.mode_ == Mode::OBJECT && s.page_ == Page::OBJECT &&
            !s.importing_) {
            s.solo_objects_.clear();
            s.active_light_ = -1;
            s.active_ = static_cast<int>(s.objects_.size());
            s.objects_.push_back(
                {.kind_ = value, .generator_ = DefaultPrimitive(value, s.primitive_span_)});
            s.scene_.Insert(SceneKind::OBJECT, s.active_);
            s.selected_objects_ = {s.active_};
            s.expanded_         = true;
            s.filter_           = 0;
            s.tool_             = ViewportTool::SELECT;
            s.repaired_         = false;
        }
        break;
    case Command::PART:
        s.active_light_ = -1;
        if (value >= 3 || value == 0) {
            const auto index = value >= 3 ? value - 2 : 0;
            if (index < static_cast<int>(s.objects_.size()) && !s.objects_[index].hidden_ &&
                !(s.ObjectSolo() && s.Excluded(index))) {
                if (s.objects_[index].reference_ && (!s.ObjectViewport() || s.eyedropper_)) {
                    break;
                }
                if (s.eyedropper_ && s.CanFinish()) {
                    s.objects_[s.active_].finishes_.Store(s.objects_[index].finishes_.Current());
                    s.eyedropper_ = false;
                    break;
                }
                if (s.active_ == index && s.Single() && s.mode_ == Mode::OBJECT) {
                    s.selected_objects_.clear();
                } else {
                    s.selected_objects_ = {index};
                }
                s.active_ = index;
                s.tab_ = 0;
            }
            break;
        }
        if (s.mode_ == Mode::RENDER && value == 2) {
            s.tab_=1;
            s.eyedropper_=false;
        } else {
            s.selected_objects_.clear();
        }
        break;
    case Command::DIAGNOSE:
        if (!s.CanEdit() || s.HasSurface() || s.repaired_) {
            break;
        }
        s.issue_   = std::clamp(value, 0, 3);
        s.page_    = Page::INSPECT;
        s.outline_ = true;
        break;
    case Command::INSPECT:
        if (s.CanEdit() && !s.HasSurface()) {
            s.mode_       = Mode::OBJECT;
            s.pass_       = 0;
            s.rechecking_ = false;
            s.repaired_   = false;
            s.page_       = Page::SCAN;
            s.outline_    = true;
        }
        break;
    case Command::FINISH_PASS:
    case Command::SKIP_SCAN:
        if (s.page_ != Page::SCAN) {
            break;
        }
        if (command == Command::FINISH_PASS && s.pass_ < 2) {
            ++s.pass_;
            break;
        }
        s.repaired_   = s.rechecking_;
        s.page_       = s.rechecking_ ? Page::OBJECT : Page::INSPECT;
        s.outline_    = !s.rechecking_;
        s.rechecking_ = false;
        break;
    case Command::ADVANCED:
        if (!s.Single() || s.objects_[s.active_].locked_ || s.objects_[s.active_].hidden_) {
            break;
        }
        s.mode_  = Mode::OBJECT;
        s.page_  = Page::ADVANCED;
        s.patch_ = true;
        break;
    case Command::COMPARE:
        if (s.page_ != Page::INSPECT && s.page_ != Page::ADVANCED) {
            break;
        }
        s.compare_detail_ = s.page_ == Page::ADVANCED || s.issue_ == 1;
        s.source_         = s.page_;
        s.page_           = Page::COMPARE;
        s.patch_          = true;
        break;
    case Command::BACK:
        if (s.page_ == Page::SCAN) {
            s.page_       = s.rechecking_ ? Page::COMPARE : Page::OBJECT;
            s.rechecking_ = false;
            break;
        }
        s.page_ = s.page_ == Page::COMPARE    ? s.source_
                  : s.page_ == Page::ADVANCED ? Page::INSPECT
                                              : Page::OBJECT;
        break;
    case Command::PRINT:          s.page_ = Page::PRINT; break;
    case Command::COMPARE_DETAIL: s.compare_detail_ = value != 0; break;
    case Command::UNDO_REPAIR:
        if (s.repaired_) {
            s.repaired_ = false;
            s.outline_  = true;
            s.page_     = Page::OBJECT;
        }
        break;
    case Command::APPLY:
        if (s.page_ != Page::COMPARE || !s.Single() || s.objects_[s.active_].locked_ ||
            s.objects_[s.active_].hidden_) {
            break;
        }
        s.rechecking_ = true;
        s.pass_       = 0;
        s.page_       = Page::SCAN;
        break;
    case Command::NEXT:     s.issue_ = (s.issue_ + 1) % 4; break;
    case Command::PREVIOUS: s.issue_ = (s.issue_ + 3) % 4; break;
    case Command::RESET:
        s.length_ = 250;
        s.smooth_ = 60;
        s.passes_ = 4;
        s.lock_   = true;
        break;
    case Command::PROJECTION: s.perspective_ = value != 0; break;
    case Command::VERTEX:
        if (s.selection_ != 0) {
            s.parts_.clear();
        }
        s.selection_ = 0;
        if (!s.Mirroring()) s.operation_ = 0;
        break;
    case Command::EDGE:
        if (s.selection_ != 1) {
            s.parts_.clear();
        }
        s.selection_ = 1;
        if (!s.Mirroring()) s.operation_ = 0;
        break;
    case Command::FACE:
        if (s.selection_ != 2) {
            s.parts_.clear();
        }
        s.selection_ = 2;
        if (!s.Mirroring()) s.operation_ = 0;
        break;
    case Command::OPERATOR:
        if (s.mode_ == Mode::EDIT) {
            s.operation_ = std::clamp(value, -1, 32);
        }
        break;
    case Command::RESET_BRUSH:
        if (s.mode_ == Mode::SCULPT && value == s.brush_) {
            s.profiles_[value] = kBrushDefaults[value];
            s.LoadProfile(s.profiles_[value]);
        }
        break;
    case Command::SCULPT_MATCAP:
        if (value >= 0 && value < int(kMatcaps.size())) {
            s.matcap_ = value;
        }
        break;
    case Command::MASK_THROUGH: s.mask_through_ = value != 0; break;
    case Command::MASK_SHAPE:
        if (value >= 0 && value <= 3) {
            s.mask_shape_ = value;
        }
        break;
    case Command::TOGGLE_MASK:
        value = s.brush_ == 37 ? s.return_brush_ : 37;
        if (value == 17 && s.HasSculptLevels()) {
            value = 6;
        }
        [[fallthrough]];
    case Command::BRUSH: {
        if (value != 17 || !s.HasSculptLevels()) {
            s.ChooseBrush(value);
        }
        break;
    }
    case Command::SYMMETRY:    s.symmetry_ ^= 1 << value; break;
    case Command::MASK:        s.mask_ = (s.mask_ + 1) % 3; break;
    case Command::MATERIAL:
        if (s.LampSelected() && s.Movable(s.active_)) {
            s.selected_objects_ = {s.active_};
        }
        s.active_light_ = -1;
        s.tab_ = 0;
        break;
    case Command::ENVIRONMENT: s.active_light_ = -1; s.tab_ = 1; s.eyedropper_=false; break;
    case Command::CAMERA:
        if (s.mode_ == Mode::RENDER) {
            s.active_light_ = -1;
            s.tab_          = 3;
        }
        break;
    case Command::LENS_RESET:
        if (s.mode_ == Mode::RENDER && s.ViewportReady() && s.perspective_) {
            s.lens_ = {};
        }
        break;
    case Command::LENS_PRESET:
        if (s.mode_ == Mode::RENDER && s.ViewportReady() && s.perspective_ &&
            value >= CameraLens::min_focal_ && value <= CameraLens::max_focal_) {
            s.lens_.focal_mm_ = float(value);
        }
        break;
    case Command::IMAGE:
        if (s.mode_ == Mode::RENDER && s.tier_ == RenderTier::TRACE &&
            s.finish_split_) {
            s.tab_ = 2;
            s.tool_ = ViewportTool::SELECT;
            s.eyedropper_ = false;
        }
        break;
    case Command::TRACE:
    case Command::RENDER:
        if (s.mode_ == Mode::RENDER) {
            const auto tier = command == Command::TRACE ? RenderTier::TRACE
                              : value == int(RenderTier::HIGH) ? RenderTier::HIGH
                                                               : RenderTier::NORMAL;
            // Keep the lamp inspector when comparing engines. Re-selecting a tier opens settings.
            if (s.tier_ == tier || !s.LampSelected() || s.tab_ != 0) {
                s.tab_ = 2;
            }
            s.tier_ = tier;
            s.eyedropper_ = false;
        }
        break;
    case Command::RASTER_MSAA:
        if (value == 1 || value == 2 || value == 4 || value == 8) {
            s.raster_.msaa_ = value;
        }
        break;
    case Command::RASTER_SHADOWS: s.raster_.shadows_ = !s.raster_.shadows_; break;
    case Command::HIGH_SHADOW_SIZE:
        if (value == 512 || value == 1024 || value == 2048) {
            s.raster_.shadow_size_ = value;
        }
        break;
    case Command::HIGH_INDIRECT: s.raster_.indirect_ = !s.raster_.indirect_; break;
    case Command::HIGH_CONTACT: s.raster_.contact_ = !s.raster_.contact_; break;
    case Command::HIGH_REFLECTIONS: s.raster_.reflections_ = !s.raster_.reflections_; break;
    case Command::TRACE_PREVIEW_SAMPLES: s.preview_samples_ = std::clamp(value, 1, 128); break;
    case Command::TRACE_VIEWPORT: s.trace_preview_ = !s.trace_preview_; break;
    case Command::PRESET:     EditFinish(s, command, value); break;
    case Command::SAMPLES:    s.samples_ = std::clamp(value, 16, 256); break;
    case Command::TRACE_PRESET:
        if (value >= 0 && std::size_t(value) < kTracePresets.size()) {
            s.samples_ = kTracePresets[value].samples_;
            s.bounces_ = kTracePresets[value].bounces_;
        }
        break;
    case Command::RESOLUTION: s.resolution_ = std::clamp(value, 0, 1); break;
    default:                  break;
    }
    /*
     * Invalidating the single-mesh selection also dismisses its repair tools.
     */
    if (previous != s.active_) {
        s.operation_ = 0;
        s.parts_.clear();
    }
    if (!s.Single() || s.objects_[s.active_].locked_ || s.objects_[s.active_].hidden_) {
        if (s.mode_ == Mode::EDIT) {
            s.mode_ = Mode::OBJECT;
            s.parts_.clear();
        }
        s.page_ = Page::OBJECT;
    }
    if (previous != s.active_ || !s.SurfaceEditing()) s.surface_ = {};
    if (s.menu_ != Menu::FINISH_LIST) {
        s.finish_library_.reset();
    }
    if (!s.CanFinish() || s.tab_ != 0) {
        s.finish_split_ = 0;
        s.eyedropper_ = false;
    }
    if (s.handle_tool_ == MeshHandle::KNIFE &&
        (command == Command::VERTEX || command == Command::EDGE || command == Command::FACE)) {
        s.handle_tool_ = MeshHandle::NONE;
    }
    const bool cutting = (s.handle_tool_ == MeshHandle::LOOP_CUT && s.selection_ == 1) ||
                         s.handle_tool_ == MeshHandle::KNIFE;
    if (s.mode_ != Mode::EDIT || (!cutting && s.parts_.empty()) || command == Command::TOOL ||
        (command == Command::OPERATOR && value < 0) || command == Command::BACK) {
        s.handle_tool_ = MeshHandle::NONE;
    }
}

}
