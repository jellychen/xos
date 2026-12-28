/**
 * @file projection.cc
 * @brief Derive labels and folder summaries from one document snapshot.
 */
#include "v.h"
#include "app/sr3d/model/mesh-version.h"
#include "../base/light-label.h"
#include "../material-label/v.h"
#include <array>

namespace XOS::Sr3d::Detail {
/** @brief Resolve localized names without changing original filenames or primitive types. */
SceneChanged DescribeScene(const State& state) {
    SceneChanged scene;
    scene.expanded_    = state.expanded_;
    scene.editable_    = state.ObjectReady();
    scene.selectable_  = state.ViewportReady() && !state.eyedropper_;
    scene.render_      = state.mode_ == Mode::RENDER;
    scene.animate_     = state.animate_;
    scene.environment_ = !state.objects_.empty() && scene.render_ && state.filter_ != 1;
    std::array<int, 8>         counts{};
    std::array<std::string, 8> shapeNames;
    std::vector<int>           ordinals;
    for (const auto& item : state.objects_) {
        ordinals.push_back(item.kind_ < 0 ? 0 : ++counts.at(item.kind_));
    }
    scene.rows_.reserve(state.scene_.rows_.size() + 1);
    scene.light_rows_.reserve(state.lighting_.lamps_.size());
    std::vector<int> parents;
    for (const auto& entry : state.scene_.rows_) {
        const auto i = entry.index_;
        parents.resize(entry.depth_);
        auto& row     = scene.rows_.emplace_back();
        row.entry_    = entry;
        row.selected_ = state.scene_extra_.contains(entry.id_);
        row.visible_  = true;
        if (entry.kind_ == SceneKind::FOLDER) {
            row.icon_ = entry.expanded_ ? "tree-folder-open" : "tree-folder";
            parents.push_back(int(scene.rows_.size()) - 1);
        } else if (entry.kind_ == SceneKind::LIGHT) {
            scene.light_rows_.push_back(scene.rows_.size() - 1);
            const auto& lamp = state.lighting_.lamps_[i];
            row.title_       = LampName(lamp.kind_, i, entry.alias_);
            row.icon_        = kLampIcons[lamp.kind_];
            row.hidden_      = lamp.hidden_;
            row.tint_        = lamp.color_;
            row.selected_ |= state.LampSelected() && state.active_light_ == i;
            row.visible_ &= state.LightWorkspace() && state.filter_ != 1;
        } else {
            const auto& item = state.objects_[i];
            row.visible_ &= state.filter_ != 2;
            row.icon_  = item.reference_ ? "pbr-image" : item.version_ && item.version_->text_ ? "type" : "tree-mesh";
            row.title_ = item.name_;
            if (i == 0 && state.SampleRoot()) {
                row.title_ = Translate(state.repaired_ ? "@duplicate" : "@dragon");
            } else if (item.kind_ >= 0) {
                row.icon_   = "shape-" + std::to_string(item.kind_);
                auto& title = shapeNames[item.kind_];
                if (title.empty()) {
                    title = Translate("@shape" + std::to_string(item.kind_));
                }
                row.title_ = title;
                if (ordinals[i] > 1) {
                    row.title_ += " " + std::to_string(ordinals[i]);
                }
            }
            row.hidden_   = item.hidden_;
            row.locked_   = item.locked_;
            row.excluded_ = state.Excluded(i);
            row.selected_ |=
                state.selected_objects_.contains(i) && !(scene.render_ && state.tab_ == 1);
            if (scene.render_ && !item.reference_) {
                static const auto initial =
                    std::make_shared<const Finish>(Recipe(FinishKind::METAL));
                row.finish_ = item.finishes_.choices_[int(item.finishes_.active_)];
                if (!row.finish_) {
                    row.finish_ = initial;
                }
                row.material_ =
                    Translate(PresetTitle(int(item.finishes_.active_), row.finish_->preset_));
            }
        }
        if (row.visible_ && entry.depth_ > 0) {
            scene.rows_[parents[entry.depth_ - 1]].expandable_ = true;
        }
        if (!entry.alias_.empty()) {
            row.title_ = entry.alias_;
        }
        if (row.selected_ &&
            (!scene.active_ || (entry.kind_ == SceneKind::OBJECT && i == state.active_))) {
            scene.active_ = entry.id_;
        }
        if (entry.kind_ != SceneKind::FOLDER) {
            for (const auto parent : parents) {
                auto& group = scene.rows_[parent];
                group.mixed_ |= group.count_ && group.hidden_ != row.hidden_;
                group.hidden_ = group.count_ ? group.hidden_ && row.hidden_ : row.hidden_;
                ++group.count_;
            }
        }
    }
    if (scene.environment_ || ShowRepairSource(state)) {
        auto& row    = scene.rows_.emplace_back();
        row.visible_ = row.helper_ = true;
        row.title_ = Translate(scene.environment_ ? "@environment" : "@source");
        row.icon_ = scene.environment_ ? "lightbulb" : "tree-mesh";
        row.hidden_ = !scene.environment_;
        row.selected_ = scene.environment_ && state.tab_ == 1;
        row.material_ = scene.environment_ && state.lighting_.panorama_ ? "IBL" : "";
    }
    return scene;
}
}
