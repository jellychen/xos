/**
 * @file command-bar.cc
 * @brief Lay out bound command groups and move inaccessible commands into an overflow menu.
 */

#include "command-bar.h"

#include "button.h"
#include "../../attr/attributes.h"
#include "../../base/element-host.h"
#include "../../model/command-list.h"
#include "../../x/menu-window.h"
#include "../../x/popup.h"
#include "../../../intl/localization-manager.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {
constexpr float kDivider      = 9;
constexpr float kMoreWidth    = 30;
constexpr float kCaptionInset = 9;

/**
 * @brief Construct the row that presents a group of commands.
 * @param action Action to perform.
 * @return Row containing the configured command items.
 */
MenuItem MakeRow(const std::shared_ptr<const Bindings::Action>& action) {
    if (!action) {
        return {};
    }
    auto item          = MenuItem::FromCommand(action->command_);
    item.command_name_ = action->name_;
    if (action->shortcut_) {
        item.shortcut_ = action->shortcut_->Label();
    }
    item.glyph_ = action->icon_;
    return item;
}
}

/**
 * @brief Command bar button that presents its bound action and forwards activation.
 */
class CommandBar::Item final : public Button {
public:

    /**
     * @brief Initialize the item.
     * @param index Zero-based position in the collection.
     * @param action Action to perform.
     * @param heading Heading.
     */
    Item(std::size_t index, std::shared_ptr<const Bindings::Action> action, bool heading)
        : index_(index), action_(std::move(action)), heading_(heading) {
        SetFontSize(13);
        SetCornerRadius(6);
        SetAttribute("icon-gap", "5");
        SetAttribute("focus-ring-color", "#387aff");
        SetTextEllipsis(true);
        SetDesktopTransition();
        EditLayout([](YGNodeRef node) {
            YGNodeStyleSetFlexShrink(node, 0);
            YGNodeStyleSetMinHeight(node, 0);
            YGNodeStyleSetPadding(node, YGEdgeVertical, 0);
            YGNodeStyleSetPadding(node, YGEdgeHorizontal, kCaptionInset);
        });
        if (action_ && !action_->icon_.empty()) {
            SetAttribute("icon", action_->icon_);
        }
    }

    /**
     * @brief Connect command state changes to this item.
     * @param title User-visible title.
     */
    void Bind(std::string_view title) {
        if (action_) {
            SetCommand(action_->command_);
        } else if (heading_) {
            SetText(title);
        } else {
            SetAttribute("icon", "more");
            SetAttribute("accessibility-label", title);
            SetTooltip(title);
            EditLayout([](YGNodeRef node) { YGNodeStyleSetPadding(node, YGEdgeHorizontal, 0); });
        }
        SetOnClick([weak = weak_from_this()] {
            auto view = weak.lock();
            if (!view) {
                return;
            }
            auto& self = static_cast<Item&>(*view);
            if (auto* bar = self.Owner()) {
                if (self.action_) {
                    bar->DidInvoke(self.action_->name_);
                } else {
                    bar->Open(self.index_, false);
                }
            }
        });
    }

    /**
     * @brief Apply the command bar appearance to the item.
     * @param bar Bar.
     */
    void Style(const CommandBar& bar) {
        const bool raised = action_ && bar.raised_;
        SetTextColor(bar.ink_);
        SetButtonColor(bar.face_);

        /*
         * Caption and glyph share one disabled ink. Dimming the entire item as well
         * would compound the alpha of the icon and of borderless labels.
         */
        SetDisabledInk(SkColorSetA(bar.ink_, SkColorGetA(bar.ink_) * 55 / 100));
        SetBorderless(!raised);
        SetAttribute("raised", raised ? "true" : "false");
        SetPhysicalBorder(raised ? 1 : 0, bar.line_);
        SetStateStyle(
            ElementState::HOVER,
            {.border_color_ = SkColorSetA(bar.ink_, SkColorGetA(bar.ink_) / 3)});
        SetStateStyle(ElementState::PRESSED, {.border_color_ = bar.accent_});
        SetStateStyle(
            ElementState::CHECKED, {.background_ = bar.selected_, .border_color_ = bar.accent_});
        const bool iconsOnly =
            !bar.show_labels_ && action_ && !action_->icon_.empty() && action_->icon_ != "none";
        if (std::exchange(icons_only_, iconsOnly) != iconsOnly) {
            UpdateCommandTitle(*action_->command_);
        }
        if (std::exchange(height_, bar.item_height_) != bar.item_height_) {
            EditLayout([this](YGNodeRef node) { YGNodeStyleSetHeight(node, height_); });
        }
        selected_ = bar.selected_;
    }

