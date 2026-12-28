#pragma once

#include "backend/text-input-event.h"
#include "view/base/element-group.h"
#include "view/model/bindings.h"

namespace XOS::UI {

/** Shared geometry and keyboard traversal for a window's command surfaces. */
class CommandBar : public ElementGroup {
public:
    ~CommandBar() override;
    bool SetAttribute(std::string_view name, std::string_view value) override;
    [[nodiscard]] std::size_t GetVisibleCount() const noexcept;
    [[nodiscard]] std::size_t GetOverflowCount() const noexcept;
    [[nodiscard]] std::shared_ptr<Element> FindItem(std::string_view name) const;
    [[nodiscard]] std::shared_ptr<Element> GetOverflowButton() const;
    bool OpenOverflow();
    void CloseMenu();
    void SetOnCommand(std::function<void(std::string_view)> handler);

protected:
    explicit CommandBar(bool menus);
    bool SetItems(const Bindings& scope, std::string_view names, std::string* error);
    bool OpenGroup(std::string_view name);
    bool SetShowLabels(bool show);
    bool SetRaised(bool raised);

private:
    class Item;
    struct Slot;
    std::vector<Slot> slots_;
    std::shared_ptr<Item> more_;
    std::shared_ptr<std::function<void(std::string_view)>> invoked_;
    std::size_t visible_end_ = 0;
    std::size_t generation_ = 0;
    SkColor ink_ = 0xff25272c, face_ = 0xfff7f7f9, line_ = 0xffd2d4d9;
    SkColor accent_ = 0xff2468e5, selected_ = 0xffdceaff;
    bool menus_ = false, show_labels_ = true, raised_ = true;
    float item_height_ = 28, spacing_ = 5;

    void OnLayout() override;
    void ApplyStyle();
    void DidInvoke(std::string_view name);
    bool Move(Item& from, TextCommand command);
    bool Open(std::size_t index, bool keyboard, bool last = false);
    bool Adjacent(std::size_t current, bool forward);
};

#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR)
class ToolBar final : public CommandBar {
public:
    ToolBar() : CommandBar(false) {}
    bool SetCommands(const Bindings& scope, std::string_view names, std::string* error = nullptr) {
        return SetItems(scope, names, error);
    }
    using CommandBar::SetShowLabels;
    using CommandBar::SetRaised;
};
#endif

#if !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
class MenuBar final : public CommandBar {
public:
    MenuBar() : CommandBar(true) {}
    bool SetMenus(const Bindings& scope, std::string_view names, std::string* error = nullptr) {
        return SetItems(scope, names, error);
    }
    bool OpenMenu(std::string_view name) { return OpenGroup(name); }
};
#endif

}
