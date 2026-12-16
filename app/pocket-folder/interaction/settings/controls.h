/**
 * @file controls.h
 * @brief Shared controls for the four settings categories.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SETTINGS_CONTROLS_H
#define APP_POCKET_FOLDER_INTERACTION_SETTINGS_CONTROLS_H

#include "../main/desktop.h"
#include <components/ui/view/controller/basic/switch.h>
#include <components/ui/view/controller/basic/combo-box.h>

namespace XOS::PocketFolder {

/**
 * @brief Render a group title and boxed content.
 * @param list Scrollable settings.
 * @param title Localized heading key.
 * @return Attached group.
 */
Panel Category(Group& list, const char* title);

/**
 * @brief Add a settings row with an icon and two lines of text.
 * @param section Category host.
 * @param icon Bundled asset stem.
 * @param color Icon backing.
 * @param title Caption key.
 * @param description Resolved subtitle.
 * @return Attached row.
 */
Panel Setting(
    Group&             section,
    const char*        icon,
    SkColor            color,
    const char*        title,
    const std::string& description);

/**
 * @brief Attach a switch initialized from a system or application setting.
 * @param desktop Session owner.
 * @param row Setting host.
 * @param title Localized caption key.
 * @param checked Initial checked state.
 * @return Attached switch without a change listener.
 */
std::shared_ptr<UI::Switch>
SettingSwitch(Desktop& desktop, Group& row, const char* title, bool checked);

/**
 * @brief Attach a persistent switch to the current row.
 * @param desktop Session owner.
 * @param row Setting host.
 * @param title Localized caption key.
 * @param key Storage key.
 * @param initial Default for first use.
 * @return Attached switch.
 */
std::shared_ptr<UI::Switch>
Toggle(Desktop& desktop, Group& row, const char* title, const std::string& key, bool initial);

/**
 * @brief Create a dark dropdown with keyboard navigation.
 * @param desktop Session owner.
 * @param row Setting host.
 * @param id Stable control identifier.
 * @param items Option labels.
 * @param selected Active index.
 * @param change Index change handler.
 */
void Choices(
    Desktop&                       desktop,
    Group&                         row,
    const char*                    id,
    std::vector<std::string>       items,
    std::size_t                    selected,
    UI::ComboBox::SelectionHandler change);

/**
 * @brief Build workspace settings and mounting controls.
 * @param desktop Session owner.
 * @param list Scrollable settings.
 */
void WorkspaceSettings(Desktop& desktop, Group& list);

/**
 * @brief Build cache and maintenance controls.
 * @param desktop Session owner.
 * @param list Scrollable settings.
 */
void StorageSettings(Desktop& desktop, Group& list);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SETTINGS_CONTROLS_H
