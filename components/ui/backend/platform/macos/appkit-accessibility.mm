/**
 * @file appkit-accessibility.mm
 * @brief Bridges current portable control semantics to native AppKit accessors and actions.
 */

#include "appkit-accessibility.h"
#include "appkit-accessibility-rows.h"

#include "../../window.h"

#include <algorithm>

using XOS::UI::AccessibilityAction;
using XOS::UI::AccessibilityNode;
using XOS::UI::AccessibilityQuery;
using XOS::UI::AccessibilityRole;
using XOS::UI::AccessibilityRowId;
using XOS::UI::AccessibilityTextLine;
using XOS::UI::AccessibilityTextLineQuery;
using XOS::UI::Element;
using XOS::UI::Window;

namespace {

/**
 * @brief Convert an accessible UTF-8 label or value to its native representation.
 * @param value Text supplied by the current component.
 * @return Native string, or nil if the bytes are invalid UTF-8.
 */
NSString* ToNativeString(const std::string& value) {
    return [[NSString alloc] initWithBytes:value.data()
                                    length:value.size()
                                  encoding:NSUTF8StringEncoding];
}

/**
 * @brief Check whether a native press is meaningful for the current semantic role.
 * @param role Semantic control role.
 * @return True for buttons and checkable controls.
 */
bool CanPress(AccessibilityRole role) {
    return role == AccessibilityRole::BUTTON || role == AccessibilityRole::LINK ||
           role == AccessibilityRole::COMBO_BOX || role == AccessibilityRole::CHECK_BOX ||
           role == AccessibilityRole::RADIO_BUTTON;
}

/**
 * @brief Check whether the native client may replace a control's public text value.
 * @param role Semantic control role.
 * @return True for editable text outside password fields.
 */
bool CanSetText(AccessibilityRole role) {
    return role == AccessibilityRole::TEXT_FIELD || role == AccessibilityRole::TEXT_AREA;
}

}

/**
 * @brief Exposes one Skia control without keeping the application window or view alive.
 */
@interface NXRAccessibilityElement : NSAccessibilityElement {
@public

    /**
     * @brief Window whose current client validates accessibility queries and actions.
     */
    std::weak_ptr<Window> window_;

    /**
     * @brief Weak semantic handle that expires if the application deletes the control.
     */
    std::weak_ptr<Element> element_;

    /**
     * @brief Parent AppKit view used for screen coordinates and responder changes.
     */
    __weak NSView* parent_;

    /**
     * @brief Logical identity for wrappers representing a row of a virtual list.
     */
    std::optional<AccessibilityRowId> row_;

    /**
     * @brief Accessible parent of a row, kept alive independently of the visible wrapper cache.
     */
    NXRAccessibilityElement* list_owner_;

    /**
     * @brief Current model whose live native row handles may be reused by this list.
     */
    std::uint64_t row_generation_;

    /**
     * @brief Index-to-row lookup that releases rows once no accessibility client holds them.
     */
    NSMapTable<NSNumber*, NXRAccessibilityElement*>* rows_;
}

/**
 * @brief Read the control's current properties from the portable runtime.
 * @return Node, or an empty value after detachment or native window retirement.
 */
- (std::optional<AccessibilityNode>)ReadNode;

/**
 * @brief Resolve semantics for an accessor that may require the editable value.
 * @param query Properties requested by the native accessor.
 * @return Live node or no value for a stale control.
 */
- (std::optional<AccessibilityNode>)ReadNodeForQuery:(AccessibilityQuery)query;

/**
 * @brief Resolve one native row identity for an issued model generation.
 * @param row Logical generation and absolute index.
 * @return Current or stale native handle, suitable for an immutable array snapshot.
 */
- (NXRAccessibilityElement*)ResolveRow:(AccessibilityRowId)row;
@end

@implementation NXRAccessibilityElement

/**
 * @brief Validate ownership and resolve live properties without storing editor contents.
 * @return Current semantic node, or an empty value when the native handle is stale.
 */
- (std::optional<AccessibilityNode>)ReadNode {
    return [self ReadNodeForQuery:AccessibilityQuery::METADATA];
}

/**
 * @brief Validate ownership and resolve the requested set of live attributes.
 * @param query Properties needed by the current AppKit call.
 * @return Live semantic node, or an empty value for a stale handle.
 */
