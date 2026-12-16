/**
 * @file workspace-art.h
 * @brief Shared workspace glyphs and colors for lists, previews and forms.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_WORKSPACE_ART_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_WORKSPACE_ART_H

#include "view.h"
#include "../../biz/storage/disk.h"
#include <components/ui/view/controller/basic/svg.h>

namespace XOS::PocketFolder {

/**
 * @brief Resolve the main folder fill for a color chip.
 * @param index Palette index.
 * @return Opaque foreground color.
 */
[[nodiscard]] SkColor FolderColor(std::size_t index);

/**
 * @brief Repaint a workspace icon while keeping its branch paths intact.
 * @param image Existing SVG control.
 * @param color Selected folder palette index.
 */
void SetWorkspaceArt(UI::SvgView& image, std::size_t color);

/**
 * @brief Append workspace artwork to a retained view.
 * @param parent Target row or preview.
 * @param color Selected folder palette index.
 * @param size Logical square before any caller-specific fitting.
 * @return Attached SVG control.
 */
std::shared_ptr<UI::SvgView> WorkspaceArt(Group& parent, std::size_t color, int size);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_WORKSPACE_ART_H
