/**
 * @file fields.h
 * @brief Shared workspace summaries, field labels and draft choices for native dialogs.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_DIALOG_FIELDS_H
#define APP_POCKET_FOLDER_INTERACTION_DIALOG_FIELDS_H

#include "../main/desktop.h"
#include <components/ui/view/controller/basic/check-box.h>

namespace XOS::PocketFolder {

/**
 * @brief Check a portable disk stem or workspace name before any filesystem mutation.
 * @param name One UTF-8 path component.
 * @return True for a nonempty component supported by the catalog.
 */
[[nodiscard]] bool ValidComponent(std::string_view name);

/**
 * @brief Render the workspace associated with an operation using current volume data.
 * @param desktop Active desktop.
 * @param form Parent form layout.
 * @param name Workspace to describe.
 * @return Number of retained snapshots, or zero when unavailable.
 */
std::size_t WorkspacePreview(Desktop& desktop, Group& form, const std::string& name);

/**
 * @brief Group a persistent field label with its input.
 * @param form Parent form.
 * @param key Localized label key.
 * @return Column for the input.
 */
[[nodiscard]] Panel LabeledField(Group& form, const char* key);

/**
 * @brief Append a small line of guidance following a control.
 * @param form Parent form.
 * @param key Localized description key.
 */
void FieldNote(Group& form, const char* key);

/**
 * @brief Create a local checkbox whose value is applied only on submission.
 * @param form Parent layout.
 * @param key Caption key and control identifier.
 * @param checked Initial selection.
 * @return Checkbox owned by the form.
 */
[[nodiscard]] std::shared_ptr<UI::CheckBox> Option(Group& form, const char* key, bool checked);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_DIALOG_FIELDS_H
