/**
 * @file bindings.h
 * @brief Resolve per-layout commands, menus, data models and reusable row factories.
 */

#ifndef XOS_UI_VIEW_MODEL_BINDINGS_H
#define XOS_UI_VIEW_MODEL_BINDINGS_H

#include "command.h"

#include <map>
#include <functional>
#include <optional>

namespace XOS::UI {

class DataModel;
class DragDrop;
class Element;

/**
 * @brief Per-layout application objects, shared by C++ and XML. No process-wide registry.
 */
class Bindings final {
public:

    /**
     * @brief Make a row provider available to layouts in this scope.
     * @param name Name used for lookup.
     * @param model Model supplying the row data.
     * @return True if the operation succeeds.
     */
    bool AddModel(std::string name, std::shared_ptr<DataModel> model);

    /**
     * @brief Presentation is local to a binding scope. The underlying Command stays live.
     */
    struct Action {
        /**
         * @brief Lookup name used when resolving this entry.
         */
        std::string name_;

        /**
         * @brief Command associated with this action or control.
         */
        std::shared_ptr<Command> command_;

        /**
         * @brief Optional keyboard gesture associated with the command.
         */
        std::optional<Shortcut> shortcut_;

        /**
         * @brief Icon drawn next to the corresponding label.
         */
        std::string icon_;
    };
    struct Menu;

    /**
     * @brief Look up a command together with its local shortcut and icon.
     * @param name Name used for lookup.
     * @return Shared const action, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<const Action> FindAction(std::string_view name) const;

    /**
     * @brief Find a registered menu and its ordered entries.
     * @param name Name used for lookup.
     * @return Shared const menu, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<const Menu> FindMenu(std::string_view name) const;

    /**
     * @brief Register an ordered list of existing command keys. Example: "undo|redo|-|paste".
     * @param name Name used for lookup.
     * @param title User-visible title.
     * @param commands Commands in display order.
     * @return True if the operation succeeds.
     */
    bool AddMenu(std::string name, std::string title, std::string_view commands);

    /**
     * @brief Add live command groups to the AppKit main menu until the returned handle is reset.
     * @param names Registered names in display order.
     * @return A token that keeps the subscription active until released.
     */
    [[nodiscard]] Observation InstallApplicationMenu(std::string_view names) const;

    /**
     * @brief Register reusable list or grid item views for one layout, with a binder run on reuse.
     */
    using CreateItem = std::function<std::shared_ptr<Element>()>;
    using BindItem   = std::function<void(Element&, std::size_t)>;

    /**
     * @brief Register the factory and rebinding callbacks for reusable item views.
     * @param name Name used for lookup.
     * @param create Create.
     * @param bind Bind.
     * @return True if the operation succeeds.
     */
    bool AddItemTemplate(std::string name, CreateItem create, BindItem bind);

    /**
     * @brief Install a reusable item factory and binder for a named row source.
     * @param target Destination of the operation.
     * @param model Model supplying the row data.
     * @param itemTemplate Item template.
     * @return True if the operation succeeds.
     */
    bool BindItems(Element& target, std::string_view model, std::string_view itemTemplate) const;

    /**
     * @brief Register an action and its optional keyboard shortcut in this scope.
     * @param name Name used for lookup.
     * @param command Command associated with this action.
     * @param key Lookup key.
     * @param icon Icon.
     * @return True if the operation succeeds.
     */
    bool AddCommand(
        std::string              name,
        std::shared_ptr<Command> command,
        std::optional<Shortcut>  key  = {},
        std::string_view         icon = {});

    /**
     * @brief Register a shared drag session under a layout-local key.
     * @param name Name used for lookup.
     * @param drag Drag.
     * @return True if the operation succeeds.
     */
    bool AddDragGroup(std::string name, std::shared_ptr<DragDrop> drag);

    /**
     * @brief Resolve the row provider associated with a layout key.
     * @param name Name used for lookup.
     * @return Shared model, or null if the name is not registered.
     */
    [[nodiscard]] std::shared_ptr<DataModel> FindModel(std::string_view name) const;

    /**
     * @brief Find a command registered in this binding scope.
     * @param name Name used for lookup.
     * @return Shared command, or null if the name is not registered.
     */
    [[nodiscard]] std::shared_ptr<Command> FindCommand(std::string_view name) const;

    /**
     * @brief Dispatch a shortcut to the matching enabled action.
     * @param key Lookup key.
     * @return True if the event was handled.
     */
    bool HandleKey(const KeyEvent& key) const;

    /**
     * @brief Resolve a named binding for the target attribute.
     * @param target Destination of the operation.
     * @param attribute Attribute.
     * @param name Binding scope to apply.
     * @return True if the operation succeeds.
     */
    bool Bind(Element& target, std::string_view attribute, std::string_view name) const;

private:

    struct ItemTemplate;

    /**
     * @brief Registered factories for constructing and rebinding rows.
     */
    std::map<std::string, ItemTemplate, std::less<>> item_templates_;

    /**
     * @brief Data sources available by declaration name.
     */
    std::map<std::string, std::shared_ptr<DataModel>, std::less<>> models_;

    /**
     * @brief Named actions shared between controls and menus.
     */
    std::map<std::string, std::shared_ptr<const Action>, std::less<>> commands_;

    /**
     * @brief Menu definitions available to menu bars.
     */
    std::map<std::string, std::shared_ptr<const Menu>, std::less<>> menus_;

    /**
     * @brief Named scopes used to match compatible drag sources and targets.
     */
    std::map<std::string, std::shared_ptr<DragDrop>, std::less<>> drag_groups_;

    /**
     * @brief Keyboard gestures mapped to registered actions.
     */
    std::vector<std::pair<Shortcut, std::shared_ptr<Command>>> shortcuts_;
};

}

#include "bound-menu.h"

#include "item-template.h"

#endif  // XOS_UI_VIEW_MODEL_BINDINGS_H
