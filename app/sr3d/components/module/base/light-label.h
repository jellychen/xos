/**
 * @file light-label.h
 * @brief Share one light ordering between the menu, inspector and tree.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_LIGHT_LABEL_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_LIGHT_LABEL_H

#include "base.h"
#include "app/sr3d/model/lamp.h"
#include "app/sr3d/model/scene-outline.h"
#include <array>

namespace XOS::Sr3d::Detail {
inline constexpr std::array kLampTitles{"@lightPoint", "@lightSpot", "@lightSun", "@lightArea"};
inline constexpr std::array kLampIcons{"light-point", "light-spot", "light-sun", "light-area"};

/**
 * @brief Resolve a lamp label in document order, preserving a user-defined scene name.
 * @param kind Emitter type used for unnamed rows.
 * @param index Zero-based emitter index.
 * @param alias Optional scene label, borrowed for this call.
 * @return Localized numbered title or the exact user-supplied name.
 */
[[nodiscard]] inline std::string LampName(Lamp::Kind kind, int index, Key alias = {}) {
    return alias.empty() ? Translate(kLampTitles[kind]) + " " + std::to_string(index + 1)
                         : std::string(alias);
}

/**
 * @brief Resolve the selected light even inside a collapsed folder.
 * @param scene Window-local scene hierarchy.
 * @param kind Selected lamp type.
 * @param index Index in the current lighting rig.
 * @return The same title used by the scene tree.
 */
[[nodiscard]] inline std::string LampTitle(const SceneOutline& scene, Lamp::Kind kind, int index) {
    for (const auto& row : scene.rows_) {
        if (row.kind_ == SceneKind::LIGHT && row.index_ == index) {
            return LampName(kind, index, row.alias_);
        }
    }
    return LampName(kind, index);
}
}
#endif
