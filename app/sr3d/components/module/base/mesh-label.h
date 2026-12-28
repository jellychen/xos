/**
 * @file mesh-label.h
 * @brief Name one scene mesh consistently in inspection, repair and export.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_MESH_LABEL_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_MESH_LABEL_H

#include "state.h"
#include "app/sr3d/components/res/assets.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Match the scene tree's ordinal for a single mesh, independent of folder order.
 * @param state Current document.
 * @param entry Selected mesh row, including a user-supplied alias when present.
 * @return Localized object label without modifying the underlying asset name.
 */
[[nodiscard]] inline std::string MeshTitle(const State& state, const SceneEntry& entry) {
    if (entry.kind_ != SceneKind::OBJECT || entry.index_ < 0 ||
        std::size_t(entry.index_) >= state.objects_.size()) {
        return {};
    }
    if (!entry.alias_.empty()) {
        return entry.alias_;
    }
    if (!entry.index_ && state.SampleRoot()) {
        return Translate(state.repaired_ ? "@duplicate" : "@dragon");
    }
    const auto& item = state.objects_[entry.index_];
    if (item.kind_ < 0) {
        return item.name_;
    }
    auto label   = Translate("@shape" + std::to_string(item.kind_));
    int  ordinal = 1;
    for (int i = 0; i < entry.index_; ++i) {
        ordinal += state.objects_[i].kind_ == item.kind_;
    }
    if (ordinal > 1) {
        label += " " + std::to_string(ordinal);
    }
    return label;
}

/**
 * @brief Resolve only the active row without building another scene projection.
 * @param state Current document.
 * @return The label of the single selection, or an empty title for a detached row.
 */
[[nodiscard]] inline std::string SelectedMeshTitle(const State& state) {
    if (state.Single()) {
        for (const auto& entry : state.scene_.rows_) {
            if (entry.kind_ == SceneKind::OBJECT && entry.index_ == state.active_) {
                return MeshTitle(state, entry);
            }
        }
    }
    return {};
}

}
#endif
