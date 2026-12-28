#pragma once

#include "command.h"

#include <map>
#include <functional>
#include <optional>

namespace XOS::UI {

class DataModel;
class DragDrop;
class Element;

/** Per-layout application objects, shared by C++ and XML. No process-wide registry. */
class Bindings final {
public:

    bool AddModel(std::string name, std::shared_ptr<DataModel> model);
    /** Presentation is local to a binding scope. The underlying Command stays live. */
    struct Action {
        std::string name_;
        std::shared_ptr<Command> command_;
        std::optional<Shortcut> shortcut_;
        std::string icon_;
    };
    struct Menu {
        std::string name_, title_;
        std::vector<std::shared_ptr<const Action>> items_; // null denotes a divider
    };
    [[nodiscard]] std::shared_ptr<const Action> FindAction(std::string_view name) const;
    [[nodiscard]] std::shared_ptr<const Menu> FindMenu(std::string_view name) const;
    /** Register an ordered list of existing command keys. Example: "undo|redo|-|paste". */
    bool AddMenu(std::string name, std::string title, std::string_view commands);
    /** Add live command groups to the AppKit main menu until the returned handle is reset. */
    [[nodiscard]] Observation InstallApplicationMenu(std::string_view names) const;

    /** Register reusable list or grid item views for one layout, with a binder run on reuse. */
    using CreateItem = std::function<std::shared_ptr<Element>()>;
    using BindItem = std::function<void(Element&, std::size_t)>;
    bool AddItemTemplate(std::string name, CreateItem create, BindItem bind);
    bool BindItems(Element& target, std::string_view model, std::string_view itemTemplate) const;
    bool AddCommand(
        std::string              name,
        std::shared_ptr<Command> command,
        std::optional<Shortcut>  key = {}, std::string_view icon = {});
    bool AddDragGroup(std::string name, std::shared_ptr<DragDrop> drag);
    [[nodiscard]] std::shared_ptr<DataModel> FindModel(std::string_view name) const;
    [[nodiscard]] std::shared_ptr<Command>   FindCommand(std::string_view name) const;
    bool                                     HandleKey(const KeyEvent& key) const;
    bool Bind(Element& target, std::string_view attribute, std::string_view name) const;

private:

    struct ItemTemplate { CreateItem create_; BindItem bind_; };
    std::map<std::string, ItemTemplate, std::less<>> item_templates_;
    std::map<std::string, std::shared_ptr<DataModel>, std::less<>> models_;
    std::map<std::string, std::shared_ptr<const Action>, std::less<>> commands_;
    std::map<std::string, std::shared_ptr<const Menu>, std::less<>> menus_;
    std::map<std::string, std::shared_ptr<DragDrop>, std::less<>>  drag_groups_;
    std::vector<std::pair<Shortcut, std::shared_ptr<Command>>>     shortcuts_;
};

}
