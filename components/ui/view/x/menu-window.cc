/**
 * @file menu-window.cc
 * @brief Builds Skia menu content and places child menus beside hovered rows.
 */

#include "menu-window.h"
#include "menu-branch.h"

#include "../model/command.h"

#include "popup.h"
#include "../base/anchored-popup-state.h"
#include "../base/element-host.h"
#include "../controller/container/scroll-view.h"
#include "../../backend/application.h"
#include "../../renderer/control-glyph.h"
#include "../../backend/text-input-event.h"
#include "../base/element-group.h"
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
#include "../controller/basic/image.h"
#endif
#include "../controller/basic/label.h"
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
#include "../controller/basic/svg.h"
#endif

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Build a menu item that forwards activation to its source command.
 * @param command Command associated with this action.
 * @return Menu item associated with the command.
 */
MenuItem MenuItem::FromCommand(std::shared_ptr<Command> command) {
    MenuItem item;
    item.command_ = std::move(command);
    if (!item.command_) {
        return item;
    }
    item.text_      = item.command_->GetTitle();
    item.enabled_   = item.command_->IsEnabled();
    item.checked_   = item.command_->IsChecked();
    item.on_select_ = [action = item.command_] { action->Invoke(); };
    return item;
}

namespace {

using Detail::MenuBranch;

/**
 * @brief Declarative property names.
 */
constexpr char kFlexDirectionAttribute[]      = "flex-direction";
constexpr char kAlignItemsAttribute[]         = "align-items";
constexpr char kFlexShrinkAttribute[]         = "flex-shrink";
constexpr char kHeightAttribute[]             = "height";
constexpr char kPaddingHorizontalAttribute[]  = "padding-horizontal";
constexpr char kPaddingEndAttribute[]         = "padding-end";
constexpr char kGapAttribute[]                = "gap";
constexpr char kCornerRadiusAttribute[]       = "corner-radius";
constexpr char kAccessibilityLabelAttribute[] = "accessibility-label";
constexpr char kFlexGrowAttribute[]           = "flex-grow";
constexpr char kMinWidthAttribute[]           = "min-width";
constexpr char kPaddingAttribute[]            = "padding";
constexpr char kMinHeightAttribute[]          = "min-height";
constexpr char kScrollbarAttribute[]          = "scrollbar";
constexpr char kMarginVerticalAttribute[]     = "margin-vertical";
constexpr char kMarginHorizontalAttribute[]   = "margin-horizontal";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kRow[]    = "row";
constexpr char kCenter[] = "center";
constexpr char kHidden[] = "false";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultFlexShrink[]        = "0";
constexpr char kDefaultPaddingHorizontal[] = "8";
constexpr char kDefaultPaddingEnd[]        = "28";
constexpr char kDefaultCornerRadius[]      = "6";
constexpr char kDefaultFlexGrow[]          = "1";
constexpr char kDefaultPadding[]           = "5";
constexpr char kDefaultMarginVertical[]    = "4";
constexpr char kDefaultMarginHorizontal[]  = "7";

/**
 * @brief Visual density in logical pixels, shared by the panel and its menu rows.
 */
constexpr float kSeparatorHeight = 9;
constexpr float kPanelPadding    = 5;
constexpr float kIconSize        = 12;

/**
 * @brief Show one branch in an auxiliary window with the correct parent and orientation.
 * @param anchor Hosted element or submenu row that owns the popup.
 * @param branch Shared model and weak popup anchors.
 * @param position Optional root popup origin.
 * @param beside True for a submenu beside the owner row.
 * @return True when the branch was attached.
 */
bool OpenBranch(
    Element&                           anchor,
    const std::shared_ptr<MenuBranch>& branch,
    std::optional<SkPoint>             position,
    bool                               beside);

/**
 * @brief A menu row whose pressed and hovered states operate on one branch.
 */
class MenuRow final : public ElementGroup {
public:

    /**
     * @brief Lay out the row's icon, caption and optional direction indicator.
     * @param branch Shared active menu level.
     * @param item Menu entry borrowed from the retained model.
     */
    MenuRow(std::shared_ptr<MenuBranch> branch, const MenuItem& item)
        : branch_(std::move(branch)), item_(item) {
        SetAttribute(kFlexDirectionAttribute, kRow);
        SetAttribute(kAlignItemsAttribute, kCenter);
        SetAttribute(kFlexShrinkAttribute, kDefaultFlexShrink);
        SetAttribute(kHeightAttribute, std::to_string(branch_->style_.row_height_));
        SetAttribute(kPaddingHorizontalAttribute, kDefaultPaddingHorizontal);
        SetAttribute(
            kPaddingEndAttribute,
            item_.children_.empty() ? kDefaultPaddingHorizontal : kDefaultPaddingEnd);
        SetAttribute(kGapAttribute, kDefaultPaddingHorizontal);
        SetAttribute(kCornerRadiusAttribute, kDefaultCornerRadius);
        SetAttribute(kAccessibilityLabelAttribute, item_.text_);
        SetEnabled(item_.enabled_);
        SetStateStyle(ElementState::NORMAL, {.background_ = SK_ColorTRANSPARENT});

        /*
         * Drive the artwork weights without filling the full hit rectangle.
         */
        SetStateStyle(ElementState::HOVER, {.background_ = SK_ColorTRANSPARENT});
        SetStateStyle(ElementState::PRESSED, {.background_ = SK_ColorTRANSPARENT});
        if (branch_->style_.animate_) {
            SetStateTransition(std::chrono::milliseconds(75), Easing::EaseOut());
        }
        if (branch_->has_leading_mark_) {
            auto icon = std::shared_ptr<Element>{};
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
            if (!item_.svg_icon_.empty() && (!item_.checked_ || item_.command_)) {
                auto svg = std::make_shared<SvgView>();
                if (svg->SetSvg(item_.svg_icon_)) {
                    icon = std::move(svg);
                }
            }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
            if (!icon && item_.icon_ && (!item_.checked_ || item_.command_)) {
                auto image = std::make_shared<ImageView>();
                image->SetImage(item_.icon_);
                icon = std::move(image);
            }
#endif
            if (!icon) {
                icon = std::make_shared<Element>();
            }
            icon->SetSize(SkSize::Make(kIconSize, kIconSize));
            icon->SetAttribute(kFlexShrinkAttribute, kDefaultFlexShrink);
            static_cast<void>(AddChild(std::move(icon)));
        }

        auto caption = std::make_shared<Label>(item_.text_);
        caption->SetAttribute(kFlexGrowAttribute, kDefaultFlexGrow);
        caption->SetAttribute(kMinWidthAttribute, kDefaultFlexShrink);
        caption->SetFontSize(branch_->style_.font_size_);
        caption->SetTextColor(
            item_.enabled_ ? branch_->style_.text_ : branch_->style_.disabled_text_);
        caption->SetTextEllipsis(true);
        caption_ = caption;
        static_cast<void>(AddChild(std::move(caption)));
        if (!item_.shortcut_.empty()) {
            auto hint = std::make_shared<Label>(item_.shortcut_);
            hint->SetFontSize(branch_->style_.font_size_ - 1);
            hint->SetTextColor(branch_->style_.disabled_text_);
            hint->SetAttribute(kFlexShrinkAttribute, kDefaultFlexShrink);
            static_cast<void>(AddChild(std::move(hint)));
        }
    }

    /**
     * @brief Track enabled, checked and title changes on the associated command.
     */
    void ObserveCommand() {
        const auto& command = item_.command_;
        if (!command) {
            return;
        }
        auto refresh = [weak = weak_from_this()] {
            auto view = weak.lock();
            if (!view) {
                return;
            }
            auto&       row      = static_cast<MenuRow&>(*view);
            const auto& command  = row.item_.command_;
            const auto& style    = row.branch_->style_;
            auto        children = row.GetChildren();
            if (children.empty()) {
                return;
            }
            auto caption = row.caption_.lock();
            if (!caption) {
                return;
            }
            caption->SetText(command->GetTitle());
            caption->SetTextColor(command->IsEnabled() ? style.text_ : style.disabled_text_);
            row.SetAttribute(kAccessibilityLabelAttribute, command->GetTitle());
            if (row.branch_->has_leading_mark_) {
                children.front()->SetOpacity(command->IsChecked() ? 0.f : 1.f);
            }
            if (!command->IsEnabled()) {
                if (row.branch_->keyboard_.lock() == view) {
                    row.branch_->keyboard_.reset();
                }
                row.pressed_ = false;
                row.CancelSubmenu();
            }
            row.SetVisualState(ElementState::CHECKED, command->IsChecked());
            row.SetEnabled(command->IsEnabled());
        };
        subscription_ = command->Observe(refresh);
        refresh();
    }

protected:

