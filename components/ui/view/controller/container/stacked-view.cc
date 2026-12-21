/**
 * @file stacked-view.cc
 * @brief Keeps page selection, Yoga visibility and stack order synchronized.
 */

#include "stacked-view.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kCurrentIndexAttribute[] = "current-index";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kCurrentChangedEvent[] = "current-changed";
constexpr char k1Event[]              = "-1";

}

/**
 * @brief Parse an XML or theme index after the pages have been installed.
 * @param name Attribute name.
 * @param value Attribute token.
 * @return True for a valid property.
 */
bool StackedView::SetAttribute(std::string_view name, std::string_view value) {
    if (name != kCurrentIndexAttribute) {
        return ElementGroup::SetAttribute(name, value);
    }
    if (value.empty()) {
        return false;
    }
    std::size_t index  = 0;
    const auto* end    = value.data() + value.size();
    const auto  parsed = std::from_chars(value.data(), end, index);
    return parsed.ec == std::errc{} && parsed.ptr == end && SetCurrentIndex(index);
}

/**
 * @brief Change the active page without modifying either child's own visibility setting.
 * @param index Zero-based index of the page to present.
 * @return True if the requested page exists.
 */
bool StackedView::SetCurrentIndex(std::size_t index) {
    const auto pages = GetChildren();
    if (index >= pages.size()) {
        return false;
    }
    if (current_ != index) {
        if (current_) {
            SetChildPresented(*pages[*current_], false);
        }
        current_ = index;
        SetChildPresented(*pages[index], true);
        EmitCurrentChanged();
    }
    return true;
}

/**
 * @brief Select a page by identity.
 * @param page Borrowed direct child.
 * @return True when the page belongs to this stack.
 */
bool StackedView::SetCurrentView(const Element& page) {
    const auto pages = GetChildren();
    const auto found = std::find_if(
        pages.begin(), pages.end(), [&](const auto& child) { return child.get() == &page; });
    return found != pages.end() && SetCurrentIndex(static_cast<std::size_t>(found - pages.begin()));
}

/**
 * @brief Read the position of the active child.
 * @return Active child index or no value.
 */
std::optional<std::size_t> StackedView::GetCurrentIndex() const noexcept {
    return current_;
}

/**
 * @brief Read the child at the current selection.
 * @return Shared current child or an empty result.
 */
std::shared_ptr<Element> StackedView::GetCurrentView() const noexcept {
    return current_ ? GetChildren()[*current_] : nullptr;
}

/**
 * @brief Attach a page and keep the selected child stable.
 * @param index Child insertion index.
 * @param child Detached page.
 * @return True when structural validation succeeds.
 */
bool StackedView::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    if (!ElementGroup::InsertChild(index, std::move(child))) {
        return false;
    }
    if (!current_) {
        return SetCurrentIndex(index);
    }
    SetChildPresented(*GetChildren()[index], false);
    if (index <= *current_) {
        ++*current_;
        EmitCurrentChanged();
    }
    return true;
}

/**
 * @brief Track the same selected child through a change of stack order.
 * @param from Original index.
 * @param to Final index.
 * @return True when the reorder succeeds.
 */
bool StackedView::MoveChild(std::size_t from, std::size_t to) {
    if (!ElementGroup::MoveChild(from, to)) {
        return false;
    }
    const auto before = *current_;
    if (from == before) {
        current_ = to;
    } else if (from < before && to >= before) {
        current_ = before - 1;
    } else if (from > before && to <= before) {
        current_ = before + 1;
    }
    if (*current_ != before) {
        EmitCurrentChanged();
    }
    return true;
}

/**
 * @brief Remove a page and update the current selection before notifying observers.
 * @param child Direct child to remove.
 * @return Shared detached child, or null if it was not present.
 */
std::shared_ptr<Element> StackedView::RemoveChild(const Element& child) {
    const auto pages = GetChildren();
    const auto found = std::find_if(pages.begin(), pages.end(), [&](const auto& candidate) {
        return candidate.get() == &child;
    });
    if (found == pages.end()) {
        return {};
    }
    const auto index    = static_cast<std::size_t>(found - pages.begin());
    auto       detached = ElementGroup::RemoveChild(child);
    if (index == *current_) {
        const auto remaining = GetChildren();
        current_.reset();
        if (remaining.empty()) {
            EmitCurrentChanged();
        } else {
            static_cast<void>(SetCurrentIndex(std::min(index, remaining.size() - 1)));
        }
    } else if (index < *current_) {
        --*current_;
        EmitCurrentChanged();
    }
    return detached;
}

/**
 * @brief Deliver the decimal index of the current page as a component event.
 */
void StackedView::EmitCurrentChanged() {
    static_cast<void>(
        EmitEvent(kCurrentChangedEvent, current_ ? std::to_string(*current_) : k1Event));
}

}