    /**
     * @brief Measure the command item including its icon and padding.
     * @return Horizontal space required by the item.
     */
    float Width() const {
        if (!action_ && !heading_) {
            return kMoreWidth;
        }
        if (icons_only_) {
            return std::max(height_, kMoreWidth);
        }
        return std::max(kMoreWidth, std::ceil(MeasureContent().width()) + 2 * kCaptionInset);
    }

    /**
     * @brief Update item dimensions for the available toolbar space.
     * @param width Horizontal extent in the target coordinate space.
     */
    void Resize(float width) {
        if (std::exchange(width_, width) == width) {
            return;
        }
        EditLayout([width](YGNodeRef node) { YGNodeStyleSetWidth(node, width); });
    }

    /**
     * @brief Zero-based position in the parent collection.
     */
    std::size_t index_;

private:

    /**
     * @brief Action associated with user activation.
     */
    std::shared_ptr<const Bindings::Action> action_;

    /**
     * @brief Whether this item opens a menu group.
     */
    bool heading_;

    /**
     * @brief Whether the title is hidden in the tool strip.
     */
    bool icons_only_ = false;

    /**
     * @brief Vertical extent used for layout and drawing.
     */
    float height_ = 0;

    /**
     * @brief Horizontal extent used for layout and drawing.
     */
    float width_ = -1;

    /**
     * @brief Background fill behind the selected command.
     */
    SkColor selected_ = 0;

    /**
     * @brief Display title presented to the user.
     */
    std::string title_;

    /**
     * @brief Resolve the command bar associated with this item.
     * @return Owning command bar when it is still attached.
     */
    CommandBar* Owner() const {
        return dynamic_cast<CommandBar*>(GetParent());
    }

    /**
     * @brief Refresh the displayed title from the bound command.
     * @param command Command associated with this action.
     */
    void UpdateCommandTitle(const Command& command) override {
        auto title = command.GetTitle();
        if (title.empty()) {
            title = action_->name_;
        }
        SetText(icons_only_ ? std::string_view{} : title);
        if (title_ == title) {
            return;
        }
        title_ = title;
        SetAttribute("accessibility-label", title);
        if (action_->shortcut_) {
            SetTooltip(title_ + "   " + action_->shortcut_->Label());
        } else {
            SetTooltip(title);
        }
    }

    /**
     * @brief Paint the visible content in local coordinates using the current interaction state.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        if (IsBorderless() && (GetStates().Has(ElementState::CHECKED) || Popup::IsOpen(*this))) {
            SkPaint fill;
            fill.setAntiAlias(true);
            fill.setColor(selected_);
            canvas.drawRoundRect(bounds, 6, 6, fill);
        }
        Button::OnDraw(canvas, bounds);
    }

    /**
     * @brief Route text editing commands from the native input system.
     * @param event Input or control event being dispatched.
     * @return True if the input was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override {
        if (event.type_ == TextInputEvent::Type::COMMAND) {
            if (auto* bar = Owner()) {
                if (bar->Move(*this, event.command_)) {
                    return true;
                }
                if (!action_ &&
                    (event.command_ == TextCommand::DOWN || event.command_ == TextCommand::UP ||
                     event.command_ == TextCommand::ACTIVATE ||
                     event.command_ == TextCommand::ENTER)) {
                    return bar->Open(index_, true, event.command_ == TextCommand::UP);
                }
            }
        }
        return Button::OnTextInput(event);
    }

    /**
     * @brief Handle a pointer sample in local view coordinates.
     * @param event Input or control event being dispatched.
     * @return True if the control handled the pointer event.
     */
    bool OnPointer(const PointerEvent& event) override {
        if (heading_ && event.type_ == PointerEvent::Type::MOVE && !Popup::IsOpen(*this)) {
            auto* bar = Owner();
            if (bar && std::ranges::any_of(bar->GetChildren(), [](const auto& child) {
                    return Popup::IsOpen(*child);
                })) {
                return bar->Open(index_, false);
            }
        }
        return Button::OnPointer(event);
    }
};

