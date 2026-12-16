/**
 * @file file-row.h
 * @brief Defines a reusable, fully rebound file list row.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_FILES_FILE_ROW_H
#define APP_POCKET_FOLDER_INTERACTION_FILES_FILE_ROW_H

#include "../shared/view.h"
#include <components/ui/view/controller/basic/svg.h>

namespace XOS::PocketFolder {

/**
 * @brief One view per visible file, recycled by the shared UI list.
 */
class FileRow final : public Group {
public:

    /**
     * @brief Construct reusable cells without reading a directory.
     * @param grid True for a fixed-height tile inside a virtual grid row.
     */
    explicit FileRow(bool grid = false);

    /**
     * @brief Rebind all visible content, actions and accessibility labels.
     * @param name File basename.
     * @param art Vector asset path.
     * @param detail Size or folder indicator.
     * @param action Action for the current path.
     * @param modified Modification date.
     * @param selected Highlight this row.
     * @param preview Independent trailing preview action when available.
     */
    void Bind(
        const std::string&    name,
        std::string_view      art,
        const std::string&    detail,
        std::function<void()> action,
        std::string_view      modified = {},
        bool                  selected = false,
        std::function<void()> preview  = {});

    /**
     * @brief Request a photo host once for the current entry.
     * @return A fresh destination, or null when this binding already has one.
     */
    [[nodiscard]] Panel Photo();

private:

    /**
     * @brief Icon frame and optional detached-on-recycle photo destination.
     */
    Panel frame_, photo_;

    /**
     * @brief Additional list-only kind and dedicated preview button.
     */
    Label                        kind_;
    std::shared_ptr<UI::Element> rule_;
    Button                       preview_;

    /**
     * @brief Current file icon.
     */
    std::shared_ptr<UI::SvgView> icon_;

    /**
     * @brief Primary action for opening a directory or preview.
     */
    Label name_;

    /**
     * @brief Full-row pointer and keyboard activation target.
     */
    Button open_;

    /**
     * @brief Right-aligned size or file status.
     */
    Label detail_;

    /**
     * @brief Date bound to the current file entry.
     */
    Label modified_;

    /**
     * @brief Asset last bound to this recycled row.
     */
    std::string art_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_FILES_FILE_ROW_H
