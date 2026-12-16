/**
 * @file modal.h
 * @brief Creates real owner-modal windows and nested desktop file pickers.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_DIALOG_MODAL_H
#define APP_POCKET_FOLDER_INTERACTION_DIALOG_MODAL_H

#include "../main/desktop.h"
#include <components/ui/view/interaction/file-picker-options.h>

namespace XOS::PocketFolder {

/**
 * @brief Even logical width keeps owner-centered native dialogs on the pixel grid.
 */
inline constexpr int kFormWidth = 446;

/**
 * @brief Additional room for the new disk location and its extension.
 */
inline constexpr int kDiskFormWidth = 478;

/**
 * @brief Extra space for full paths and change states.
 */
inline constexpr int kChangesWidth = 556;

using Submit     = std::function<std::string()>;
using PathAction = std::function<void(const std::filesystem::path&)>;

/**
 * @brief Create an inset form body.
 * @param title Localized dialog heading.
 * @return Unattached modal content.
 */
[[nodiscard]] Panel Form(const std::string& title);

/**
 * @brief Identify the object being changed with artwork and optional guidance.
 * @param form Dialog body.
 * @param artwork Bundled SVG path.
 * @param subject Visible object name.
 * @param note Optional secondary line.
 */
void Subject(
    Group&             form,
    std::string_view   artwork,
    const std::string& subject,
    const std::string& note = {});

/**
 * @brief Present a form with in-place validation and a native modal owner.
 * @param desktop Current desktop.
 * @param body Detached content.
 * @param title Native window title.
 * @param accept Primary action.
 * @param submit Empty string on success or localized validation failure.
 * @param danger True for irreversible actions.
 * @param width Logical width shared by measurement and native presentation.
 * @return Primary action button.
 */
[[nodiscard]] Button Present(
    Desktop&           desktop,
    const Panel&       body,
    const std::string& title,
    const std::string& accept,
    Submit             submit,
    bool               danger = false,
    int                width  = kFormWidth);

/**
 * @brief Confirm a sensitive storage operation in its own modal window.
 * @param desktop Current desktop.
 * @param title Localized action.
 * @param subject Affected file or workspace.
 * @param hint Explanation of consequences.
 * @param submit Operation invoked only after confirmation.
 * @param danger Highlight destructive actions.
 */
void Confirm(
    Desktop&           desktop,
    const std::string& title,
    const std::string& subject,
    const std::string& hint,
    Submit             submit,
    bool               danger = true);

/**
 * @brief Present a native child picker owned by the current form.
 * @param desktop Current desktop.
 * @param mode Open, save or select a folder.
 * @param title Localized title.
 * @param filename Suggested basename.
 * @param action Receives the accepted host path.
 * @param extension Optional file extension without a leading dot.
 */
void Pick(
    Desktop&                     desktop,
    UI::FilePickerMode           mode,
    const std::string&           title,
    const std::filesystem::path& filename,
    PathAction                   action,
    std::string_view             extension = {});

/**
 * @brief Return form validation feedback and schedule the parent only on success.
 * @param desktop Current desktop.
 * @param status Storage result.
 * @return Inline error or an empty success value.
 */
[[nodiscard]] std::string Complete(Desktop& desktop, Status status);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_DIALOG_MODAL_H