- (std::optional<AccessibilityNode>)ReadNodeForQuery:(AccessibilityQuery)query {
    const auto window  = window_.lock();
    const auto element = element_.lock();
    if (!window || !element) {
        return {};
    }
    return row_ ? window->GetAccessibilityRow(*element, *row_)
                : window->QueryAccessibilityNode(*element, query);
}

/**
 * @brief Publish only controls still belonging to the current accessible view tree.
 * @return True for a live native accessibility object.
 */
- (BOOL)isAccessibilityElement {
    return [self ReadNode].has_value();
}

/**
 * @brief Identify this control to the AppKit accessibility API.
 * @return Native role matched to the component's current semantic role.
 */
- (NSAccessibilityRole)accessibilityRole {
    const auto node = [self ReadNode];
    if (!node) {
        return NSAccessibilityUnknownRole;
    }
    if (node->list_ && node->list_->outline_) {
        return NSAccessibilityOutlineRole;
    }
    switch (node->role_) {
    case AccessibilityRole::COMBO_BOX:      return NSAccessibilityPopUpButtonRole;
    case AccessibilityRole::IMAGE:          return NSAccessibilityImageRole;
    case AccessibilityRole::SCROLL_BAR:     return NSAccessibilityScrollBarRole;
    case AccessibilityRole::SLIDER:         return NSAccessibilitySliderRole;
    case AccessibilityRole::PROGRESS_BAR:   return NSAccessibilityProgressIndicatorRole;
    case AccessibilityRole::LABEL:          return NSAccessibilityStaticTextRole;
    case AccessibilityRole::LINK:           return NSAccessibilityLinkRole;
    case AccessibilityRole::BUTTON:         return NSAccessibilityButtonRole;
    case AccessibilityRole::CHECK_BOX:      return NSAccessibilityCheckBoxRole;
    case AccessibilityRole::RADIO_BUTTON:   return NSAccessibilityRadioButtonRole;
    case AccessibilityRole::TEXT_FIELD:
    case AccessibilityRole::PASSWORD_FIELD: return NSAccessibilityTextFieldRole;
    case AccessibilityRole::TEXT_AREA:      return NSAccessibilityTextAreaRole;
    case AccessibilityRole::LIST:           return NSAccessibilityListRole;
    case AccessibilityRole::ROW:            return NSAccessibilityRowRole;
    case AccessibilityRole::NONE:           return NSAccessibilityUnknownRole;
    }
    return NSAccessibilityUnknownRole;
}

/**
 * @brief Identify private text editing without exposing the password value.
 * @return Secure text field subrole, or nil for other controls.
 */
- (NSAccessibilitySubrole)accessibilitySubrole {
    const auto node = [self ReadNode];
    return node && node->role_ == AccessibilityRole::PASSWORD_FIELD
               ? NSAccessibilitySecureTextFieldSubrole
               : nil;
}

/**
 * @brief Provide the component's current accessible name.
 * @return Native label string, or nil when no separate name exists.
 */
- (NSString*)accessibilityLabel {
    const auto node = [self ReadNode];
    return node && !node->name_.empty() ? ToNativeString(node->name_) : nil;
}

/**
 * @brief Provide a text or checked value in AppKit's expected representation.
 * @return Native string, boxed checked state, or nil without a public value.
 */
- (id)accessibilityValue {
    if (const auto node = [self ReadNodeForQuery:AccessibilityQuery::FULL]) {
        if (const auto* range = std::get_if<double>(&node->value_)) {
            return @(*range);
        }
        if (const auto* checked = std::get_if<bool>(&node->value_)) {
            return @(*checked);
        }
        if (const auto* text = std::get_if<std::string>(&node->value_)) {
            return ToNativeString(*text);
        }
    }
    return nil;
}

/**
 * @brief Report the public text length without reading the editor's contents.
 * @return Number of committed UTF-16 code units.
 */
- (NSInteger)accessibilityNumberOfCharacters {
    const auto node = [self ReadNode];
    return node && node->text_ ? static_cast<NSInteger>(node->text_->length_) : 0;
}

/**
 * @brief Report the current selection in UTF-16 document coordinates.
 * @return Selected span, or NSNotFound for an unavailable public editor.
 */
- (NSRange)accessibilitySelectedTextRange {
    const auto node = [self ReadNode];
    if (!node || !node->text_) {
        return NSMakeRange(NSNotFound, 0);
    }
    const auto [first, last] = node->text_->selection_;
    return NSMakeRange(first, last - first);
}