    /**
     * @brief Draw check and disclosure marks with the same stroke as the option popup.
     * @param canvas Local drawing target.
     * @param bounds Logical row bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const bool rtl         = GetWritingDirection() == YGDirectionRTL;
        const bool ownsSubmenu = !item_.children_.empty() && Popup::IsOpen(*this);
        if (IsEnabled()) {
            Detail::DrawMenuHighlight(
                canvas,
                bounds,
                branch_->style_.hover_,
                pressed_ || ownsSubmenu || branch_->keyboard_.lock().get() == this ? 1.f
                : branch_->keyboard_.expired() ? GetStateWeight(ElementState::HOVER)
                                               : 0.f);
            Detail::DrawMenuHighlight(
                canvas,
                bounds,
                SkColorSetA(branch_->style_.accent_, 44),
                GetStateWeight(ElementState::PRESSED));
        }
        if (item_.command_ ? item_.command_->IsChecked() : item_.checked_) {
            const auto x = rtl ? bounds.right() - 15 : bounds.left() + 15;
            Detail::DrawControlCheck(
                canvas,
                {x, bounds.centerY()},
                IsEnabled() ? branch_->style_.accent_ : branch_->style_.disabled_text_);
        } else if (!item_.glyph_.empty()) {
            const auto x = rtl ? bounds.right() - 15 : bounds.left() + 15;
            if (const auto glyph = Detail::ParseControlGlyph(item_.glyph_)) {
                Detail::DrawControlGlyph(
                    canvas,
                    *glyph,
                    {x, bounds.centerY()},
                    kIconSize,
                    IsEnabled() ? branch_->style_.text_ : branch_->style_.disabled_text_);
            }
        }
        if (!item_.children_.empty()) {
            const auto x = rtl ? bounds.left() + 12 : bounds.right() - 12;
            Detail::DrawControlChevron(
                canvas,
                {x, bounds.centerY()},
                IsEnabled() ? branch_->style_.text_ : branch_->style_.disabled_text_,
                rtl ? 90 : -90);
        }
    }

    /**
     * @brief Honor activation from accessibility and native edit commands.
     * @param event Portable keyboard or press action.
     * @return Whether the action was accepted.
     */
    bool OnTextInput(const TextInputEvent& event) override {
        if (!IsEnabled() || event.type_ != TextInputEvent::Type::COMMAND ||
            (event.command_ != TextCommand::ACTIVATE && event.command_ != TextCommand::ENTER)) {
            return false;
        }
        Activate();
        return true;
    }

    /**
     * @brief Keep selection and submenu opening in the same pointer event contract as other views.
     * @param event Row-local pointer action.
     * @return True while this row owns a press or completed activation.
     */
    bool OnPointer(const PointerEvent& event) override {
        if (event.type_ == PointerEvent::Type::MOVE || event.type_ == PointerEvent::Type::DOWN) {
            if (auto selected = branch_->keyboard_.lock()) {
                branch_->keyboard_.reset();
                selected->Invalidate();
                Invalidate();
            }
        }
        const bool inside = ContainsLocalPoint(SkPoint::Make(event.x_, event.y_));
        switch (event.type_) {
        case PointerEvent::Type::MOVE:
            if (inside && !pressed_) {
                ScheduleSubmenu();
            }
            return pressed_;
        case PointerEvent::Type::DOWN:
            CancelSubmenu();
            pressed_ = true;
            Invalidate();
            return true;
        case PointerEvent::Type::UP:
            if (std::exchange(pressed_, false)) {
                Invalidate();
                if (inside) {
                    Activate();
                }
                return true;
            }
            return false;
        case PointerEvent::Type::CANCEL:
            CancelSubmenu();
            if (std::exchange(pressed_, false)) {
                Invalidate();
                return true;
            }
            return false;
        case PointerEvent::Type::SCROLL:
        case PointerEvent::Type::CONTEXT_MENU: return false;
        }
        return false;
    }

    /**
     * @brief Stop waiting when the pointer crosses this row without committing to it.
     */
    void OnPointerLeave() noexcept override {
        CancelSubmenu();
    }

    /**
     * @brief Expose the menu row as a native pressable control.
     * @return Button role for native accessibility adapters.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibilityRole::BUTTON;
    }

private:

    friend struct MenuPanel;

    /**
     * @brief Weak reference to the caption so the menu window does not extend its lifetime.
     */
    std::weak_ptr<Label> caption_;