/**
 * @brief Command bar item and the state used to route activation.
 */
struct CommandBar::Slot {
    /**
     * @brief Action associated with user activation.
     */
    std::shared_ptr<const Bindings::Action> action_;

    /**
     * @brief Shared menu retained while the command bar needs it.
     */
    std::shared_ptr<const Bindings::Menu> menu_;

    /**
     * @brief Shared view retained while the command bar needs it.
     */
    std::shared_ptr<Element> view_;

    /**
     * @brief Access the button used to render the slot.
     * @return Shared item, or null if unavailable.
     */
    std::shared_ptr<Item> ButtonView() const {
        return menu_ || action_ ? std::static_pointer_cast<Item>(view_) : nullptr;
    }

    /**
     * @brief Read the registered command or menu name for this slot.
     * @return A borrowed view of the name.
     */
    std::string_view Name() const {
        if (menu_) {
            return menu_->name_;
        }
        return action_ ? std::string_view(action_->name_) : std::string_view{};
    }
};

/**
 * @brief Initialize the command bar with the supplied menus.
 * @param menus Menus.
 */
CommandBar::CommandBar(bool menus) : menus_(menus) {
    spacing_ = menus ? 2 : 5;
    SetAttribute("flex-direction", "row");
    SetAttribute("align-items", "center");
    SetAttribute("height", menus ? "32" : "38");
    SetAttribute("gap", menus ? "2" : "5");
    SetClipToOutline(true);
}

/**
 * @brief Release the resources retained by the command bar instance.
 */
CommandBar::~CommandBar() = default;

/**
 * @brief Choose whether action titles accompany command icons.
 * @param show Show for show labels.
 * @return True if the change to show labels was accepted.
 */
bool CommandBar::SetShowLabels(bool show) {
    if (std::exchange(show_labels_, show) != show) {
        ApplyStyle();
    }
    return true;
}

/**
 * @brief Choose whether commands use relief shading.
 * @param raised Raised for raised.
 * @return True if the change to raised was accepted.
 */
bool CommandBar::SetRaised(bool raised) {
    if (std::exchange(raised_, raised) != raised) {
        ApplyStyle();
    }
    return true;
}

/**
 * @brief Apply a declarative property or delegate an inherited attribute to the base view.
 * @param name Attribute name from the layout declaration.
 * @param value New property value.
 * @return True if the property was recognized and accepted.
 */