/**
 * @brief Forward an assistive text selection change to the live editor.
 * @param range Requested location and length in UTF-16 code units.
 */
- (void)setAccessibilitySelectedTextRange:(NSRange)range {
    const auto before  = [self ReadNode];
    const auto window  = window_.lock();
    const auto element = element_.lock();
    if (!before || !before->text_ || !window || !element || range.location == NSNotFound) {
        return;
    }
    if (window->SetAccessibilityTextSelection(*element, range.location, range.length)) {
        if (const auto after = [self ReadNode];
            after && after->text_ && before->text_->selection_ != after->text_->selection_) {
            NSAccessibilityPostNotification(self, NSAccessibilitySelectedTextChangedNotification);
        }
    }
}

/**
 * @brief Read an editable text span without encoding unrelated characters.
 * @param range Requested location and length in UTF-16 code units.
 * @return Native text, or nil when the span is unavailable.
 */
- (NSString*)accessibilityStringForRange:(NSRange)range {
    const auto window  = window_.lock();
    const auto element = element_.lock();
    if (row_ || !window || !element || range.location == NSNotFound) {
        return nil;
    }
    const auto text = window->GetAccessibilityTextRange(*element, range.location, range.length);
    return text
               ? [[NSString alloc] initWithCharacters:reinterpret_cast<const unichar*>(text->data())
                                               length:text->size()]
               : nil;
}

/**
 * @brief Convert a visible committed text range to AppKit screen coordinates.
 * @param range Requested location and length in UTF-16 code units.
 * @return Screen rectangle, or zero for an unavailable or offscreen range.
 */
- (NSRect)accessibilityFrameForRange:(NSRange)range {
    const auto window  = window_.lock();
    const auto element = element_.lock();
    auto*      parent  = parent_;
    if (row_ || !window || !element || !parent.window || range.location == NSNotFound) {
        return NSZeroRect;
    }
    if (const auto bounds =
            window->GetAccessibilityTextBounds(*element, range.location, range.length)) {
        const auto rect = NSMakeRect(bounds->x(), bounds->y(), bounds->width(), bounds->height());
        return [parent.window convertRectToScreen:[parent convertRect:rect toView:nil]];
    }
    return NSZeroRect;
}

/**
 * @brief Query a visual line through the live editor's current text layout.
 * @param query Whether to resolve a line number or a UTF-16 offset.
 * @param position Zero-based AppKit query value.
 * @return Visual line with its committed text range when available.
 */
- (std::optional<AccessibilityTextLine>)ReadTextLine:(AccessibilityTextLineQuery)query
                                            position:(NSInteger)position {
    const auto window  = window_.lock();
    const auto element = element_.lock();
    if (row_ || !window || !element || position < 0 || position == NSNotFound) {
        return {};
    }
    return window->GetAccessibilityTextLine(*element, query, static_cast<std::size_t>(position));
}

/**
 * @brief Return the visual line containing a committed UTF-16 position.
 * @param index UTF-16 position in committed text.
 * @return Zero-based visual line number, or NSNotFound for an invalid position.
 */
- (NSInteger)accessibilityLineForIndex:(NSInteger)index {
    const auto line = [self ReadTextLine:AccessibilityTextLineQuery::OFFSET position:index];
    return line ? static_cast<NSInteger>(line->number_) : NSNotFound;
}

/**
 * @brief Return the committed range represented by a visual line.
 * @param number Zero-based visual line number.
 * @return Committed UTF-16 range, or NSNotFound when the line is unavailable.
 */
- (NSRange)accessibilityRangeForLine:(NSInteger)number {
    const auto line = [self ReadTextLine:AccessibilityTextLineQuery::NUMBER position:number];
    return line ? NSMakeRange(line->first_, line->last_ - line->first_)
                : NSMakeRange(NSNotFound, 0);
}

/**
 * @brief Report the insertion point's visual line when the committed selection is collapsed.
 * @return Zero-based visual line number, or NSNotFound when there is no insertion point.
 */
- (NSInteger)accessibilityInsertionPointLineNumber {
    const auto range = self.accessibilitySelectedTextRange;
    return range.length == 0 && range.location != NSNotFound
               ? [self accessibilityLineForIndex:static_cast<NSInteger>(range.location)]
               : NSNotFound;
}

/**
 * @brief Read the committed text in the current selection only.
 * @return Native selected text, or nil when the editor is unavailable.
 */