    /**
     * @brief Defer branch changes until the pointer settles on this row.
     */
    void ScheduleSubmenu() {
        if (submenu_timer_ != 0) {
            return;
        }
        const auto previous = branch_->submenu_anchor_.lock();
        if ((previous.get() == this && Popup::IsOpen(*this)) ||
            (!previous && item_.children_.empty())) {
            return;
        }
        if (auto* app = GetApplication(); app && branch_->style_.submenu_delay_.count() > 0) {
            submenu_timer_ =
                app->StartTimer(branch_->style_.submenu_delay_, false, [self = weak_from_this()] {
                    if (const auto element = self.lock()) {
                        auto& row          = static_cast<MenuRow&>(*element);
                        row.submenu_timer_ = 0;
                        if (row.branch_->keyboard_.expired() &&
                            row.GetState() == ElementState::HOVER && row.GetApplication()) {
                            row.OpenSubmenu();
                        }
                    }
                });
            if (submenu_timer_ != 0) {
                return;
            }
        }
        OpenSubmenu();
    }

    /**
     * @brief Retire a pending hover action before leaving or activating the row.
     */
    void CancelSubmenu() noexcept {
        if (const auto id = std::exchange(submenu_timer_, 0)) {
            if (auto* app = GetApplication()) {
                app->CancelTimer(id);
            }
        }
    }

    /**
     * @brief Replace the visible child when moving to another menu row.
     */
    void OpenSubmenu() {
        const auto previous = branch_->submenu_anchor_.lock();
        if (previous.get() == this && Popup::IsOpen(*this)) {
            return;
        }
        if (previous) {
            branch_->submenu_anchor_.reset();
            Popup::Close(*previous);
        }
        if (item_.children_.empty()) {
            return;
        }
        auto child                  = std::make_shared<MenuBranch>();
        child->items_               = {branch_->items_, &item_.children_};
        child->root_anchor_         = branch_->root_anchor_;
        child->style_               = branch_->style_;
        child->navigation_.invoked_ = branch_->navigation_.invoked_;
        child->select_first_        = !branch_->keyboard_.expired();
        child->has_leading_mark_    = std::ranges::any_of(*child->items_, [](const auto& item) {
            return item.command_ || item.checked_ || item.icon_ || !item.svg_icon_.empty();
        });
        if (OpenBranch(*this, child, {}, true)) {
            branch_->submenu_anchor_ = weak_from_this();
        }
    }

    /**
     * @brief Open a submenu or close the cascade before invoking a leaf command.
     */
    void Activate() {
        if (!IsEnabled()) {
            return;
        }
        CancelSubmenu();
        if (!item_.children_.empty()) {
            OpenSubmenu();
            return;
        }

        /*
         * Closing a native tool window may release the row before command callbacks run.
         */
        const auto  branch = branch_;
        const auto& item   = item_;
        if (const auto anchor = branch->root_anchor_.lock()) {
            Popup::Close(*anchor);
        }
        if (item.command_) {
            if (item.command_->Invoke() && branch->navigation_.invoked_) {
                branch->navigation_.invoked_(item.command_name_);
            }
        } else if (item.on_select_) {
            item.on_select_();
        }
    }

    /**
     * @brief Model and active popup state retained while this row is alive.
     */
    std::shared_ptr<MenuBranch> branch_;

    /**
     * @brief Entry retained by the branch's immutable menu model.
     */
    const MenuItem& item_;

    /**
     * @brief Keeps the upstream change listener active until teardown.
     */
    Observation subscription_;

    /**
     * @brief Whether the host routed a primary press to this row.
     */
    bool pressed_ = false;

    /**
     * @brief One-shot UI timer for the current hover, or zero while idle.
     */
    Application::TimerId submenu_timer_ = 0;
};

/**
 * @brief Navigate without stealing focus from the editor that opened this menu.
 */
struct MenuPanel final : public ElementGroup, public Detail::PopupCommandTarget {
public:

    /**
     * @brief Initialize the menu panel.
     * @param anchor Reference point or element for positioning.
     * @param branch Branch.
     * @param rows Rows.
     * @param beside Beside.
     */
    MenuPanel(
        Element&                    anchor,
        std::shared_ptr<MenuBranch> branch,
        std::shared_ptr<ScrollView> rows,
        bool                        beside)
        : anchor_(anchor.weak_from_this()),
          branch_(std::move(branch)),
          rows_(std::move(rows)),
          beside_(beside) {
    }

