/**
 * @file v.h
 * @brief Describe the visible branches crossing one recycled scene row.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_BRANCH_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_BRANCH_V_H

#include "../base/base.h"
#include <cstdint>

namespace XOS::Sr3d::Detail {

/** @brief One grid for the collection, group toggles, guides, selection and inline editor. */
struct SceneBranch {
    static constexpr float kStep    = 18;
    static constexpr float kCaption = 26;

    /** @brief Depth zero denotes a direct child of the collection. */
    int depth_{};
    /** @brief Bit d is set if another visible sibling follows at depth d. */
    std::uint64_t continuing_{};
    /** @brief Distinguish collapsed groups from leaves and groups with visible children. */
    bool expandable_{}, children_{};

    /** @brief Return the left edge of a row's selectable body in list coordinates. */
    [[nodiscard]] static float Body(int depth, float width) noexcept;
    /** @brief Return a single paint layer for this row's guides, independent of depth. */
    [[nodiscard]] Node Guides(float width) const;
};
}
#endif