- (NSString*)accessibilitySelectedText {
    return [self accessibilityStringForRange:self.accessibilitySelectedTextRange];
}

- (id)accessibilityMinValue {
    const auto node = [self ReadNode];
    return node && std::holds_alternative<double>(node->value_) ? @0 : nil;
}

- (id)accessibilityMaxValue {
    const auto node = [self ReadNode];
    return node && std::holds_alternative<double>(node->value_) ? @1 : nil;
}

- (BOOL)applyRangeValue:(double)value {
    const auto window  = window_.lock();
    const auto element = element_.lock();
    const auto before  = [self ReadNode];
    if (!window || !element || !before || !before->enabled_ || !IsEditableRange(before->role_) ||
        !window->SetAccessibilityRangeValue(*element, value)) {
        return NO;
    }
    if (const auto after = [self ReadNode]; after && before->value_ != after->value_) {
        NSAccessibilityPostNotification(self, NSAccessibilityValueChangedNotification);
    }
    return YES;
}

- (BOOL)adjustRangeBy:(double)delta {
    const auto  node  = [self ReadNode];
    const auto* value = node ? std::get_if<double>(&node->value_) : nullptr;
    if (!value) {
        return NO;
    }
    return [self applyRangeValue:std::clamp(*value + delta, 0., 1.)];
}

- (BOOL)accessibilityPerformIncrement {
    return [self adjustRangeBy:.01];
}

- (BOOL)accessibilityPerformDecrement {
    return [self adjustRangeBy:-.01];
}

/**
 * @brief Route a native text replacement through the editor's ordinary edit and undo path.
 * @param value Native string supplied by the accessibility client.
 */
- (void)setAccessibilityValue:(id)value {
    if ([value isKindOfClass:NSNumber.class]) {
        [self applyRangeValue:[value doubleValue]];
        return;
    }
    const auto before  = [self ReadNodeForQuery:AccessibilityQuery::FULL];
    const auto window  = window_.lock();
    const auto element = element_.lock();
    if (!before || !before->enabled_ || !CanSetText(before->role_) || !window || !element ||
        ![value isKindOfClass:NSString.class]) {
        return;
    }
    auto*          string = static_cast<NSString*>(value);
    std::u16string text(string.length, u'\0');
    if (!text.empty()) {
        [string getCharacters:reinterpret_cast<unichar*>(text.data())
                        range:NSMakeRange(0, text.size())];
    }
    if (window->PerformAccessibilityAction(*element, AccessibilityAction::SET_TEXT, text)) {
        if (const auto after = [self ReadNodeForQuery:AccessibilityQuery::FULL];
            after && before->value_ != after->value_) {
            NSAccessibilityPostNotification(self, NSAccessibilityValueChangedNotification);
        }
    }
}

/**
 * @brief Return the AppKit group containing the synthetic control.
 * @return Parent view, or nil when the element is unavailable.
 */
- (id)accessibilityParent {
    if (![self ReadNode]) {
        return nil;
    }
    return list_owner_ ? static_cast<id>(list_owner_) : parent_;
}

/**
 * @brief Return a retained native row when an assistive client has already requested it.
 * @param row Logical generation and absolute index.
 * @return Native handle that validates the model before reading or acting.
 */
- (NXRAccessibilityElement*)ResolveRow:(AccessibilityRowId)row {
    const auto node    = [self ReadNode];
    const bool current = node && node->list_ && node->list_->generation_ == row.generation_ &&
                         row.index_ < node->list_->count_;
    NSNumber* key = @(row.index_);
    if (current) {
        if (rows_ && row_generation_ != row.generation_) {
            [rows_ removeAllObjects];
        }
        if (auto* existing = [rows_ objectForKey:key]) {
            return existing;
        }
    }
    auto* result        = [[NXRAccessibilityElement alloc] init];
    result->window_     = window_;
    result->element_    = element_;
    result->parent_     = parent_;
    result->row_        = row;
    result->list_owner_ = self;
    if (current) {
        if (!rows_) {
            rows_ = [NSMapTable strongToWeakObjectsMapTable];
        }
        row_generation_ = row.generation_;
        [rows_ setObject:result forKey:key];
    }
    return result;
}

/**
 * @brief Return the number of logical rows without reading their names.
 * @return Current model count, or zero for a non-list control.
 */
- (NSInteger)accessibilityRowCount {
    const auto node = [self ReadNode];
    return node && node->list_ ? static_cast<NSInteger>(node->list_->count_) : 0;
}