    /**
     * @brief Route a keyboard command while focus remains in the popup owner.
     * @param command Command associated with this action.
     * @return True when the popup consumed the command.
     */
    bool HandlePopupCommand(TextCommand command) override {
        const bool rtl     = GetWritingDirection() == YGDirectionRTL;
        const auto inward  = rtl ? TextCommand::LEFT : TextCommand::RIGHT;
        const auto outward = rtl ? TextCommand::RIGHT : TextCommand::LEFT;
        if (command == TextCommand::ESCAPE || command == outward) {
            if (!beside_ && command == outward && branch_->navigation_.adjacent_) {
                return branch_->navigation_.adjacent_(false);
            }
            if (beside_ || command == TextCommand::ESCAPE) {
                if (auto anchor = anchor_.lock()) {
                    Popup::Close(*anchor);
                }
            }
            return true;
        }
        const bool activate  = command == TextCommand::ENTER || command == TextCommand::ACTIVATE;
        const bool backwards = command == TextCommand::UP || command == TextCommand::END;
        if (!activate && !backwards && command != inward && command != TextCommand::DOWN &&
            command != TextCommand::HOME) {
            return false;
        }

        const auto rows    = rows_->GetChildren();
        const auto current = branch_->keyboard_.lock();
        auto       index   = rows.size();
        if (current && command != TextCommand::HOME && command != TextCommand::END) {
            index = static_cast<std::size_t>(std::ranges::find(rows, current) - rows.begin());
        }
        if (index < rows.size() && (activate || command == inward)) {
            auto row = std::static_pointer_cast<MenuRow>(current);
            if (activate || !row->item_.children_.empty()) {
                row->Activate();
                return true;
            }
        }
        if (command == inward && !beside_ && branch_->navigation_.adjacent_) {
            return branch_->navigation_.adjacent_(true);
        }

        /*
         * Wrapping skips separators and disabled commands, even in a clipped menu.
         */
        for (std::size_t count = 0; count < rows.size(); ++count) {
            if (backwards) {
                index = index == 0 ? rows.size() - 1 : index - 1;
            } else {
                index = index + 1 >= rows.size() ? 0 : index + 1;
            }
            const auto* row = dynamic_cast<MenuRow*>(rows[index].get());
            if (!row || !row->IsEnabled()) {
                continue;
            }
            branch_->keyboard_ = rows[index];
            const auto  bounds = row->GetBounds();
            const float offset = rows_->GetScrollOffset();
            const float height = rows_->GetBounds().height();
            if (bounds.top() < offset) {
                rows_->ScrollTo(bounds.top());
            } else if (bounds.bottom() > offset + height) {
                rows_->ScrollTo(bounds.bottom() - height);
            }
            rows_->Invalidate();
            break;
        }
        return true;
    }

private:

    /**
     * @brief Reference retained across subsequent position or selection changes.
     */
    std::weak_ptr<Element> anchor_;

    /**
     * @brief Shared branch retained while the menu window needs it.
     */
    std::shared_ptr<MenuBranch> branch_;

    /**
     * @brief Shared rows retained while the menu window needs it.
     */
    std::shared_ptr<ScrollView> rows_;

