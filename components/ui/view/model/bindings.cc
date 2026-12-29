/**
 * @file bindings.cc
 * @brief Resolve per-layout commands, menus, data models and reusable row factories.
 */

#include "bindings.h"
#include "command-list.h"
#include "../../renderer/control-glyph.h"

#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW)
#include "../controller/container/list-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
#include "../controller/container/table-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_VIEW)
#include "../controller/container/tree-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_BUTTON)
#include "../controller/basic/button.h"
#endif

namespace XOS::UI {

/**
 * @brief Register the factory and rebinding callbacks for reusable item views.
 * @param name Name used for lookup.
 * @param create Create.
 * @param bind Bind.
 * @return True if the operation succeeds.
 */
bool Bindings::AddItemTemplate(std::string name, CreateItem create, BindItem bind) {
    return !name.empty() && create && bind &&
           item_templates_
               .try_emplace(std::move(name), ItemTemplate{std::move(create), std::move(bind)})
               .second;
}

/**
 * @brief Install a reusable item factory and binder for a named row source.
 * @param target Destination of the operation.
 * @param model Model supplying the row data.
 * @param itemTemplate Item template.
 * @return True if the operation succeeds.
 */
bool Bindings::BindItems(Element& target, std::string_view model, std::string_view itemTemplate)
    const {
#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW)
    const auto it   = item_templates_.find(itemTemplate);
    auto*      list = dynamic_cast<ListView*>(&target);
    if (it != item_templates_.end() && list) {
        const auto data = FindModel(model);
        return data && list->SetDataModel(data, it->second.create_, it->second.bind_);
    }
#endif
    return false;
}

/**
 * @brief Make a row provider available to layouts in this scope.
 * @param name Name used for lookup.
 * @param model Model supplying the row data.
 * @return True if the operation succeeds.
 */
bool Bindings::AddModel(std::string name, std::shared_ptr<DataModel> model) {
    return !name.empty() && model && models_.try_emplace(std::move(name), std::move(model)).second;
}

/**
 * @brief Register a shared drag session under a layout-local key.
 * @param name Name used for lookup.
 * @param drag Drag.
 * @return True if the operation succeeds.
 */
bool Bindings::AddDragGroup(std::string name, std::shared_ptr<DragDrop> drag) {
    return !name.empty() && drag &&
           drag_groups_.try_emplace(std::move(name), std::move(drag)).second;
}

/**
 * @brief Register an action and its optional keyboard shortcut in this scope.
 * @param name Name used for lookup.
 * @param command Command associated with this action.
 * @param key Lookup key.
 * @param icon Icon.
 * @return True if the operation succeeds.
 */
bool Bindings::AddCommand(
    std::string              name,
    std::shared_ptr<Command> command,
    std::optional<Shortcut>  key,
    std::string_view         icon) {
    if (name.empty() || !command || commands_.contains(name) ||
        (!icon.empty() && !Detail::ParseControlGlyph(icon))) {
        return false;
    }
    if (key) {
        if (key->letter_ >= 'A' && key->letter_ <= 'Z') {
            key->letter_ += 'a' - 'A';
        }
        if (key->letter_ < 'a' || key->letter_ > 'z') {
            return false;
        }
        for (const auto& entry : shortcuts_) {
            if (entry.first == *key) {
                return false;
            }
        }
        shortcuts_.emplace_back(*key, command);
    }
    auto entry = std::make_shared<Action>(Action{name, std::move(command), key, std::string(icon)});
    commands_.emplace(std::move(name), std::move(entry));
    return true;
}

/**
 * @brief Resolve the row provider associated with a layout key.
 * @param name Name used for lookup.
 * @return Shared model, or null if the name is not registered.
 */
std::shared_ptr<DataModel> Bindings::FindModel(std::string_view name) const {
    const auto it = models_.find(name);
    return it == models_.end() ? nullptr : it->second;
}

/**
 * @brief Look up a command together with its local shortcut and icon.
 * @param name Name used for lookup.
 * @return Shared action, or null if unavailable.
 */
std::shared_ptr<const Bindings::Action> Bindings::FindAction(std::string_view name) const {
    const auto it = commands_.find(name);
    return it == commands_.end() ? nullptr : it->second;
}

/**
 * @brief Find a command registered in this binding scope.
 * @param name Name used for lookup.
 * @return Shared command, or null if the name is not registered.
 */
std::shared_ptr<Command> Bindings::FindCommand(std::string_view name) const {
    const auto action = FindAction(name);
    return action ? action->command_ : nullptr;
}

/**
 * @brief Register an ordered list of existing command keys. Example: "undo|redo|-|paste".
 * @param name Name used for lookup.
 * @param title User-visible title.
 * @param commands Commands in display order.
 * @return True if the operation succeeds.
 */
bool Bindings::AddMenu(std::string name, std::string title, std::string_view commands) {
    if (name.empty() || name == "-" || name.find('|') != std::string::npos || title.empty() ||
        menus_.contains(name)) {
        return false;
    }
    auto group = std::make_shared<Menu>(Menu{name, std::move(title), {}});
    if (!Detail::VisitCommandList(commands, true, [&](std::string_view key) {
            const auto action = key == "-" ? nullptr : FindAction(key);
            if (!action && key != "-") {
                return false;
            }
            group->items_.push_back(action);
            return true;
        })) {
        return false;
    }
    return menus_.emplace(std::move(name), std::move(group)).second;
}

/**
 * @brief Find a registered menu and its ordered entries.
 * @param name Name used for lookup.
 * @return Shared menu, or null if unavailable.
 */
std::shared_ptr<const Bindings::Menu> Bindings::FindMenu(std::string_view name) const {
    const auto it = menus_.find(name);
    return it == menus_.end() ? nullptr : it->second;
}

/**
 * @brief Add live command groups to the AppKit main menu until the returned handle is reset.
 * @param names Registered names in display order.
 * @return A token that keeps the subscription active until released.
 */
Observation Bindings::InstallApplicationMenu(std::string_view names) const {
#if defined(__APPLE__) && !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
    std::vector<std::shared_ptr<const Menu>> groups;
    if (!Detail::VisitCommandList(names, false, [&](std::string_view key) {
            const auto group = FindMenu(key);
            if (!group || std::ranges::find(groups, group) != groups.end()) {
                return false;
            }
            groups.push_back(group);
            return true;
        })) {
        return {};
    }
    return Detail::InstallAppKitMenus(groups);
#else
    (void)names;
    return {};
#endif
}

/**
 * @brief Dispatch a shortcut to the matching enabled action.
 * @param key Lookup key.
 * @return True if the event was handled.
 */
bool Bindings::HandleKey(const KeyEvent& key) const {
    for (const auto& [shortcut, command] : shortcuts_) {
        if (shortcut.Matches(key)) {
            return command->Invoke();
        }
    }
    return false;
}

/**
 * @brief Resolve a named binding for the target attribute.
 * @param target Destination of the operation.
 * @param attribute Attribute.
 * @param name Binding scope to apply.
 * @return True if the operation succeeds.
 */
bool Bindings::Bind(Element& target, std::string_view attribute, std::string_view name) const {
#if !defined(XOS_UI_DISABLE_VIEW_BUTTON)
    if (attribute == "bind-command") {
        const auto command = FindCommand(name);
        auto*      button  = dynamic_cast<Button*>(&target);
        return command && button && button->SetCommand(command);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
    if (attribute == "bind-model") {
        if (auto* table = dynamic_cast<TableView*>(&target)) {
            const auto model = FindModel(name);
            return model && table->SetDataModel(model);
        }
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW)
    if (attribute == "bind-drag") {
        const auto it   = drag_groups_.find(name);
        auto*      list = dynamic_cast<ListView*>(&target);
        return it != drag_groups_.end() && list && list->SetDragDrop(it->second);
    }
    if (attribute == "bind-model") {
        const auto model = FindModel(name);
        auto*      list  = dynamic_cast<ListView*>(&target);
        return model && list && list->SetDataModel(model);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_VIEW)
    if (attribute == "bind-selection") {
        const auto model = FindModel(name);
        auto*      tree  = dynamic_cast<TreeView*>(&target);
        return model && tree && tree->BindSelection(model);
    }
#endif
    return false;
}

}