/**
 * @brief Provide lazy random access to one generation of semantic rows.
 * @return Immutable row array, or nil for a non-list control.
 */
- (NSArray*)accessibilityRows {
    const auto node = [self ReadNode];
    if (!node || !node->list_) {
        return nil;
    }
    const auto list = *node->list_;
    return XOS::UI::Detail::MakeAccessibilityRows(list.count_, ^id(NSUInteger index) {
      return [self ResolveRow:AccessibilityRowId{list.generation_, index}];
    });
}

/**
 * @brief Expose list rows to clients using native child navigation.
 * @return Current logical row array, or nil for a leaf.
 */
- (NSArray*)accessibilityChildren {
    return self.accessibilityRows;
}

/**
 * @brief Enumerate rows within the list viewport and ancestor clips.
 * @return Only the rows visible in the current rendered scene.
 */
- (NSArray*)accessibilityVisibleRows {
    const auto node = [self ReadNode];
    if (!node || !node->list_) {
        return nil;
    }
    const auto& list = *node->list_;
    auto* visible    = [NSMutableArray arrayWithCapacity:list.visible_end_ - list.visible_begin_];
    for (auto index = list.visible_begin_; index < list.visible_end_; ++index) {
        auto* row = [self ResolveRow:AccessibilityRowId{list.generation_, index}];
        if (!NSIsEmptyRect(row.accessibilityFrame)) {
            [visible addObject:row];
        }
    }
    return visible;
}

/**
 * @brief Publish the same clipped rows to clients navigating visible children.
 * @return Visible semantic rows, or nil for a leaf.
 */
- (NSArray*)accessibilityVisibleChildren {
    return self.accessibilityVisibleRows;
}

/**
 * @brief Identify a row by its position in the logical model.
 * @return Absolute row index, or NSNotFound for an expired or non-row handle.
 */
- (NSInteger)accessibilityIndex {
    return row_ && [self ReadNode] ? static_cast<NSInteger>(row_->index_) : NSNotFound;
}

/**
 * @brief Resolve an accessible child's index without scanning the logical row array.
 * @param child Candidate child wrapper.
 * @return Absolute index, or NSNotFound when the child is outside this list.
 */
- (NSUInteger)accessibilityIndexOfChild:(id)child {
    if ([child isKindOfClass:NXRAccessibilityElement.class]) {
        auto* candidate = static_cast<NXRAccessibilityElement*>(child);
        if (candidate->list_owner_ == self) {
            return candidate.accessibilityIndex;
        }
    }
    return NSNotFound;
}

/**
 * @brief Reveal an offscreen row through AppKit's native custom action API.
 * @return One reveal action for an enabled offscreen row, or nil.
 */
- (NSArray<NSAccessibilityCustomAction*>*)accessibilityCustomActions {
    const auto node = [self ReadNode];
    if (!row_ || !node || !node->enabled_ || !node->bounds_.isEmpty()) {
        return nil;
    }
    auto* reveal = [[NSAccessibilityCustomAction alloc]
        initWithName:NSLocalizedString(@"Scroll to Row", @"Reveal an offscreen virtual list row")
             handler:^BOOL {
               const auto window = self->window_.lock();
               const auto list   = self->element_.lock();
               return window && list &&
                      window->PerformAccessibilityRowAction(
                          *list, *self->row_, AccessibilityAction::SCROLL_TO_VISIBLE);
             }];
    return @[ reveal ];
}

/**
 * @brief Convert the host's clipped top-left rectangle to AppKit screen coordinates.
 * @return Current frame in logical screen points, or zero for a stale element.
 */
- (NSRect)accessibilityFrame {
    auto* parent = parent_;
    if (const auto node = [self ReadNode]; node && parent.window) {
        const auto& bounds = node->bounds_;
        if (bounds.isEmpty()) {
            return NSZeroRect;
        }
        const auto rect = NSMakeRect(bounds.x(), bounds.y(), bounds.width(), bounds.height());
        return [parent.window convertRectToScreen:[parent convertRect:rect toView:nil]];
    }
    return NSZeroRect;
}

/**
 * @brief Report whether the semantic control can currently interact.
 * @return True for an active, enabled control.
 */
- (BOOL)isAccessibilityEnabled {
    const auto node = [self ReadNode];
    return node && node->enabled_;
}

