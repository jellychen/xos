/**
 * @file tab-view.cc
 * @brief Keeps a tab selector synchronized with its dynamically editable page children.
 */

#include "tab-view.h"

#include "tab-page.h"
#include "../basic/choice-button.h"
#include "../../attr/attributes.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kTitleChangedEvent[]     = "title-changed";
constexpr char kSelectionChangedEvent[] = "selection-changed";
constexpr char k1Event[]                = "-1";

/**
 * @brief Declarative property names.
 */
constexpr char kTabFontSizeAttribute[]          = "tab-font-size";
constexpr char kTabTrackColorAttribute[]        = "tab-track-color";
constexpr char kTabTextColorAttribute[]         = "tab-text-color";
constexpr char kSelectedTabTextColorAttribute[] = "selected-tab-text-color";
constexpr char kTabBorderColorAttribute[]       = "tab-border-color";
constexpr char kTabColorAttribute[]             = "tab-color";
constexpr char kTabFocusColorAttribute[]        = "tab-focus-color";
constexpr char kSelectedIndexAttribute[]        = "selected-index";
constexpr char kButtonColorAttribute[]          = "button-color";
constexpr char kFocusRingColorAttribute[]       = "focus-ring-color";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kTransparent[] = "transparent";

/**
 * @brief Choice button selecting one page of its owning tab view.
 */
class TabSelector final : public Detail::ChoiceButton {
public:

    using ChoiceButton::ChoiceButton;

private:

    /**
     * @brief Select the item at a position in the control.
     * @param index Zero-based position in the collection.
     */
    void Choose(std::size_t index) override {
        auto* bar = GetParent();
        if (auto* tabs = bar ? dynamic_cast<TabView*>(bar->GetParent()) : nullptr) {
            tabs->Select(index);
        }
    }
};

}

/**
 * @brief Build the tab strip and subscribe to caption updates.
 */
TabView::TabView() : bar_(std::make_shared<ElementGroup>()) {
    bar_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
        YGNodeStyleSetGap(node, YGGutterAll, 3);
        YGNodeStyleSetPadding(node, YGEdgeAll, 3);
        YGNodeStyleSetAlignSelf(node, YGAlignFlexStart);
    });
    bar_->SetCornerRadius(8);
    ElementGroup::InsertChild(0, bar_);
    EditLayout([](YGNodeRef node) { YGNodeStyleSetGap(node, YGGutterAll, 6); });
    AddEventListener(
        kTitleChangedEvent, EventPhase::BUBBLE, [this](ViewEvent&) { RefreshSelection(); });
}

/**
 * @brief Release the selector strip and pages.
 */
TabView::~TabView() = default;

/**
 * @brief Accept the initial or current tab index.
 * @param name Attribute name.
 * @param value Property token.
 * @return True for a recognized valid property.
 */
bool TabView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "raised-tabs") {
        auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        raised_tabs_ = *enabled;
        RefreshSelection();
        return true;
    }
    if (name == kTabFontSizeAttribute) {
        const auto size = Detail::ParseNumber(value);
        if (!size || *size <= 0) {
            return false;
        }
        if (*size != tab_font_size_) {
            tab_font_size_ = *size;
            RefreshSelection();
        }
        return true;
    }
    constexpr std::pair<std::string_view, SkColor TabView::*> kColors[]{
        {       kTabTrackColorAttribute,         &TabView::tab_track_color_},
        {        kTabTextColorAttribute,          &TabView::tab_text_color_},
        {kSelectedTabTextColorAttribute, &TabView::selected_tab_text_color_},
        {      kTabBorderColorAttribute,        &TabView::tab_border_color_},
    };
    for (const auto& [property, target] : kColors) {
        if (name == property) {
            if (const auto color = Detail::ParseColor(value)) {
                this->*target = *color;
                bar_->SetBackground(tab_track_color_);
                RefreshSelection();
                return true;
            }
            return false;
        }
    }
    if (name == kTabColorAttribute || name == kTabFocusColorAttribute) {
        if (!Detail::ParseColor(value)) {
            return false;
        }
        (name == kTabColorAttribute ? tab_color_ : tab_focus_color_) = value;
        RefreshSelection();
        return true;
    }
    if (name != kSelectedIndexAttribute) {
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
    const auto previous = GetSelectedIndex();
    const auto position = std::min(index, GetChildren().size() - 1);
    if (!ElementGroup::InsertChild(position + 1, std::move(page))) {
        return false;
    }
    if (previous && position <= *previous) {
        ++selected_;
    }
    RefreshSelection();
    if (previous != GetSelectedIndex()) {
        NotifySelectionChanged();
    }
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
    const auto selected = GetSelectedIndex();
    if (selected) {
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
    if (selected != GetSelectedIndex()) {
        NotifySelectionChanged();
    }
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
    const auto previous = GetSelectedIndex();
    const auto removed  = static_cast<std::size_t>(found - children.begin() - 1);
    auto       result   = ElementGroup::RemoveChild(child);
    if (removed < selected_) {
        --selected_;
    }
    const auto count = GetChildren().size() - 1;
    selected_        = count ? std::min(selected_, count - 1) : 0;
    RefreshSelection();
    if (previous == removed || previous != GetSelectedIndex()) {
        NotifySelectionChanged();
    }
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
        const auto previous = GetSelectedIndex();
        selected_           = index;
        RefreshSelection();
        if (previous != GetSelectedIndex()) {
            NotifySelectionChanged();
        }
    }
    return true;
}

/**
 * @brief Emit the same selection event regardless of input or assignment origin.
 */
void TabView::NotifySelectionChanged() {
    const auto selected = GetSelectedIndex();
    const auto bar      = bar_;
    if (HasEventSubscriber(kSelectionChangedEvent)) {
        static_cast<void>(
            EmitEvent(kSelectionChangedEvent, selected ? std::to_string(*selected) : k1Event));
    }
    if (selected) {
        Detail::ChoiceButton::FollowSelection(*bar, *selected);
    }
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
        static_cast<void>(bar_->RemoveChild(*bar_->GetChildren().back()));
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
            button = std::make_shared<TabSelector>(index);
            bar_->InsertChild(index, button);
        }
        button->SetText(page.GetTitle());
        button->SetFontSize(tab_font_size_);
        const bool active = index == selected;
        button->SetVisualState(ElementState::SELECTED, active);
        button->SetBorderless(!active);
        button->SetAttribute(
            kButtonColorAttribute, active ? std::string_view(tab_color_) : kTransparent);
        button->SetAttribute(kFocusRingColorAttribute, tab_focus_color_);
        button->SetTextColor(active ? selected_tab_text_color_ : tab_text_color_);
        button->SetBorder(1, active ? tab_border_color_ : SK_ColorTRANSPARENT);
        button->SetAttribute("raised", active && raised_tabs_ ? "true" : "false");
        if (raised_tabs_) {
            button->SetAttribute("border-width", "1px");
        }
    }
}

}