bool CommandBar::SetAttribute(std::string_view name, std::string_view value) {
    if (!menus_ && (name == "show-labels" || name == "raised")) {
        const auto flag = Detail::ParseBoolean(value);
        return flag && (name == "raised" ? SetRaised(*flag) : SetShowLabels(*flag));
    }
    if (name == "item-height" || name == "gap") {
        const auto n = Detail::ParseNumber(value);
        if (!n || !(*n >= (name == "gap" ? 0 : 20) && *n <= 128)) {
            return false;
        }
        auto& dest = name == "gap" ? spacing_ : item_height_;
        if (name == "gap" && !ElementGroup::SetAttribute(name, value)) {
            return false;
        }
        if (std::exchange(dest, *n) != *n) {
            ApplyStyle();
        }
        return true;
    }
    if (name == "button-color" || name == "text-color" || name == "accent-color" ||
        name == "selected-color" || name == "line-color") {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        auto& dest = name == "button-color"     ? face_
                     : name == "text-color"     ? ink_
                     : name == "accent-color"   ? accent_
                     : name == "selected-color" ? selected_
                                                : line_;
        if (std::exchange(dest, *color) != *color) {
            ApplyStyle();
        }
        return true;
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Refresh child visuals after a command bar appearance change.
 */
void CommandBar::ApplyStyle() {
    for (const auto& slot : slots_) {
        if (const auto item = slot.ButtonView()) {
            item->Style(*this);
        } else {
            slot.view_->SetBackground(line_);
        }
    }
    if (more_) {
        more_->Style(*this);
    }
    Invalidate();
}

/**
 * @brief Replace the ordered entries and refresh the corresponding controls.
 * @param scope Scope for items.
 * @param names Registered names in display order.
 * @param error Receives diagnostic text on failure.
 * @return True if the change to items was accepted.
 */
bool CommandBar::SetItems(const Bindings& scope, std::string_view names, std::string* error) {
    if (error) {
        error->clear();
    }
    std::size_t visit = 0;
    bool        same  = true;

    /*
     * Validate first. A rejected update must leave the current popup and keyboard focus alone.
     */
    if (!Detail::VisitCommandList(
            names,
            !menus_,
            [&](std::string_view key) {
                const auto group  = menus_ ? scope.FindMenu(key) : nullptr;
                const auto action = menus_ || key == "-" ? nullptr : scope.FindAction(key);
                if (!group && !action && key != "-") {
                    return false;
                }
                same = same && visit < slots_.size() && slots_[visit].menu_ == group &&
                       slots_[visit].action_ == action;
                ++visit;
                return true;
            },
            error)) {
        return false;
    }
    if (same && visit == slots_.size()) {
        return true;
    }

    std::vector<Slot> next;
    next.reserve(visit);
    Detail::VisitCommandList(names, !menus_, [&](std::string_view key) {
        Slot entry;
        if (key == "-") {
            auto divider = std::make_shared<Element>();
            divider->EditLayout([](YGNodeRef node) {
                YGNodeStyleSetWidth(node, 1);
                YGNodeStyleSetHeight(node, 16);
                YGNodeStyleSetMargin(node, YGEdgeHorizontal, (kDivider - 1) / 2);
                YGNodeStyleSetFlexShrink(node, 0);
            });
            entry.view_ = divider;
        } else {
            if (menus_) {
                entry.menu_ = scope.FindMenu(key);
            } else {
                entry.action_ = scope.FindAction(key);
            }
            auto button = std::make_shared<Item>(next.size(), entry.action_, menus_);
            button->Bind(menus_ ? std::string_view(entry.menu_->title_) : std::string_view{});
            entry.view_ = button;
        }
        next.push_back(std::move(entry));
        return true;
    });
    const auto generation = ++generation_;
    CloseMenu();
    if (generation_ != generation) {
        return false;
    }
    while (!GetChildren().empty()) {
        static_cast<void>(RemoveChild(*GetChildren().back()));
        if (generation_ != generation) {
            return false;
        }
    }
    slots_       = std::move(next);
    visible_end_ = slots_.size();
    for (const auto& slot : slots_) {
        AddChild(slot.view_);
    }
    more_         = std::make_shared<Item>(slots_.size(), nullptr, false);
    const bool zh = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
    more_->Bind(zh ? "更多操作" : "More actions");
    more_->SetVisible(false);
    AddChild(more_);
    ApplyStyle();
    return true;
}

/**
 * @brief Reconcile dependent geometry with the latest layout bounds.
 */
void CommandBar::OnLayout() {
    if (!more_) {
        return;
    }
    const float available  = std::max(0.f, GetLayoutContentBounds().width());
    const auto  generation = generation_;

    /*
     * Reserve the overflow button only when the complete bar does not fit.
     * Use unrounded logical widths for the decision to avoid bouncing at fractional DPI.
     */
    float       used = 0;
    std::size_t fit  = 0;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        const auto button = slots_[i].ButtonView();
        const auto width  = button ? button->Width() : kDivider;
        if (button) {
            button->Resize(width);
        }
        used += width + (i ? spacing_ : 0);
        if (button && used + spacing_ + kMoreWidth <= available) {
            fit = i + 1;
        }
    }
    const auto end = used <= available ? slots_.size() : fit;
    more_->Resize(std::min(available, kMoreWidth));
    if (end == visible_end_) {
        return;
    }
    const auto host     = GetElementHost();
    const auto focused  = host ? host->GetFocusedElement() : nullptr;
    const bool overflow = end < slots_.size();
    const auto previous = std::exchange(visible_end_, end);
    const auto more     = more_;
    if (Popup::IsOpen(*more)) {
        MenuWindow::Close(*more);
    }
    if (generation_ != generation) {
        return;
    }
    bool displaced = false;
    for (auto i = std::min(end, previous); i < std::max(end, previous); ++i) {
        const auto item = slots_[i].view_;
        if (i >= end) {
            displaced |= item == focused;
            if (Popup::IsOpen(*item)) {
                MenuWindow::Close(*item);
            }
            if (generation_ != generation) {
                return;
            }
        }
        item->SetVisible(i < end);
        if (generation_ != generation) {
            return;
        }
    }
    more->SetVisible(overflow);
    if (generation_ != generation) {
        return;
    }
    InvalidateAccessibilityTree();
    if (displaced && overflow) {
        more->RequestFocus();
    } else if (focused == more && !overflow) {
        for (auto i = previous; i < end; ++i) {
            if (const auto b = slots_[i].ButtonView(); b && b->IsEnabled()) {
                b->RequestFocus();
                break;
            }
        }
    }
}

/**
 * @brief Read the visible count.
 * @return The current visible count.
 */
std::size_t CommandBar::GetVisibleCount() const noexcept {
    return std::count_if(slots_.begin(), slots_.begin() + visible_end_, [](const Slot& slot) {
        return slot.action_ || slot.menu_;
    });
}

/**
 * @brief Read the overflow count.
 * @return The current overflow count.
 */
std::size_t CommandBar::GetOverflowCount() const noexcept {
    return std::count_if(slots_.begin() + visible_end_, slots_.end(), [](const Slot& slot) {
        return slot.action_ || slot.menu_;
    });
}

/**
 * @brief Locate the command view for a registered action.
 * @param name Name used for lookup.
 * @return Shared element, or null if unavailable.
 */
std::shared_ptr<Element> CommandBar::FindItem(std::string_view name) const {
    if (!name.empty()) {
        for (const auto& slot : slots_) {
            if (slot.Name() == name) {
                return slot.view_;
            }
        }
    }
    return {};
}

/**
 * @brief Access the control exposing commands that do not fit in the bar.
 * @return Shared element, or null if unavailable.
 */
std::shared_ptr<Element> CommandBar::GetOverflowButton() const {
    return more_;
}

/**
 * @brief Install the callback notified after command dispatch.
 * @param handler Callback to register for the requested operation.
 */
void CommandBar::SetOnCommand(std::function<void(std::string_view)> handler) {
    invoked_ = handler ? std::make_shared<decltype(handler)>(std::move(handler)) : nullptr;
}

/**
 * @brief Update the command bar after invoking an action.
 * @param name Name used for lookup.
 */
void CommandBar::DidInvoke(std::string_view name) {
    const auto keep    = weak_from_this().lock();
    const auto handler = invoked_;
    if (HasEventSubscriber("command")) {
        EmitEvent("command", std::string(name));
    }
    if (handler) {
        (*handler)(name);
    }
}

/**
 * @brief Move keyboard focus between command items.
 * @param from From.
 * @param command Command associated with this action.
 * @return True if the operation succeeds.
 */
bool CommandBar::Move(Item& from, TextCommand command) {
    if (command != TextCommand::LEFT && command != TextCommand::RIGHT &&
        command != TextCommand::HOME && command != TextCommand::END) {
        return false;
    }
    const bool rtl     = GetWritingDirection() == YGDirectionRTL;
    const bool forward = command == TextCommand::HOME ||
                         (rtl ? command == TextCommand::LEFT : command == TextCommand::RIGHT);
    const auto n = visible_end_ + (visible_end_ < slots_.size());
    if (!n) {
        return false;
    }
    auto at = command == TextCommand::HOME  ? n - 1
              : command == TextCommand::END ? 0
                                            : std::min(from.index_, visible_end_);
    for (std::size_t i = 0; i < n; ++i) {
        at        = (at + (forward ? 1 : n - 1)) % n;
        auto next = at == visible_end_ ? more_ : slots_[at].ButtonView();
        if (next && next->IsEnabled()) {
            return next->RequestFocus();
        }
    }
    return false;
}

/**
 * @brief Find the next selectable command in the requested direction.
 * @param current Current item identity, if available.
 * @param forward True to search toward increasing indices.
 * @return True if the operation succeeds.
 */
bool CommandBar::Adjacent(std::size_t current, bool forward) {
    if (!menus_ || slots_.empty()) {
        return false;
    }
    const auto n = slots_.size();
    if (current == n) {
        return Open(forward ? visible_end_ : n - 1, true);
    }
    return Open((current + (forward ? 1 : n - 1)) % n, true);
}

/**
 * @brief Show the menu associated with a command group.
 * @param name Name used for lookup.
 * @return True if the operation succeeds.
 */
bool CommandBar::OpenGroup(std::string_view name) {
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].Name() == name) {
            return Open(i, true);
        }
    }
    return false;
}