/**
 * @brief Report the actual keyboard target in the native drawing view.
 * @return True when both the native responder and logical element have focus.
 */
- (BOOL)isAccessibilityFocused {
    const auto node   = [self ReadNode];
    auto*      parent = parent_;
    return node && node->focused_ && parent && parent.window.firstResponder == parent;
}

/**
 * @brief Give native and logical keyboard focus to an accessible editing control.
 * @param focused True when the accessibility client requests focus.
 */
- (void)setAccessibilityFocused:(BOOL)focused {
    const auto window  = window_.lock();
    const auto element = element_.lock();
    auto*      parent  = parent_;
    if (focused && window && element && parent.window &&
        window->PerformAccessibilityAction(*element, AccessibilityAction::FOCUS)) {
        [parent.window makeFirstResponder:parent];
    }
}

- (BOOL)isAccessibilityExpanded {
    const auto node = [self ReadNode];
    return node && (node->role_ == AccessibilityRole::COMBO_BOX || node->row_expandable_) &&
           node->expanded_;
}

- (NSInteger)accessibilityDisclosureLevel {
    const auto node = [self ReadNode];
    return node ? node->row_level_.value_or(0) : 0;
}

- (BOOL)isAccessibilityDisclosed {
    const auto node = [self ReadNode];
    return node && node->row_expandable_ && node->expanded_;
}

- (void)setAccessibilityDisclosed:(BOOL)disclosed {
    if (row_) {
        [self setAccessibilityExpanded:disclosed];
    }
}

- (void)setAccessibilityExpanded:(BOOL)expanded {
    const auto window  = window_.lock();
    const auto element = element_.lock();
    if (!window || !element) {
        return;
    }
    const auto action = expanded ? AccessibilityAction::EXPAND : AccessibilityAction::COLLAPSE;
    if (row_) {
        static_cast<void>(window->PerformAccessibilityRowAction(*element, *row_, action));
    } else {
        static_cast<void>(window->PerformAccessibilityAction(*element, action));
    }
}

/**
 * @brief Expose press and keyboard focus only where the component can handle them.
 * @param selector Requested native accessibility accessor or action.
 * @return True for a supported accessibility operation.
 */
- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector {
    if (selector == @selector(isAccessibilityExpanded) || selector == @selector
                                                              (setAccessibilityExpanded:)) {
        const auto node = [self ReadNode];
        return node && (node->role_ == AccessibilityRole::COMBO_BOX || node->row_expandable_) &&
               (selector == @selector(isAccessibilityExpanded) || node->enabled_);
    }
    if (selector == @selector(accessibilityDisclosureLevel) ||
        selector == @selector(isAccessibilityDisclosed) ||
        selector == @selector(setAccessibilityDisclosed:)) {
        const auto node = [self ReadNode];
        if (!node || !node->row_level_) {
            return NO;
        }
        return selector == @selector(accessibilityDisclosureLevel) ||
               (node->row_expandable_ &&
                (selector == @selector(isAccessibilityDisclosed) || node->enabled_));
    }
    if (selector == @selector(setAccessibilityValue:)) {
        const auto node = [self ReadNode];
        return node && node->enabled_ &&
               ((CanSetText(node->role_) && node->focusable_) || IsEditableRange(node->role_));
    }
    if (selector == @selector(accessibilityPerformIncrement) ||
        selector == @selector(accessibilityPerformDecrement)) {
        const auto node = [self ReadNode];
        return node && node->enabled_ && IsEditableRange(node->role_);
    }
    if (selector == @selector(accessibilityMinValue) || selector == @selector
                                                            (accessibilityMaxValue)) {
        const auto node = [self ReadNode];
        return node && std::holds_alternative<double>(node->value_);
    }
    if (selector == @selector(setAccessibilitySelectedText:) ||
        selector == @selector(setAccessibilityInsertionPointLineNumber:)) {
        return NO;
    }
    if (selector == @selector(setAccessibilitySelectedTextRange:)) {
        const auto node = [self ReadNode];
        return node && node->enabled_ && node->text_.has_value();
    }
    if (selector == @selector(accessibilityNumberOfCharacters) ||
        selector == @selector(accessibilitySelectedTextRange) ||
        selector == @selector(accessibilitySelectedText) ||
        selector == @selector(accessibilityStringForRange:) ||
        selector == @selector(accessibilityFrameForRange:) ||
        selector == @selector(accessibilityLineForIndex:) ||
        selector == @selector(accessibilityRangeForLine:) ||
        selector == @selector(accessibilityInsertionPointLineNumber)) {
        const auto node = [self ReadNode];
        return node && node->text_.has_value();
    }
    if (selector == @selector(accessibilityPerformPress) || selector == @selector
                                                                (setAccessibilityFocused:)) {
        const auto node = [self ReadNode];
        return node && node->enabled_ &&
               (selector == @selector(accessibilityPerformPress)
                    ? CanPress(node->role_) || node->row_pressable_
                    : node->focusable_ && !row_);
    }
    return [super isAccessibilitySelectorAllowed:selector];
}

