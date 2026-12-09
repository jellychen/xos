/**
 * @file menu-window.cc
 * @brief Builds Skia menu content and places child menus beside hovered rows.
 */

#include "menu-window.h"

#include "popup.h"
#include "scroll-view.h"
#include "view/base/element-group.h"
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
#include "view/controller/basic/image.h"
#endif
#include "view/controller/basic/label.h"
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
#include "view/controller/basic/svg.h"
#endif

#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Visual density in logical pixels, shared by the panel and its menu rows.
 */
constexpr float kSeparatorHeight = 9;
constexpr float kPanelPadding    = 5;

/**
 * @brief Owns the menu model while retaining only weak links to native menu anchors.
 */
struct MenuBranch {
    /**
     * @brief Entries of this level, retaining the original model through shared ownership.
     */
    std::shared_ptr<const std::vector<MenuItem>> items_;

    /**
     * @brief Anchor of the root menu, used to close the whole cascade on activation.
     */
    std::weak_ptr<Element> root_anchor_;

    /**
     * @brief Row whose native child menu is currently shown.
     */
    std::weak_ptr<Element> submenu_anchor_;

    /**
     * @brief Theme applied to each auxiliary window in this menu.
     */
    MenuStyle style_;
};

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
        SetAttribute("flex-direction", "row");
        SetAttribute("align-items", "center");
        SetAttribute("flex-shrink", "0");
        SetAttribute("height", std::to_string(branch_->style_.row_height_));
        SetAttribute("padding-horizontal", "8");
        SetAttribute("gap", "8");
        SetAttribute("corner-radius", "5");
        SetAttribute("accessibility-label", item_.text_);
        SetEnabled(item_.enabled_);
        SetStateStyle(ElementState::HOVER, {.background_ = branch_->style_.hover_});
        auto icon = std::shared_ptr<Element>{};
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
        if (!item_.svg_icon_.empty()) {
            auto svg = std::make_shared<SvgView>();
            if (svg->SetSvg(item_.svg_icon_)) {
                icon = std::move(svg);
            }
        }
#endif
        if (!icon) {
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
            auto image = std::make_shared<ImageView>();
            image->SetImage(item_.icon_);
            icon = std::move(image);
#else
            icon = std::make_shared<Element>();
#endif
        }
        icon->SetAttribute("width", "16");
        icon->SetAttribute("height", "16");
        icon->SetAttribute("flex-shrink", "0");
        static_cast<void>(AddChild(std::move(icon)));

        auto caption = std::make_shared<Label>(item_.text_);
        caption->SetAttribute("flex-grow", "1");
        caption->SetAttribute("min-width", "0");
        caption->SetAttribute("font-size", "13");
        caption->SetTextColor(
            item_.enabled_ ? branch_->style_.text_ : branch_->style_.disabled_text_);
        static_cast<void>(AddChild(std::move(caption)));
        if (!item_.children_.empty()) {
            auto arrow =
                std::make_shared<Label>(GetWritingDirection() == YGDirectionRTL ? "‹" : "›");
            arrow->SetAttribute("font-size", "16");
            arrow->SetTextColor(
                item_.enabled_ ? branch_->style_.text_ : branch_->style_.disabled_text_);
            static_cast<void>(AddChild(std::move(arrow)));
        }
    }

protected:

    /**
     * @brief Keep selection and submenu opening in the same pointer event contract as other views.
     * @param event Row-local pointer action.
     * @return True while this row owns a press or completed activation.
     */
    bool OnPointer(const PointerEvent& event) override {
        const bool inside = ContainsLocalPoint(SkPoint::Make(event.x_, event.y_));
        switch (event.type_) {
        case PointerEvent::Type::MOVE:
            if (inside && !pressed_) {
                OpenSubmenu();
            }
            return pressed_;
        case PointerEvent::Type::DOWN: pressed_ = true; return true;
        case PointerEvent::Type::UP:
            if (std::exchange(pressed_, false)) {
                if (inside) {
                    Activate();
                }
                return true;
            }
            return false;
        case PointerEvent::Type::CANCEL:       return std::exchange(pressed_, false);
        case PointerEvent::Type::SCROLL:
        case PointerEvent::Type::CONTEXT_MENU: return false;
        }
        return false;
    }

    /**
     * @brief Expose the menu row as a native pressable control.
     * @return Button role for native accessibility adapters.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibilityRole::BUTTON;
    }

private:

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
        auto child          = std::make_shared<MenuBranch>();
        child->items_       = {branch_->items_, &item_.children_};
        child->root_anchor_ = branch_->root_anchor_;
        child->style_       = branch_->style_;
        if (OpenBranch(*this, child, {}, true)) {
            branch_->submenu_anchor_ = weak_from_this();
        }
    }

    /**
     * @brief Open a submenu or close the cascade before invoking a leaf command.
     */
    void Activate() {
        if (!item_.children_.empty()) {
            OpenSubmenu();
            return;
        }
        const auto action = item_.on_select_;
        if (const auto anchor = branch_->root_anchor_.lock()) {
            Popup::Close(*anchor);
        }
        if (action) {
            action();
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
     * @brief Whether the host routed a primary press to this row.
     */
    bool pressed_ = false;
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
    auto panel = std::make_shared<ScrollView>();
    panel->SetAttribute("padding", "5");
    panel->SetBackground(branch->style_.background_);
    panel->SetBorder(1, branch->style_.border_);
    panel->SetAttribute("corner-radius", "8");
    float height = kPanelPadding * 2;
    for (const auto& item : *branch->items_) {
        if (!item.text_.empty()) {
            if (!panel->AddChild(std::make_shared<MenuRow>(branch, item))) {
                return false;
            }
            height += branch->style_.row_height_;
            continue;
        }
        auto separator = std::make_shared<Element>();
        separator->SetAttribute("height", "1");
        separator->SetAttribute("flex-shrink", "0");
        separator->SetAttribute("margin-vertical", "4");
        separator->SetAttribute("margin-horizontal", "7");
        separator->SetBackground(branch->style_.border_);
        if (!panel->AddChild(std::move(separator))) {
            return false;
        }
        height += kSeparatorHeight;
    }
    return Popup::OpenToolWindow(
        anchor,
        std::move(panel),
        SkSize::Make(branch->style_.width_, height),
        position,
        beside,
        branch->style_.render_mode_);
}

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
    if (items.empty() || !(style.width_ > 0) || !std::isfinite(style.width_) ||
        !(style.row_height_ > 0) || !std::isfinite(style.row_height_)) {
        return false;
    }
    auto branch          = std::make_shared<MenuBranch>();
    branch->items_       = std::make_shared<const std::vector<MenuItem>>(std::move(items));
    branch->root_anchor_ = anchor.weak_from_this();
    branch->style_       = style;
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
