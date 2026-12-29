/**
 * @file element-host-accessibility.cc
 * @brief Resolves accessibility queries against the live Yoga element tree.
 */

#include "element-host.h"

#include "anchored-popup-state.h"
#include "element-children.h"

namespace XOS::UI {
namespace {

/**
 * @brief Validate a range without adding its offset and length or materializing its contents.
 * @param node Current semantic node, or empty for an unavailable element.
 * @param first First UTF-16 code unit in the range.
 * @param count UTF-16 length of the range.
 * @return True for a valid span of public editor text.
 */
bool HasPublicTextRange(
    const std::optional<AccessibilityNode>& node,
    std::size_t                             first,
    std::size_t                             count) noexcept {
    return node && node->role_ != AccessibilityRole::PASSWORD_FIELD && node->text_ &&
           first <= node->text_->length_ && count <= node->text_->length_ - first;
}

}

/**
 * @brief Pass a semantic invalidation to the native frame owner.
 */
void ElementHost::InvalidateAccessibilityTree() noexcept {
    window_->MarkAccessibilityTreeChanged();
    Invalidate();
}

/**
 * @brief Map the element's local rectangle into the window coordinate space.
 * @param element Live candidate to map.
 * @return Transformed rectangle, or empty for an invisible or detached candidate.
 */
SkRect ElementHost::GetAccessibilityBounds(const Element& element) const noexcept {
    const auto transform = GetTransformToWindow(element);
    if (!transform) {
        return SkRect::MakeEmpty();
    }
    return transform->mapRect(SkRect::MakeWH(element.bounds_.width(), element.bounds_.height()));
}

/**
 * @brief Flatten structural views while enumerating visible semantic controls on request.
 * @return Live semantic controls in layout order, with any in-window popup last.
 */
std::vector<std::shared_ptr<Element>> ElementHost::GetAccessibleElements() const {
    std::vector<std::shared_ptr<Element>> elements;
    const auto                            collect =
        [&](const auto& visit, const std::shared_ptr<Element>& element, SkRect clip) -> void {
        if (!clip.intersect(GetAccessibilityBounds(*element))) {
            return;
        }
        if (element->GetAccessibilityRole() != AccessibilityRole::NONE) {
            elements.push_back(element);
            return;
        }
        if (const auto children = element->ReadLayoutChildren();
            children && element->ExposesAccessibleDescendants()) {
            for (const auto& child : *children) {
                visit(visit, child, clip);
            }
        }
    };
    const auto clip = SkRect::MakeSize(viewport_);
    collect(collect, root_, clip);
    if (popup_ && !popup_->native_host_) {
        collect(collect, popup_->content_, clip);
    }
    return elements;
}

/**
 * @brief Search semantic nodes in paint order, stopping at the first visible match.
 * @param position Logical window point.
 * @return Retained control with an optional logical list row.
 */
AccessibilityHit ElementHost::HitTestAccessibility(SkPoint position) const {
    if (window_->IsClosed() || window_->IsInputBlocked() || !ContainsClientPoint(position)) {
        return {};
    }
    auto* element = HitWindow(position, nullptr, HitTestMode::ACCESSIBILITY);
    if (!element) {
        return {};
    }
    AccessibilityHit result{.element_ = element->weak_from_this().lock()};
    if (element->GetAccessibilityRole() == AccessibilityRole::LIST) {
        if (const auto transform = GetTransformToWindow(*element)) {
            if (const auto inverse = transform->invert()) {
                result.row_ = element->HitTestAccessibilityRow(inverse->mapPoint(position));
            }
        }
    }
    return result;
}

/**
 * @brief Validate ownership, semantics and clipping before describing a native handle.
 * @param element Candidate element borrowed for the query.
 * @return Current properties of a visible control, or empty if the handle is stale.
 */
std::optional<AccessibilityNode> ElementHost::GetAccessibilityNode(const Element& element) const {
    return QueryAccessibilityNode(element, AccessibilityQuery::FULL);
}

/**
 * @brief Update the accessibility range value.
 * @param element Element receiving the operation.
 * @param value Accessibility range value to apply.
 * @return True if the change to accessibility range value was accepted.
 */
bool ElementHost::SetAccessibilityRangeValue(Element& element, double value) {
    if (!(value >= 0 && value <= 1)) {
        return false;
    }
    const auto node = QueryAccessibilityNode(element, AccessibilityQuery::METADATA);
    return node && node->enabled_ && IsEditableRange(node->role_) &&
           element.SetAccessibleRangeValue(value);
}

/**
 * @brief Describe live semantics after validating visibility and ownership.
 * @param element Candidate element borrowed for the query.
 * @param query Properties needed by the adapter.
 * @return Current properties of a visible control, or empty for an unavailable handle.
 */
std::optional<AccessibilityNode> ElementHost::QueryAccessibilityNode(
    const Element&     element,
    AccessibilityQuery query) const {
    const auto role   = element.GetAccessibilityRole();
    auto       bounds = GetAccessibilityBounds(element);
    if (role == AccessibilityRole::NONE || !bounds.intersect(SkRect::MakeSize(viewport_))) {
        return {};
    }
    for (const auto* parent = element.parent_; parent; parent = parent->parent_) {
        if (parent->GetAccessibilityRole() != AccessibilityRole::NONE ||
            !parent->ExposesAccessibleDescendants() ||
            !bounds.intersect(GetAccessibilityBounds(*parent))) {
            return {};
        }
    }
    AccessibilityNode node;
    node.role_   = role;
    node.bounds_ = bounds;

    /*
     * Caption buttons remain invokable even though they deliberately skip Tab.
     */
    node.enabled_   = element.IsEnabled();
    node.focusable_ = window_->IsFocusable() && element.CanReceiveFocus() &&
                      role != AccessibilityRole::LABEL && role != AccessibilityRole::LIST &&
                      role != AccessibilityRole::PROGRESS_BAR && role != AccessibilityRole::IMAGE;
    node.focused_ = HasActiveKeyboardFocus(element);
    node.query_   = query;
    element.DescribeAccessibility(node);
    if (element.accessibility_label_) {
        node.name_ = *element.accessibility_label_;
    }
    return node;
}

/**
 * @brief Read a validated span without serializing the rest of the editable value.
 * @param element Borrowed candidate editor.
 * @param first First UTF-16 code unit to read.
 * @param count UTF-16 length of the span.
 * @return Owned UTF-16 substring or no value for an invalid target or range.
 */
std::optional<std::u16string> ElementHost::GetAccessibilityTextRange(
    const Element& element,
    std::size_t    first,
    std::size_t    count) const {
    const auto node = QueryAccessibilityNode(element, AccessibilityQuery::METADATA);
    if (!HasPublicTextRange(node, first, count)) {
        return {};
    }
    return element.ReadAccessibilityText(first, count);
}

/**
 * @brief Clip the range to the editor, its ancestors and the native client area.
 * @param element Borrowed candidate editor.
 * @param first First UTF-16 code unit in the range.
 * @param count UTF-16 length, or zero for an insertion point.
 * @return Visible bounds in window-local logical coordinates.
 */
std::optional<SkRect> ElementHost::GetAccessibilityTextBounds(
    const Element& element,
    std::size_t    first,
    std::size_t    count) const {
    const auto node = QueryAccessibilityNode(element, AccessibilityQuery::METADATA);
    if (!HasPublicTextRange(node, first, count)) {
        return {};
    }
    const auto transform = GetTransformToWindow(element);
    if (!transform) {
        return {};
    }
    if (const auto local = element.ReadAccessibilityTextBounds(first, count)) {
        auto bounds = transform->mapRect(*local);
        if (bounds.isFinite() && bounds.intersect(node->bounds_)) {
            return bounds;
        }
    }
    return {};
}

/**
 * @brief Validate the editor and requested offset before querying its visual lines.
 * @param element Borrowed candidate editor.
 * @param query Whether to resolve a line number or a UTF-16 offset.
 * @param position Zero-based value for the requested query.
 * @return Visual line with its committed text range when available.
 */
std::optional<AccessibilityTextLine> ElementHost::GetAccessibilityTextLine(
    const Element&             element,
    AccessibilityTextLineQuery query,
    std::size_t                position) const {
    const auto node  = QueryAccessibilityNode(element, AccessibilityQuery::METADATA);
    const auto first = query == AccessibilityTextLineQuery::OFFSET ? position : 0;
    if (!HasPublicTextRange(node, first, 0)) {
        return {};
    }
    return element.ReadAccessibilityTextLine(query, position);
}

/**
 * @brief Route a validated selection operation without transferring focus.
 * @param element Borrowed candidate editor.
 * @param first First UTF-16 code unit in the selection.
 * @param count UTF-16 selection length.
 * @return True for a selection accepted by an enabled public editor.
 */
bool ElementHost::SetAccessibilityTextSelection(
    Element&    element,
    std::size_t first,
    std::size_t count) {
    const auto node = QueryAccessibilityNode(element, AccessibilityQuery::METADATA);
    return HasPublicTextRange(node, first, count) && node->enabled_ &&
           element.SetAccessibilityTextSelection(first, count);
}

/**
 * @brief Map a logical row to window coordinates while retaining offscreen row semantics.
 * @param list Owning semantic list.
 * @param row Identity issued by that list's current model.
 * @return Live row, with empty geometry when fully clipped.
 */
std::optional<AccessibilityNode> ElementHost::GetAccessibilityRow(
    const Element&     list,
    AccessibilityRowId row) const {
    const auto owner = GetAccessibilityNode(list);
    if (!owner || !owner->list_ || owner->list_->generation_ != row.generation_ ||
        row.index_ >= owner->list_->count_) {
        return {};
    }
    auto       node      = list.DescribeAccessibilityRow(row);
    const auto current   = GetAccessibilityNode(list);
    const auto transform = GetTransformToWindow(list);
    if (!node || !transform || !current || !current->list_ ||
        current->list_->generation_ != row.generation_) {
        return {};
    }
    node->enabled_ = node->enabled_ && current->enabled_;
    if (!node->bounds_.isEmpty()) {
        node->bounds_ = transform->mapRect(node->bounds_);
        if (!node->bounds_.isFinite() || !node->bounds_.intersect(current->bounds_)) {
            node->bounds_ = SkRect::MakeEmpty();
        }
    }
    return node;
}

/**
 * @brief Route a logical row action without depending on a reusable row view.
 * @param list Owning semantic list.
 * @param row Identity issued by that list's current model.
 * @param action Requested semantic action.
 * @return True when an enabled list handles the action.
 */
bool ElementHost::PerformAccessibilityRowAction(
    Element&            list,
    AccessibilityRowId  row,
    AccessibilityAction action) {
    const auto owner = GetAccessibilityNode(list);
    return owner && owner->enabled_ && owner->list_ &&
           owner->list_->generation_ == row.generation_ && row.index_ < owner->list_->count_ &&
           list.PerformAccessibilityRowAction(row, action);
}

/**
 * @brief Identify the visible element with native keyboard focus.
 * @return Shared focused element, or empty when focus is outside the accessible tree.
 */
std::shared_ptr<Element> ElementHost::GetAccessibleFocus() const {
    auto element = focused_.lock();
    if (element) {
        if (const auto node = QueryAccessibilityNode(*element, AccessibilityQuery::METADATA);
            node && node->focused_) {
            return element;
        }
    }
    return {};
}

/**
 * @brief Forward Accessibility API interaction to the same semantics as keyboard actions.
 * @param element Candidate live control.
 * @param action User-requested semantic action.
 * @param text UTF-16 replacement for SET_TEXT.
 * @return True when the live element handles it.
 */
bool ElementHost::PerformAccessibilityAction(
    Element&            element,
    AccessibilityAction action,
    std::u16string_view text) {
    const auto node = QueryAccessibilityNode(element, AccessibilityQuery::METADATA);
    if (!node || !node->enabled_ || node->role_ == AccessibilityRole::LABEL ||
        node->role_ == AccessibilityRole::PROGRESS_BAR) {
        return false;
    }
    switch (action) {
    case AccessibilityAction::FOCUS: return node->focusable_ && element.RequestFocus();
    case AccessibilityAction::EXPAND:
    case AccessibilityAction::COLLAPSE:
        return node->role_ == AccessibilityRole::COMBO_BOX &&
               element.SetAccessibleExpanded(action == AccessibilityAction::EXPAND);
    case AccessibilityAction::PRESS:
        if (node->role_ == AccessibilityRole::COMBO_BOX) {
            return element.SetAccessibleExpanded(!node->expanded_);
        }
        if (node->role_ == AccessibilityRole::BUTTON || node->role_ == AccessibilityRole::LINK ||
            node->role_ == AccessibilityRole::CHECK_BOX ||
            node->role_ == AccessibilityRole::RADIO_BUTTON) {
            return element.OnTextInput(MakeTextCommand(TextCommand::ACTIVATE));
        }
        return false;
    case AccessibilityAction::SET_TEXT: {
        if ((node->role_ != AccessibilityRole::TEXT_FIELD &&
             node->role_ != AccessibilityRole::TEXT_AREA) ||
            !node->focusable_ || !element.RequestFocus() || focused_.lock().get() != &element) {
            return false;
        }
        const auto state = element.QueryTextInputState(TextInputQuery::SUMMARY);
        if (!state.enabled_ || state.password_) {
            return false;
        }
        TextInputEvent edit;
        edit.type_        = TextInputEvent::Type::REPLACE;
        edit.replacement_ = std::pair(std::size_t{0}, state.GetTextLength());
        edit.text_        = text;
        return OnTextInput(edit);
    }
    case AccessibilityAction::SCROLL_TO_VISIBLE: return false;
    }
    return false;
}

}
