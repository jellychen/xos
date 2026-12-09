/**
 * @file tab-view.cc
 * @brief Keeps a tab selector synchronized with its dynamically editable page children.
 */

#include "tab-view.h"

#include "tab-page.h"
#include "view/controller/basic/button.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace XOS::UI {

/**
 * @brief Build the tab strip and subscribe to caption updates.
 */
TabView::TabView() : bar_(std::make_shared<ElementGroup>()) {
    bar_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
        YGNodeStyleSetGap(node, YGGutterAll, 4);
    });
    ElementGroup::InsertChild(0, bar_);
    EditLayout([](YGNodeRef node) { YGNodeStyleSetGap(node, YGGutterAll, 6); });
    AddEventListener(
        "title-changed", EventPhase::BUBBLE, [this](ViewEvent&) { RefreshSelection(); });
}

/**
 * @brief Clear callbacks on selector buttons which may outlive the tab view.
 */
TabView::~TabView() {
    for (const auto& child : bar_->GetChildren()) {
        if (auto button = std::dynamic_pointer_cast<Button>(child)) {
            button->SetOnClick({});
        }
    }
}

/**
 * @brief Accept the initial or current tab index.
 * @param name Attribute name.
 * @param value Property token.
 * @return True for a recognized valid property.
 */
bool TabView::SetAttribute(std::string_view name, std::string_view value) {
    if (name != "selected-index") {
        return ElementGroup::SetAttribute(name, value);
    }
    if (value.empty()) {
        return false;
    }
    std::size_t index  = 0;
    const auto* end    = value.data() + value.size();
    const auto  parsed = std::from_chars(value.data(), end, index);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        return false;
    }
    if (GetChildren().size() == 1) {
        selected_ = index;
        return true;
    }
    return Select(index);
}

/**
 * @brief Attach a tab and keep the page strip and current selection in sync.
 * @param index Requested page index.
 * @param child Detached tab page.
 * @return True when attached.
 */
bool TabView::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    auto page = std::dynamic_pointer_cast<TabPage>(child);
    if (!page) {
        return false;
    }
    const auto position = std::min(index, GetChildren().size() - 1);
    if (!ElementGroup::InsertChild(position + 1, std::move(page))) {
        return false;
    }
    RefreshSelection();
    return true;
}

/**
 * @brief Reorder page children without moving the selector strip.
 * @param from Current page index.
 * @param to Final page index.
 * @return True when the reorder succeeded.
 */
bool TabView::MoveChild(std::size_t from, std::size_t to) {
    const auto pages = GetChildren().subspan(1);
    if (from >= pages.size() || to >= pages.size()) {
        return false;
    }
    if (const auto selected = GetSelectedIndex()) {
        if (*selected == from) {
            selected_ = to;
        } else if (from < *selected && to >= *selected) {
            selected_ = *selected - 1;
        } else if (from > *selected && to <= *selected) {
            selected_ = *selected + 1;
        }
    }
    if (!ElementGroup::MoveChild(from + 1, to + 1)) {
        return false;
    }
    RefreshSelection();
    return true;
}

/**
 * @brief Detach one page and select the nearest remaining tab.
 * @param child TabPage child.
 * @return Detached page or null.
 */
std::shared_ptr<Element> TabView::RemoveChild(const Element& child) {
    if (&child == bar_.get()) {
        return {};
    }
    const auto children = GetChildren();
    const auto found = std::find_if(children.begin(), children.end(), [&](const auto& candidate) {
        return candidate.get() == &child;
    });
    if (found == children.end()) {
        return {};
    }
    const auto removed = static_cast<std::size_t>(found - children.begin() - 1);
    auto       result  = ElementGroup::RemoveChild(child);
    if (removed < selected_) {
        --selected_;
    }
    const auto count = GetChildren().size() - 1;
    selected_        = count ? std::min(selected_, count - 1) : 0;
    RefreshSelection();
    return result;
}

/**
 * @brief Make the chosen page visible and emit a semantic selection event.
 * @param index Zero-based page index.
 * @return True for a valid selection.
 */
bool TabView::Select(std::size_t index) {
    if (index >= GetChildren().size() - 1) {
        return false;
    }
    if (index != selected_) {
        selected_ = index;
        RefreshSelection();
    }
    return true;
}

/**
 * @brief Return a usable selection after all declarative pages have been created.
 * @return Selected page or an empty value.
 */
std::optional<std::size_t> TabView::GetSelectedIndex() const noexcept {
    const auto count = GetChildren().size() - 1;
    return count ? std::optional(std::min(selected_, count - 1)) : std::nullopt;
}

/**
 * @brief Update selector labels and visibility while reusing existing tab buttons.
 */
void TabView::RefreshSelection() {
    const auto pages    = GetChildren().subspan(1);
    const auto selected = GetSelectedIndex();
    while (bar_->GetChildren().size() > pages.size()) {
        auto child = bar_->RemoveChild(*bar_->GetChildren().back());
        if (auto button = std::dynamic_pointer_cast<Button>(child)) {
            button->SetOnClick({});
        }
    }
    for (std::size_t index = 0; index < pages.size(); ++index) {
        auto& page = static_cast<TabPage&>(*pages[index]);
        SetChildPresented(page, index == selected);
        std::shared_ptr<Button> button;
        if (index < bar_->GetChildren().size()) {
            button = std::dynamic_pointer_cast<Button>(bar_->GetChildren()[index]);
        }
        if (!button) {
            if (index < bar_->GetChildren().size()) {
                static_cast<void>(bar_->RemoveChild(*bar_->GetChildren()[index]));
            }
            button = std::make_shared<Button>();
            bar_->InsertChild(index, button);
        }
        button->SetOnClick([this, index] {
            const auto previous = GetSelectedIndex();
            if (Select(index) && previous != index) {
                static_cast<void>(EmitEvent("selection-changed", std::to_string(index)));
            }
        });
        button->SetText(page.GetTitle());
        static_cast<void>(
            button->SetAttribute("button-color", index == selected ? "#285BC2" : "#E7EDF8"));
        button->SetTextColor(index == selected ? SK_ColorWHITE : SkColorSetRGB(31, 54, 98));
    }
}

}
