/**
 * @file command-bar.h
 * @brief Lay out bound command groups and move inaccessible commands into an overflow menu.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_COMMAND_BAR_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_COMMAND_BAR_H

#include "../../../backend/text-input-event.h"
#include "../../base/element-group.h"
#include "../../model/bindings.h"

namespace XOS::UI {

/**
 * @brief Shared geometry and keyboard traversal for a window's command surfaces.
 */
class CommandBar : public ElementGroup {
public:

    /**
     * @brief Release the resources retained by the command bar instance.
     */
    ~CommandBar() override;

    /**
     * @brief Apply a declarative property or delegate an inherited attribute to the base view.
     * @param name Attribute name from the layout declaration.
     * @param value New property value.
     * @return True if the property was recognized and accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Read the visible count.
     * @return The current visible count.
     */
    [[nodiscard]] std::size_t GetVisibleCount() const noexcept;

    /**
     * @brief Read the overflow count.
     * @return The current overflow count.
     */
    [[nodiscard]] std::size_t GetOverflowCount() const noexcept;

    /**
     * @brief Locate the command view for a registered action.
     * @param name Name used for lookup.
     * @return Shared element, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<Element> FindItem(std::string_view name) const;

    /**
     * @brief Access the control exposing commands that do not fit in the bar.
     * @return Shared element, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<Element> GetOverflowButton() const;

    /**
     * @brief Present commands excluded from the visible range.
     * @return True if the operation succeeds.
     */
    bool OpenOverflow();

    /**
     * @brief Dismiss the current menu and release navigation state.
     */
    void CloseMenu();

    /**
     * @brief Install the callback notified after command dispatch.
     * @param handler Callback to register for the requested operation.
     */
    void SetOnCommand(std::function<void(std::string_view)> handler);

protected:

    /**
     * @brief Initialize the command bar with the supplied menus.
     * @param menus Menus.
     */
    explicit CommandBar(bool menus);

    /**
     * @brief Replace the ordered entries and refresh the corresponding controls.
     * @param scope Scope for items.
     * @param names Registered names in display order.
     * @param error Receives diagnostic text on failure.
     * @return True if the change to items was accepted.
     */
    bool SetItems(const Bindings& scope, std::string_view names, std::string* error);

    /**
     * @brief Show the menu associated with a command group.
     * @param name Name used for lookup.
     * @return True if the operation succeeds.
     */
    bool OpenGroup(std::string_view name);

    /**
     * @brief Choose whether action titles accompany command icons.
     * @param show Show for show labels.
     * @return True if the change to show labels was accepted.
     */
    bool SetShowLabels(bool show);

    /**
     * @brief Choose whether commands use relief shading.
     * @param raised Raised for raised.
     * @return True if the change to raised was accepted.
     */
    bool SetRaised(bool raised);

private:

    class Item;
    struct Slot;

    /**
     * @brief Registered commands and the views representing them.
     */
    std::vector<Slot> slots_;

    /**
     * @brief Button used to open commands outside the available width.
     */
    std::shared_ptr<Item> more_;

    /**
     * @brief Shared invoked retained while the command bar needs it.
     */
    std::shared_ptr<std::function<void(std::string_view)>> invoked_;

    /**
     * @brief Index where the overflow group begins.
     */
    std::size_t visible_end_ = 0;

    /**
     * @brief Version used to distinguish the latest update from stale work.
     */
    std::size_t generation_ = 0;

    /**
     * @brief Foreground color used for text and vector marks.
     */
    SkColor ink_ = 0xff25272c;

    /**
     * @brief Normal fill behind each command.
     */
    SkColor face_ = 0xfff7f7f9;

    /**
     * @brief Separator color for adjacent groups.
     */
    SkColor line_ = 0xffd2d4d9;

    /**
     * @brief Accent color for active and selected controls.
     */
    SkColor accent_ = 0xff2468e5;

    /**
     * @brief Background fill behind the selected command.
     */
    SkColor selected_ = 0xffdceaff;

    /**
     * @brief Whether the bar presents menu groups instead of individual commands.
     */
    bool menus_ = false;

    /**
     * @brief Whether to display text alongside each tool icon.
     */
    bool show_labels_ = true;

    /**
     * @brief Whether to shade the surface edges for depth.
     */
    bool raised_ = true;

    /**
     * @brief Logical height assigned to each command target.
     */
    float item_height_ = 28;

    /**
     * @brief Logical gap between adjacent command targets.
     */
    float spacing_ = 5;

    /**
     * @brief Reconcile dependent geometry with the latest layout bounds.
     */
    void OnLayout() override;

    /**
     * @brief Refresh child visuals after a command bar appearance change.
     */
    void ApplyStyle();

    /**
     * @brief Update the command bar after invoking an action.
     * @param name Name used for lookup.
     */
    void DidInvoke(std::string_view name);

    /**
     * @brief Move keyboard focus between command items.
     * @param from From.
     * @param command Command associated with this action.
     * @return True if the operation succeeds.
     */
    bool Move(Item& from, TextCommand command);

    /**
     * @brief Open the requested menu with the current input mode.
     * @param index Zero-based position in the collection.
     * @param keyboard Whether navigation originated from the keyboard.
     * @param last Last entry in the range.
     * @return True if the operation succeeds.
     */
    bool Open(std::size_t index, bool keyboard, bool last = false);

    /**
     * @brief Find the next selectable command in the requested direction.
     * @param current Current item identity, if available.
     * @param forward True to search toward increasing indices.
     * @return True if the operation succeeds.
     */
    bool Adjacent(std::size_t current, bool forward);
};

}

#include "tool-bar.h"
#include "menu-bar.h"

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_COMMAND_BAR_H