/**
 * @brief Present commands excluded from the visible range.
 * @return True if the operation succeeds.
 */
bool CommandBar::OpenOverflow() {
    return Open(slots_.size(), true);
}

/**
 * @brief Dismiss the current menu and release navigation state.
 */
void CommandBar::CloseMenu() {
    for (const auto& item : GetChildren()) {
        if (Popup::IsOpen(*item)) {
            MenuWindow::Close(*item);
            return;
        }
    }
}

/**
 * @brief Open the requested menu with the current input mode.
 * @param at At.
 * @param keyboard Whether navigation originated from the keyboard.
 * @param last Last entry in the range.
 * @return True if the operation succeeds.
 */
bool CommandBar::Open(std::size_t at, bool keyboard, bool last) {
    const auto size = slots_.size();
    if (!IsEnabled() || !more_ || at > size || (at == size && visible_end_ == size) ||
        (at < size && !menus_)) {
        return false;
    }
    const auto anchor = at >= visible_end_ ? more_ : slots_[at].ButtonView();
    if (!anchor || !anchor->IsVisible() || !anchor->IsEnabled()) {
        return false;
    }
    if (!keyboard && Popup::IsOpen(*anchor)) {
        MenuWindow::Close(*anchor);
        return true;
    }
    const auto weak  = std::weak_ptr(std::static_pointer_cast<CommandBar>(weak_from_this().lock()));
    const auto token = generation_;
    std::vector<MenuItem> rows;
    if (at < size) {
        const auto& actions = slots_[at].menu_->items_;
        rows.reserve(actions.size());
        for (const auto& item : actions) {
            rows.push_back(MakeRow(item));
        }
    } else {
        rows.reserve(size - visible_end_);
        for (std::size_t i = visible_end_; i < size; ++i) {
            const auto& entry = slots_[i];
            if (entry.menu_) {
                MenuItem row;
                row.text_      = entry.menu_->title_;
                row.on_select_ = [weak, token, i] {
                    if (const auto bar = weak.lock(); bar && bar->generation_ == token) {
                        bar->Open(i, true);
                    }
                };
                rows.push_back(std::move(row));
            } else if (entry.action_ || !rows.empty()) {
                rows.push_back(MakeRow(entry.action_));
            }
        }
    }
    MenuWindow::Navigation navigation;
    navigation.select_first_ = keyboard && !last;
    navigation.select_last_  = keyboard && last;
    if (menus_) {
        navigation.adjacent_ = [weak, at, token](bool forward) {
            const auto bar = weak.lock();
            return bar && bar->generation_ == token && bar->Adjacent(at, forward);
        };
    }
    navigation.invoked_ = [weak, token](std::string_view key) {
        if (const auto bar = weak.lock(); bar && bar->generation_ == token) {
            bar->DidInvoke(key);
        }
    };
    auto appearance  = GetWindowAppearance();
    appearance.dark_ = SkColorGetR(ink_) + SkColorGetG(ink_) + SkColorGetB(ink_) > 430;
    auto style       = MenuStyle::FromAppearance(appearance);
    style.gap_       = 3;
    style.width_     = 244;
    style.accent_    = accent_;
    if (keyboard) {
        anchor->RequestFocus();
    }
    if (generation_ != token || anchor->GetParent() != this) {
        return false;
    }
    return MenuWindow::Open(*anchor, std::move(rows), {}, style, std::move(navigation));
}

}