    /**
     * @brief Whether to position the popup beside its parent.
     */
    bool beside_;
};

/**
 * @brief Build only the current level so deeper trees cost nothing until a submenu opens.
 * @param anchor Visible owner of this menu.
 * @param branch Current model and cascade ownership.
 * @param position Optional root popup origin in local logical pixels.
 * @param beside True when positioning a child menu.
 * @return True when its native popup accepted the model.
 */
bool OpenBranch(
    Element&                           anchor,
    const std::shared_ptr<MenuBranch>& branch,
    std::optional<SkPoint>             position,
    bool                               beside) {
    auto rows  = std::make_shared<ScrollView>();
    auto panel = std::make_shared<MenuPanel>(anchor, branch, rows, beside);
    panel->SetAttribute(kPaddingAttribute, kDefaultPadding);
    panel->SetBackground(branch->style_.background_);
    panel->SetPhysicalBorder(1, branch->style_.border_);
    panel->SetCornerRadius(10);
    panel->SetClipToOutline(true);
    rows->SetAttribute(kMinHeightAttribute, kDefaultFlexShrink);
    rows->SetAttribute(kFlexGrowAttribute, kDefaultFlexGrow);
    rows->SetAttribute(kScrollbarAttribute, kHidden);
    float height = kPanelPadding * 2;
    for (const auto& item : *branch->items_) {
        if (item.command_ || !item.text_.empty()) {
            auto row = std::make_shared<MenuRow>(branch, item);
            row->ObserveCommand();
            if (!rows->AddChild(std::move(row))) {
                return false;
            }
            height += branch->style_.row_height_;
            continue;
        }
        auto separator = std::make_shared<Element>();
        separator->SetAttribute(kHeightAttribute, kDefaultFlexGrow);
        separator->SetAttribute(kFlexShrinkAttribute, kDefaultFlexShrink);
        separator->SetAttribute(kMarginVerticalAttribute, kDefaultMarginVertical);
        separator->SetAttribute(kMarginHorizontalAttribute, kDefaultMarginHorizontal);
        separator->SetBackground(branch->style_.border_);
        if (!rows->AddChild(std::move(separator))) {
            return false;
        }
        height += kSeparatorHeight;
    }
    if (!panel->AddChild(rows) || !Popup::OpenToolWindow(
                                      anchor,
                                      panel,
                                      SkSize::Make(branch->style_.width_, height),
                                      position,
                                      beside,
                                      branch->style_.render_mode_,
                                      beside ? 0 : branch->style_.gap_)) {
        return false;
    }
    if (branch->navigation_.select_last_) {
        panel->HandlePopupCommand(TextCommand::END);
    } else if (branch->select_first_) {
        panel->HandlePopupCommand(TextCommand::HOME);
    }
    if (branch->style_.animate_) {
        Popup::AnimateContent(*rows);
    }
    return true;
}

}

/**
 * @brief Use the owning window's palette, contrast and motion preferences.
 * @param anchor Reference point or element for positioning.
 * @param items Entries in display order.
 * @param position Location within the target.
 * @return True if the operation succeeds.
 */
bool MenuWindow::Open(
    Element&               anchor,
    std::vector<MenuItem>  items,
    std::optional<SkPoint> position) {
    const auto host = anchor.GetElementHost();
    if (!host) {
        return false;
    }
    return Open(
        anchor,
        std::move(items),
        position,
        MenuStyle::FromAppearance(host->GetWindow()->GetAppearance()));
}

/**
 * @brief Open a menu with a shared tree of owned command entries.
 * @param anchor Visible host element.
 * @param items Menu entries moved into the immutable cascade model.
 * @param position Optional origin in anchor-local coordinates.
 * @param style Logical dimensions and colors shared by all levels.
 * @return True when accepted by the current native or in-window host.
 */
bool MenuWindow::Open(
    Element&               anchor,
    std::vector<MenuItem>  items,
    std::optional<SkPoint> position,
    const MenuStyle&       style) {
    return Open(anchor, std::move(items), position, style, {});
}

/**
 * @brief Open the requested menu with the current input mode.
 * @param anchor Reference point or element for positioning.
 * @param items Entries in display order.
 * @param position Location within the target.
 * @param style Appearance settings for the control.
 * @param navigation Navigation.
 * @return True if the operation succeeds.
 */
bool MenuWindow::Open(
    Element&               anchor,
    std::vector<MenuItem>  items,
    std::optional<SkPoint> position,
    const MenuStyle&       style,
    Navigation             navigation) {
    if (items.empty() || !(style.width_ > 0) || !std::isfinite(style.width_) ||
        !(style.row_height_ > 0) || !std::isfinite(style.row_height_) ||
        !std::isfinite(style.gap_) || style.gap_ < 0 || style.submenu_delay_.count() < 0 ||
        !(style.font_size_ > 0) || !std::isfinite(style.font_size_)) {
        return false;
    }
    auto branch               = std::make_shared<MenuBranch>();
    branch->items_            = std::make_shared<const std::vector<MenuItem>>(std::move(items));
    branch->root_anchor_      = anchor.weak_from_this();
    branch->style_            = style;
    branch->select_first_     = navigation.select_first_;
    branch->navigation_       = std::move(navigation);
    branch->has_leading_mark_ = std::ranges::any_of(*branch->items_, [](const auto& item) {
        return item.command_ || item.checked_ || item.icon_ || !item.svg_icon_.empty();
    });
    return OpenBranch(anchor, branch, position, false);
}

/**
 * @brief Close this anchor's menu tree.
 * @param anchor Element that opened the root menu.
 */
void MenuWindow::Close(const Element& anchor) {
    Popup::Close(anchor);
}

}
