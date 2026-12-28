/**
 * @file edit-tool.h
 * @brief Match drag tools to the same labels and icons in the toolbar and inspector.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_EDIT_TOOL_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_EDIT_TOOL_H

#include "state.h"
#include <string_view>

namespace XOS::Sr3d::Detail {

/** @brief Static resources for one active mesh handle. */
struct EditTool {
    std::string_view title_;
    std::string_view icon_;
};

/** @brief Resolve the resource keys without allocating or retaining a translated label. */
[[nodiscard]] constexpr EditTool DescribeTool(MeshHandle tool) noexcept {
    switch (tool) {
    case MeshHandle::EXTRUDE:  return {"@extrude", "edit-face-extrude"};
    case MeshHandle::INSET:    return {"@inset", "edit-inset"};
    case MeshHandle::BEVEL:    return {"@bevel", "edit-bevel"};
    case MeshHandle::ROUND:    return {"@edgeRound", "edit-round"};
    case MeshHandle::LOOP_CUT: return {"@loop", "edit-loopcut"};
    case MeshHandle::KNIFE:    return {"@freeKnife", "edit-knife"};
    case MeshHandle::NONE:     return {"@mesh", "mesh"};
    }
    return {};
}

}
#endif