/**
 * @brief Activate the control through the same action used by keyboard and pointer input.
 * @return True when the live component handled the press.
 */
- (BOOL)accessibilityPerformPress {
    const auto before  = [self ReadNode];
    const auto window  = window_.lock();
    const auto element = element_.lock();
    if (row_) {
        return before && before->enabled_ && before->row_pressable_ && window && element &&
               window->PerformAccessibilityRowAction(*element, *row_, AccessibilityAction::PRESS);
    }
    if (!before || !CanPress(before->role_) || !window || !element ||
        !window->PerformAccessibilityAction(*element, AccessibilityAction::PRESS)) {
        return NO;
    }
    if (const auto after = [self ReadNode]; after && before->value_ != after->value_) {
        NSAccessibilityPostNotification(self, NSAccessibilityValueChangedNotification);
    }
    return YES;
}

@end

namespace XOS::UI::Detail {

/**
 * @brief Map live semantic controls to retained native objects in reading order.
 * @param window Borrowed window supplying semantic children.
 * @param parent AppKit view anchoring those children.
 * @return Array of native wrappers retained for child enumeration.
 */
NSArray* AppKitAccessibility::GetChildren(Window& window, NSView* parent) {
    const auto controls = window.GetAccessibleElements();
    auto*      children = [NSMutableArray arrayWithCapacity:controls.size()];
    for (const auto& control : controls) {
        [children addObject:GetElement(window, parent, control)];
    }
    return children;
}

/**
 * @brief Resolve the native wrapper for the window's focused semantic control.
 * @param window Borrowed window supplying focus.
 * @param parent AppKit view anchoring the focused control.
 * @return Native wrapper when the drawing view has keyboard focus.
 */
id AppKitAccessibility::GetFocus(Window& window, NSView* parent) {
    if (parent.window.firstResponder == parent) {
        if (const auto element = window.GetAccessibleFocus()) {
            return GetElement(window, parent, element);
        }
    }
    return nil;
}

/**
 * @brief Hit test the scene directly without materializing the accessibility tree.
 * @param window Borrowed window supplying semantic children.
 * @param parent AppKit view anchoring those children.
 * @param point Logical point in the flipped drawing view.
 * @return Last painted matching control, or nil.
 */
id AppKitAccessibility::HitTest(Window& window, NSView* parent, NSPoint point) {
    const auto hit = window.HitTestAccessibility(
        SkPoint::Make(static_cast<float>(point.x), static_cast<float>(point.y)));
    if (!hit.element_) {
        return nil;
    }
    auto* element = static_cast<NXRAccessibilityElement*>(GetElement(window, parent, hit.element_));
    return hit.row_ ? [element ResolveRow:*hit.row_] : element;
}

/**
 * @brief Keep the wrapper stable while the same C++ element stays in the native tree.
 * @param window Borrowed window used to validate the control at each access.
 * @param parent AppKit view owning the accessibility group.
 * @param element Current control whose weak identity verifies cache hits.
 * @return Native accessibility object reused while a client retains it.
 */
NSAccessibilityElement* AppKitAccessibility::GetElement(
    Window&                         window,
    NSView*                         parent,
    const std::shared_ptr<Element>& element) {
    auto* key      = [NSValue valueWithPointer:element.get()];
    auto* existing = static_cast<NXRAccessibilityElement*>([elements_ objectForKey:key]);
    if (existing && existing->element_.lock() == element) {
        return existing;
    }
    if (!elements_) {
        elements_ = [NSMapTable strongToWeakObjectsMapTable];
    }
    auto* wrapper     = [[NXRAccessibilityElement alloc] init];
    wrapper->window_  = window.weak_from_this();
    wrapper->element_ = element;
    wrapper->parent_  = parent;
    [elements_ setObject:wrapper forKey:key];
    return wrapper;
}

}
