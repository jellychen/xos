/**
 * @file appkit-window.mm
 * @brief Connects AppKit input and Core Animation presentation to a desktop window.
 */

#include "appkit-window.h"

#include "appkit-accessibility.h"
#include "appkit-clipboard.h"
#include "appkit-raster-renderer.h"
#include "borderless-window.h"
#if defined(NXR_UI_APPKIT_METAL)
#include "metal-renderer.h"
#endif
#include "tool-panel.h"

#include "../../key-event.h"
#include "../../pointer-event.h"
#include "../../text-input-event.h"
#include "../../text-input-state.h"
#include "../../window-options.h"

#include "common/functional/scope-exit.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

using XOS::UI::PointerEvent;
using XOS::UI::Detail::AppKitAccessibility;
using XOS::UI::Detail::AppKitWindow;

using XOS::UI::MakeTextCommand;
using XOS::UI::TextCommand;
using XOS::UI::TextInputEvent;
using XOS::UI::TextInputQuery;
using XOS::UI::TextInputState;

namespace {

/**
 * @brief Read the UTF-16 code units used by AppKit composition.
 * @param input NSString or NSAttributedString provided by NSTextInputClient.
 * @return Portable text representation.
 */
std::u16string CopyString(id input) {
    NSString*      string = [input isKindOfClass:NSAttributedString.class] ? [input string] : input;
    std::u16string result(string.length, u'\0');
    if (!result.empty()) {
        [string getCharacters:reinterpret_cast<unichar*>(result.data())
                        range:NSMakeRange(0, string.length)];
    }
    return result;
}

/**
 * @brief Locate the committed text replaced by the native preedit.
 * @param state Committed text and active composition state.
 * @return Ordered, bounded replacement endpoints in committed UTF-16 coordinates.
 */
std::pair<std::size_t, std::size_t> GetMarkedReplacement(const TextInputState& state) {
    const auto range = state.marked_replacement_.value_or(
        std::pair(std::min(state.anchor_, state.caret_), std::max(state.anchor_, state.caret_)));
    const auto length = state.GetTextLength();
    const auto first  = std::min(range.first, length);
    return {first, std::clamp(range.second, first, length)};
}

/**
 * @brief Convert an AppKit replacement range to committed editor coordinates.
 * @param range Range from AppKit, in displayed UTF-16 text.
 * @param state Current committed and preedit state.
 * @return Replacement range or no value to use the current selection.
 */
std::optional<std::pair<std::size_t, std::size_t>> GetReplacement(
    NSRange               range,
    const TextInputState& state) {
    if (range.location == NSNotFound || state.password_) {
        return {};
    }
    const auto [first, last] = GetMarkedReplacement(state);
    const auto markedLength  = state.GetMarkedLength();
    const auto displaySize =
        state.GetTextLength() - (markedLength == 0 ? 0 : last - first) + markedLength;
    const auto begin = std::min<std::size_t>(range.location, displaySize);
    const auto end   = begin + std::min<std::size_t>(range.length, displaySize - begin);
    if (markedLength == 0) {
        return std::pair(begin, end);
    }
    const auto markEnd = first + markedLength;
    if (end <= first) {
        return std::pair(begin, end);
    }
    if (begin >= markEnd) {
        return std::pair(last + begin - markEnd, last + end - markEnd);
    }
    return std::pair(std::min(begin, first), last + (end > markEnd ? end - markEnd : 0));
}

/**
 * @brief Translate a Cocoa command selector to a portable editing action.
 * @param selector Command produced by AppKit's responder input system.
 * @return Command and whether it modifies the selection.
 */
std::optional<std::pair<TextCommand, bool>> GetCommand(SEL selector) {
    const std::string_view                             command(sel_getName(selector));
    constexpr std::pair<std::string_view, TextCommand> kCommands[]{
        {             "moveLeft",                 TextCommand::LEFT},
        {         "moveBackward",                 TextCommand::LEFT},
        {            "moveRight",                TextCommand::RIGHT},
        {          "moveForward",                TextCommand::RIGHT},
        {         "moveWordLeft",  TextCommand::PREVIOUS_WORD_START},
        {     "moveWordBackward",  TextCommand::PREVIOUS_WORD_START},
        {        "moveWordRight",        TextCommand::NEXT_WORD_END},
        {      "moveWordForward",        TextCommand::NEXT_WORD_END},
        {               "moveUp",                   TextCommand::UP},
        {             "moveDown",                 TextCommand::DOWN},
        {"moveToBeginningOfLine",                 TextCommand::HOME},
        {      "moveToEndOfLine",                  TextCommand::END},
        {       "deleteBackward",            TextCommand::BACKSPACE},
        {        "deleteForward",       TextCommand::DELETE_FORWARD},
        {   "deleteWordBackward", TextCommand::DELETE_WORD_BACKWARD},
        {    "deleteWordForward",  TextCommand::DELETE_WORD_FORWARD},
        {        "insertNewline",                TextCommand::ENTER},
        {      "insertLineBreak",                TextCommand::ENTER},
        {      "cancelOperation",               TextCommand::ESCAPE},
        {            "insertTab",                  TextCommand::TAB},
        {        "insertBacktab",                  TextCommand::TAB},
        {            "selectAll",           TextCommand::SELECT_ALL},
        {                 "copy",                 TextCommand::COPY},
        {                  "cut",                  TextCommand::CUT},
        {                "paste",                TextCommand::PASTE},
        {                 "undo",                 TextCommand::UNDO},
        {                 "redo",                 TextCommand::REDO},
    };
    const auto                 base    = command.substr(0, command.find(':'));
    constexpr std::string_view kModify = "AndModifySelection";
    const bool                 extend  = base.ends_with(kModify) || base == "insertBacktab";
    const auto name = base.ends_with(kModify) ? base.substr(0, base.size() - kModify.size()) : base;
    for (const auto& [key, action] : kCommands) {
        if (key == name) {
            return std::pair(action, extend);
        }
    }
    return {};
}

/**
 * @brief Map focus and navigation keys for controls without an active text input context.
 * @param keyCode AppKit virtual key code.
 * @return Portable action or no value for unrelated keys.
 */
std::optional<TextCommand> GetControlCommand(unsigned short keyCode) {
    switch (keyCode) {
    case kVK_Delete:           return TextCommand::BACKSPACE;
    case kVK_ForwardDelete:    return TextCommand::DELETE_FORWARD;
    case kVK_LeftArrow:        return TextCommand::LEFT;
    case kVK_RightArrow:       return TextCommand::RIGHT;
    case kVK_UpArrow:          return TextCommand::UP;
    case kVK_DownArrow:        return TextCommand::DOWN;
    case kVK_Home:             return TextCommand::HOME;
    case kVK_End:              return TextCommand::END;
    case kVK_Escape:           return TextCommand::ESCAPE;
    case kVK_Tab:              return TextCommand::TAB;
    case kVK_Space:            return TextCommand::ACTIVATE;
    case kVK_Return:
    case kVK_ANSI_KeypadEnter: return TextCommand::ENTER;
    }
    return {};
}

}

/**
 * @brief Owns the layer and forwards AppKit input and lifecycle events.
 */
@interface NXRDesktopView : NSView <NXRResizeDelegate, NSTextInputClient, NSDraggingDestination> {
@public

    /**
     * @brief Borrowed backend, cleared before closing the native window.
     */
    AppKitWindow* owner_;

    /**
     * @brief True between AppKit live resize callbacks, while content tracks the window edges.
     */
    BOOL live_resize_;

    /**
     * @brief Opt-in client title bar and the window-local grip of an authorized move.
     * @details No grip is stored for client gestures such as dragging a document tab.
     */
    BOOL client_drag_regions_only_;

    /**
     * @brief Pointer offset captured for a window move, empty while the client handles the drag.
     */
    std::optional<NSPoint> move_grip_;

    /**
     * @brief Ignore synthetic tracking-area refreshes during a captured primary drag.
     */
    BOOL client_press_;

    /**
     * @brief Requested title bar center for the three native window controls, in points.
     */
    CGFloat button_center_;

    /**
     * @brief Guards against recursive title bar layout while native button frames are adjusted.
     */
    BOOL aligning_buttons_;

    /**
     * @brief Whether a deferred layout still needs to reposition the window buttons.
     */
    BOOL alignment_pending_;

    /**
     * @brief Native wrappers allocated when an accessibility client first inspects this view.
     */
    std::unique_ptr<AppKitAccessibility> accessibility_;

    /**
     * @brief Focus session for the current AppKit key-interpretation batch, if any.
     */
    std::optional<std::uint64_t> interpreting_session_;

    /**
     * @brief True while a Core Video callback is queued for delivery on the main thread.
     */
    std::atomic<bool> tick_queued_;

    /**
     * @brief Tracks cursor entry and exit only within the visible AppKit content view.
     */
    NSTrackingArea* cursor_tracking_;
}

/**
 * @brief Convert an AppKit mouse event to a window-local event.
 * @param event Native event valid for this dispatch.
 * @param type Portable mouse action.
 */
- (void)Forward:(NSEvent*)event type:(PointerEvent::Type)type;

/**
 * @brief Relay a display-link callback to the backend.
 * @param link Display link invoking this selector.
 */
- (void)DisplayTick:(CADisplayLink*)link;
@end

@implementation NXRDesktopView

- (void)nxrFullscreenTransition:(BOOL)active {
    live_resize_ = NO;
    if (owner_) {
        owner_->OnFullscreenTransition(active);
    }
}

- (void)windowWillEnterFullScreen:(NSNotification*)notification {
    [self nxrFullscreenTransition:YES];
}

- (void)windowWillExitFullScreen:(NSNotification*)notification {
    [self nxrFullscreenTransition:YES];
}

- (void)windowDidEnterFullScreen:(NSNotification*)notification {
    [self nxrFullscreenTransition:NO];
}

- (void)windowDidExitFullScreen:(NSNotification*)notification {
    [self nxrFullscreenTransition:NO];
}

- (void)windowDidFailToEnterFullScreen:(NSWindow*)window {
    [self nxrFullscreenTransition:NO];
}

- (void)windowDidFailToExitFullScreen:(NSWindow*)window {
    [self nxrFullscreenTransition:NO];
}

- (void)windowWillStartLiveResize:(NSNotification*)notification {
    [self nxrBeginLiveResizeWithEvent:NSApp.currentEvent];
}

- (void)nxrBeginLiveResizeWithEvent:(NSEvent*)event {
    /*
     * Title-bar double clicks and animated zoom can also bracket frame changes
     * with live-resize notifications. Only a mouse drag may defer native frames.
     */
    live_resize_ = event.window == self.window &&
                   (event.type == NSEventTypeLeftMouseDragged ||
                    (event.type == NSEventTypeLeftMouseDown && event.clickCount == 1));
}

- (BOOL)nxrQueueLiveFrame:(NSRect)frame {
    /*
     * Some tracking loops start with an AppKit event before the first drag.
     */
    if (!live_resize_ && self.inLiveResize &&
        NSApp.currentEvent.type == NSEventTypeLeftMouseDragged) {
        [self nxrBeginLiveResizeWithEvent:NSApp.currentEvent];
    }
    return live_resize_ && owner_ && owner_->QueueLiveFrame(frame);
}

- (void)windowDidEndLiveResize:(NSNotification*)notification {
    live_resize_ = NO;
    if (owner_) {
        owner_->EndLiveResize();
    }
}

/**
 * @brief Expose the drawing view as the native group for Skia and embedded controls.
 * @return True while the view belongs to a live window.
 */
- (BOOL)isAccessibilityElement {
    return owner_ && !owner_->IsClosed();
}

/**
 * @brief Describe the view's structural accessibility role.
 * @return AppKit group role.
 */
- (NSAccessibilityRole)accessibilityRole {
    return NSAccessibilityGroupRole;
}

/**
 * @brief Enumerate Skia controls alongside any existing AppKit subview accessibility children.
 * @return Live native and synthetic children.
 */
- (NSArray*)accessibilityChildren {
    NSArray* nativeChildren = [super accessibilityChildren] ?: @[];
    if (!owner_) {
        return nativeChildren;
    }
    if (!accessibility_) {
        accessibility_ = std::make_unique<AppKitAccessibility>();
    }
    return
        [accessibility_->GetChildren(*owner_, self) arrayByAddingObjectsFromArray:nativeChildren];
}

/**
 * @brief Locate a keyboard-focused control in the Skia tree or a native subview.
 * @return Focused accessibility object, or the result of AppKit's normal focus lookup.
 */
- (id)accessibilityFocusedUIElement {
    if (owner_ && self.window.firstResponder == self) {
        if (!accessibility_) {
            accessibility_ = std::make_unique<AppKitAccessibility>();
        }
        if (id focused = accessibility_->GetFocus(*owner_, self)) {
            return focused;
        }
    }
    return [super accessibilityFocusedUIElement];
}

/**
 * @brief Prefer native subviews under the point and then test the drawn controls.
 * @param point Coordinate in the AppKit accessibility screen space.
 * @return Native or synthetic accessibility object at the point.
 */
- (id)accessibilityHitTest:(NSPoint)point {
    if (!owner_) {
        return [super accessibilityHitTest:point];
    }
    auto* window = self.window;
    if (!window || owner_->IsClosed() || owner_->IsInputBlocked()) {
        return nil;
    }
    const auto windowPoint =
        [window convertRectFromScreen:NSMakeRect(point.x, point.y, 0, 0)].origin;
    const auto local = [self convertPoint:windowPoint fromView:nil];
    if (!NSPointInRect(local, self.bounds)) {
        return nil;
    }
    for (NSView* child in [self.subviews reverseObjectEnumerator]) {
        if (!child.hidden && NSPointInRect(local, child.frame)) {
            if (id native = [child accessibilityHitTest:point]; native && native != self) {
                return native;
            }
        }
    }
    if (!accessibility_) {
        accessibility_ = std::make_unique<AppKitAccessibility>();
    }
    return accessibility_->HitTest(*owner_, self, local) ?: self;
}

/**
 * @brief Use the native layer update callback for the Skia backing.
 * @return YES to update the layer directly.
 */
- (BOOL)wantsUpdateLayer {
    return YES;
}

/**
 * @brief Lay out and paint the frame selected by the display or geometry scheduler.
 */
- (void)updateLayer {
    if (owner_) {
        owner_->OnPaint();
    }
}

/**
 * @brief Follow the owning window's light, dark or contrast appearance.
 */
- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    if (owner_) {
        owner_->OnAppearanceChanged();
    }
}

/**
 * @brief Refresh appearance for changes that may keep the same color scheme.
 * @param notification System color or accessibility display notification.
 */
- (void)systemColorsChanged:(NSNotification*)notification {
    static_cast<void>(notification);
    if (owner_) {
        owner_->OnAppearanceChanged();
    }
}

/**
 * @brief Use a top-left origin for view-local mouse coordinates.
 * @return YES to flip AppKit's view coordinates.
 */
- (BOOL)isFlipped {
    return YES;
}

/**
 * @brief Receive mouse movement and scroll events as the first responder.
 * @return YES while active.
 */
- (BOOL)acceptsFirstResponder {
    return YES;
}

/**
 * @brief Immediately accept a click which activates the window.
 * @param event Native click event.
 * @return YES to deliver the activating click.
 */
- (BOOL)acceptsFirstMouse:(NSEvent*)event {
    return YES;
}

/**
 * @brief Offer non-editing shortcuts, including Space press and release, to the focused scene.
 * @param event Native keyboard packet before text interpretation.
 * @return Whether the scene consumed the packet.
 */
- (BOOL)ForwardShortcut:(NSEvent*)event {
    NSString* letters = event.charactersIgnoringModifiers.lowercaseString;

    /*
     * Control can produce an empty or non-printing character even for the
     * equals key. Preserve printable mappings from other keyboard layouts.
     */
    const bool controlEquals =
        (event.modifierFlags & NSEventModifierFlagControl) &&
        (event.keyCode == kVK_ANSI_Equal || event.keyCode == kVK_ANSI_KeypadEquals) &&
        (!letters.length || [letters characterAtIndex:0] < 32 || [letters isEqualToString:@"+"]);
    if (letters.length != 1 && !controlEquals) {
        return NO;
    }

    /*
     * Editors use interpretKeyEvents. Give non-text tools first refusal of navigation
     * and numeric input before falling back to GetControlCommand below.
     */
    std::uint32_t symbol = controlEquals ? '=' : [letters characterAtIndex:0];
    switch (event.keyCode) {
    case kVK_Return:
    case kVK_ANSI_KeypadEnter: symbol = 13; break;
    case kVK_Delete:           symbol = 8; break;
    case kVK_ForwardDelete:    symbol = 0xffff; break;
    case kVK_Tab:              symbol = 9; break;
    default:                   break;
    }
    if (symbol != 13 && symbol != 8 && symbol != 9 && symbol != 0xffff &&
        symbol != NSUpArrowFunctionKey && symbol != NSDownArrowFunctionKey &&
        symbol != NSLeftArrowFunctionKey && symbol != NSRightArrowFunctionKey && symbol != '-' &&
        symbol != ',' && symbol != '=' && symbol != '/' &&
        !((event.modifierFlags & NSEventModifierFlagShift) &&
          (symbol == '!' || symbol == '@' || symbol == '#' || symbol == '$')) &&
        symbol != NSF2FunctionKey && symbol != 27 && symbol != ' ' && symbol != '.' &&
        symbol != NSHomeFunctionKey && symbol != NSPageUpFunctionKey &&
        symbol != NSPageDownFunctionKey && (symbol < '0' || symbol > '9') &&
        (symbol < 'a' || symbol > 'z')) {
        return NO;
    }
    return owner_->ForwardKeyInput(
        {.code_    = event.keyCode,
         .symbol_  = symbol == NSF2FunctionKey         ? 0xffbfu
                     : symbol == NSPageUpFunctionKey   ? 0xff55u
                     : symbol == NSPageDownFunctionKey ? 0xff56u
                                                       : symbol,
         .pressed_ = event.type == NSEventTypeKeyDown,
         .shift_   = (event.modifierFlags & NSEventModifierFlagShift) != 0,
         .control_ = (event.modifierFlags & NSEventModifierFlagControl) != 0,
         .alt_     = (event.modifierFlags & NSEventModifierFlagOption) != 0,
         .super_   = (event.modifierFlags & NSEventModifierFlagCommand) != 0});
}

/**
 * @brief Forward independent modifier transitions for held tools without consuming text input.
 */
- (void)flagsChanged:(NSEvent*)event {
    if (owner_ && (event.keyCode == 56 || event.keyCode == 60)) {
        const bool shift = (event.modifierFlags & NSEventModifierFlagShift) != 0;
        if ((!shift || !owner_->GetEditorState().enabled_) &&
            owner_->ForwardKeyInput(
                {.code_    = event.keyCode,
                 .symbol_  = event.keyCode == 56 ? 0xffe1u : 0xffe2u,
                 .pressed_ = shift,
                 .shift_   = shift,
                 .control_ = (event.modifierFlags & NSEventModifierFlagControl) != 0,
                 .alt_     = (event.modifierFlags & NSEventModifierFlagOption) != 0,
                 .super_   = (event.modifierFlags & NSEventModifierFlagCommand) != 0})) {
            return;
        }
    }
    [super flagsChanged:event];
}

/**
 * @brief Release held shortcuts without interfering with AppKit text composition.
 * @param event Native key release.
 */
- (void)keyUp:(NSEvent*)event {
    if (!owner_ || owner_->GetEditorState().enabled_ || ![self ForwardShortcut:event]) {
        [super keyUp:event];
    }
}

/**
 * @brief Run AppKit text interpretation and keyboard navigation.
 * @param event Native key event.
 */
- (void)keyDown:(NSEvent*)event {
    if (!owner_) {
        return;
    }
    const auto previousSession = std::exchange(interpreting_session_, std::nullopt);
    const XOS::Common::ScopeExit restore(
        [self, previousSession]() noexcept { self->interpreting_session_ = previousSession; });
    const auto state = owner_->GetEditorState();
    const bool shift = (event.modifierFlags & NSEventModifierFlagShift) != 0;
    if (event.keyCode == kVK_Tab && (event.modifierFlags & NSEventModifierFlagControl) &&
        owner_->ForwardKeyInput(
            {.code_    = event.keyCode,
             .symbol_  = 0xff09,
             .pressed_ = true,
             .shift_   = shift,
             .control_ = true})) {
        return;
    }
    if (event.modifierFlags & NSEventModifierFlagCommand) {
        NSString* letters = event.charactersIgnoringModifiers.lowercaseString;
        if (letters.length == 1 &&
            owner_->ForwardKeyInput(
                {.code_    = event.keyCode,
                 .symbol_  = [letters characterAtIndex:0],
                 .pressed_ = true,
                 .shift_   = shift,
                 .control_ = (event.modifierFlags & NSEventModifierFlagControl) != 0,
                 .alt_     = (event.modifierFlags & NSEventModifierFlagOption) != 0,
                 .super_   = true})) {
            return;
        }
        if ([letters isEqualToString:@"c"] &&
            owner_->ForwardTextInput(MakeTextCommand(TextCommand::COPY))) {
            return;
        }
        if ([letters isEqualToString:@"x"] &&
            owner_->ForwardTextInput(MakeTextCommand(TextCommand::CUT))) {
            return;
        }
        if ([letters isEqualToString:@"v"] &&
            owner_->ForwardTextInput(MakeTextCommand(TextCommand::PASTE))) {
            return;
        }
        if ([letters isEqualToString:@"a"] &&
            owner_->ForwardTextInput(MakeTextCommand(TextCommand::SELECT_ALL))) {
            return;
        }
        if ([letters isEqualToString:@"z"] && owner_->ForwardTextInput(MakeTextCommand(
                                                  shift ? TextCommand::REDO : TextCommand::UNDO))) {
            return;
        }
    }
    if (state.enabled_) {
        interpreting_session_ = state.focus_session_;
        [self interpretKeyEvents:@[ event ]];
        return;
    }
    constexpr auto kSystemModifiers =
        NSEventModifierFlagCommand | NSEventModifierFlagOption | NSEventModifierFlagControl;

    /*
     * Text input and Command chords have already been handled. Offer physical Control
     * and Option gestures to the viewport and let AppKit resolve unclaimed shortcuts.
     */
    const auto modifiers = event.modifierFlags & kSystemModifiers;
    if ((modifiers == NSEventModifierFlagOption || modifiers == NSEventModifierFlagControl) &&
        [self ForwardShortcut:event]) {
        return;
    }
    if (!(event.modifierFlags & kSystemModifiers)) {
        if ([self ForwardShortcut:event]) {
            return;
        }
        if (const auto command = GetControlCommand(event.keyCode);
            command && owner_->ForwardTextInput(MakeTextCommand(*command, shift))) {
            return;
        }
    }
    [super keyDown:event];
}

/**
 * @brief Forward an AppKit editing command to the focused control.
 * @param selector Responder selector produced by text interpretation.
 */
- (void)doCommandBySelector:(SEL)selector {
    if (owner_) {
        if (const auto command = GetCommand(selector)) {
            if (owner_->ForwardTextInput(MakeTextCommand(command->first, command->second))) {
                return;
            }
        }
    }
    [super doCommandBySelector:selector];
}

/**
 * @brief Handle the AppKit Edit menu's Copy action.
 * @param sender Menu item or system action source.
 */
- (void)copy:(id)sender {
    static_cast<void>(sender);
    if (owner_) {
        owner_->ForwardTextInput(MakeTextCommand(TextCommand::COPY));
    }
}

/**
 * @brief Handle the AppKit Edit menu's Cut action.
 * @param sender Menu item or system action source.
 */
- (void)cut:(id)sender {
    static_cast<void>(sender);
    if (owner_) {
        owner_->ForwardTextInput(MakeTextCommand(TextCommand::CUT));
    }
}

/**
 * @brief Handle the AppKit Edit menu's Paste action.
 * @param sender Menu item or system action source.
 */
- (void)paste:(id)sender {
    static_cast<void>(sender);
    if (owner_) {
        owner_->ForwardTextInput(MakeTextCommand(TextCommand::PASTE));
    }
}

/**
 * @brief Commit native text or an input method candidate.
 * @param input NSString or attributed string supplied by AppKit.
 * @param replacementRange Optional replacement in displayed UTF-16 coordinates.
 */
- (void)insertText:(id)input replacementRange:(NSRange)replacementRange {
    const auto state = owner_ ? owner_->GetEditorState() : TextInputState{};
    if (state.enabled_) {
        TextInputEvent event;
        event.type_        = TextInputEvent::Type::COMMIT;
        event.text_        = CopyString(input);
        event.replacement_ = GetReplacement(replacementRange, state);
        owner_->ForwardTextInput(event);
    }
}

/**
 * @brief Update the visible input method preedit.
 * @param input NSString or attributed preedit.
 * @param selectedRange Selection within the new preedit.
 * @param replacementRange Optional replacement in displayed text.
 */
- (void)setMarkedText:(id)input
        selectedRange:(NSRange)selectedRange
     replacementRange:(NSRange)replacementRange {
    const auto state = owner_ ? owner_->GetEditorState() : TextInputState{};
    if (state.enabled_) {
        TextInputEvent event;
        event.type_       = TextInputEvent::Type::MARK;
        event.text_       = CopyString(input);
        event.mark_start_ = std::min<std::size_t>(event.text_.size(), selectedRange.location);
        event.mark_end_ =
            event.mark_start_ +
            std::min<std::size_t>(selectedRange.length, event.text_.size() - event.mark_start_);
        event.replacement_ = GetReplacement(replacementRange, state);
        owner_->ForwardTextInput(event);
    }
}

/**
 * @brief Accept the preedit in place without retrieving private marked text from the editor.
 */
- (void)unmarkText {
    if (owner_ && owner_->GetEditorState().enabled_) {
        TextInputEvent event;
        event.type_ = TextInputEvent::Type::CONFIRM_MARKED;
        owner_->ForwardTextInput(event);
    }
}

/**
 * @brief Report whether the focused editor has visible marked text.
 * @return YES during an available preedit.
 */
- (BOOL)hasMarkedText {
    return owner_ && owner_->GetEditorState().GetMarkedLength() != 0;
}

/**
 * @brief Report the marked range of the focused editor.
 * @return UTF-16 range or NSNotFound.
 */
- (NSRange)markedRange {
    const auto state  = owner_ ? owner_->GetEditorState() : TextInputState{};
    const auto length = state.GetMarkedLength();
    return length == 0 ? NSMakeRange(NSNotFound, 0)
                       : NSMakeRange(GetMarkedReplacement(state).first, length);
}

/**
 * @brief Report the current selection in client UTF-16 units.
 * @return Current selection or an unknown range for private text.
 */
- (NSRange)selectedRange {
    const auto state = owner_ ? owner_->GetEditorState() : TextInputState{};
    if (!state.enabled_ || state.password_) {
        return NSMakeRange(NSNotFound, 0);
    }
    const auto first = std::min(state.anchor_, state.caret_);
    const auto last  = std::max(state.anchor_, state.caret_);
    if (state.GetMarkedLength() != 0) {
        const auto start = std::min(state.marked_start_, state.marked_end_);
        const auto end   = std::max(state.marked_start_, state.marked_end_);
        return NSMakeRange(GetMarkedReplacement(state).first + start, end - start);
    }
    return NSMakeRange(first, last - first);
}

/**
 * @brief Accept default AppKit marked text attributes.
 * @return Empty array because the editor paints its own preedit underline.
 */
- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText {
    return @[];
}

/**
 * @brief Return surrounding editor text for AppKit input methods.
 * @param range Candidate UTF-16 text range.
 * @param actualRange Actual range returned by the editor.
 * @return Attributed substring or nil for private or unavailable text.
 */
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range
                                               actualRange:(NSRangePointer)actualRange {
    auto state = owner_ ? owner_->GetEditorState(TextInputQuery::TEXT) : TextInputState{};
    if (!state.enabled_ || state.password_ || range.location == NSNotFound) {
        return nil;
    }
    auto& contents = state.text_;
    if (!state.marked_.empty()) {
        const auto [first, last] = GetMarkedReplacement(state);
        contents.replace(first, last - first, state.marked_);
    }
    const auto first = std::min<std::size_t>(range.location, contents.size());
    const auto count = std::min<std::size_t>(range.length, contents.size() - first);
    if (actualRange) {
        *actualRange = NSMakeRange(first, count);
    }
    NSString* string = [[NSString alloc]
        initWithCharacters:reinterpret_cast<const unichar*>(contents.data() + first)
                    length:count];
    return [[NSAttributedString alloc] initWithString:string ?: @""];
}

/**
 * @brief Anchor the input method candidate panel in AppKit screen coordinates.
 * @param range Requested text range.
 * @param actualRange Range used to anchor the candidate panel.
 * @return Current caret rectangle in screen coordinates.
 */
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    if (actualRange) {
        *actualRange = range;
    }
    const auto state   = owner_ ? owner_->GetEditorState(TextInputQuery::CARET) : TextInputState{};
    const auto logical = NSMakeRect(state.x_, state.y_, 1, std::max(1.f, state.height_));
    return [self.window convertRectToScreen:[self convertRect:logical toView:nil]];
}

/**
 * @brief Provide the closest available text index for input method window queries.
 * @param point Input point in AppKit screen coordinates.
 * @return Current caret UTF-16 offset, or NSNotFound for private text.
 */
- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    static_cast<void>(point);
    const auto state = owner_ ? owner_->GetEditorState() : TextInputState{};
    if (!state.enabled_ || state.password_) {
        return NSNotFound;
    }
    const auto length = state.GetMarkedLength();
    return length == 0 ? state.caret_
                       : GetMarkedReplacement(state).first + std::min(state.marked_end_, length);
}

/**
 * @brief Prevent a transparent view from starting a background move before hit testing.
 * @return Native policy for ordinary windows, NO for explicit move regions.
 */
- (BOOL)mouseDownCanMoveWindow {
    return client_drag_regions_only_ ? NO : [super mouseDownCanMoveWindow];
}

/**
 * @brief Start a fresh primary gesture before the client resolves its owner.
 * @param event Native press.
 */
- (void)mouseDown:(NSEvent*)event {
    move_grip_.reset();
    client_press_   = client_drag_regions_only_;
    auto* responder = self.window.firstResponder;
    if (responder != self && [responder isKindOfClass:NSView.class] &&
        [static_cast<NSView*>(responder) isDescendantOf:self]) {
        [self.window makeFirstResponder:self];
    }
    [self Forward:event type:PointerEvent::Type::DOWN];
}

/**
 * @brief Forward a primary release.
 * @param event Native release.
 */
- (void)mouseUp:(NSEvent*)event {
    client_press_ = NO;
    move_grip_.reset();
    [self Forward:event type:PointerEvent::Type::UP];
}

/**
 * @brief Ask the component tree whether the current file drop position is enabled.
 * @param sender Borrowed AppKit drag session.
 * @return A copy-only operation or NSDragOperationNone.
 */
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return [self draggingUpdated:sender];
}

/**
 * @brief Update native drag feedback without extracting file paths during motion.
 * @param sender Borrowed AppKit drag session.
 * @return Copy for an enabled target, otherwise none.
 */
- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    const auto point = [self convertPoint:sender.draggingLocation fromView:nil];
    return owner_ && (sender.draggingSourceOperationMask & NSDragOperationCopy) &&
                   owner_->CanDropFiles(SkPoint::Make(point.x, point.y))
               ? NSDragOperationCopy
               : NSDragOperationNone;
}

/**
 * @brief Read local file URLs only when the application accepts the final drop position.
 * @param sender Native drag source with its actual pasteboard.
 * @return True when the component route accepted the files.
 */
- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    auto                   owner = owner_ ? owner_->weak_from_this().lock() : nullptr;
    const auto             point = [self convertPoint:sender.draggingLocation fromView:nil];
    XOS::UI::FileDropEvent event{.position_ = SkPoint::Make(point.x, point.y), .paths_ = {}};
    if (!owner || !(sender.draggingSourceOperationMask & NSDragOperationCopy) ||
        !owner->CanDropFiles(event.position_)) {
        return NO;
    }
    const auto files = [sender.draggingPasteboard
        readObjectsForClasses:@[ NSURL.class ]
                      options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    try {
        for (NSURL* url in files) {
            if (url.isFileURL && url.fileSystemRepresentation) {
                std::filesystem::path file(url.fileSystemRepresentation);
                if (file.is_absolute()) {
                    event.paths_.push_back(std::move(file));
                }
            }
        }
    } catch (...) {
        return NO;
    }
    return owner->DispatchFileDrop(std::move(event));
}

/**
 * @brief Start a secondary drag on opted-in controls or request a context menu.
 * @param event Native secondary press.
 */
- (void)rightMouseDown:(NSEvent*)event {
    [self Forward:event type:PointerEvent::Type::DOWN];
}

/**
 * @brief Follow an AppKit secondary-button grab.
 * @param event Native right-button motion.
 */
- (void)rightMouseDragged:(NSEvent*)event {
    [self Forward:event type:PointerEvent::Type::MOVE];
}

/**
 * @brief Finish an opted-in secondary drag.
 * @param event Native right-button release.
 */
- (void)rightMouseUp:(NSEvent*)event {
    [self Forward:event type:PointerEvent::Type::UP];
}

/**
 * @brief Forward wheel-button input and leave other mouse buttons to AppKit.
 * @param event Native auxiliary mouse event.
 */
- (void)otherMouseDown:(NSEvent*)event {
    if (event.buttonNumber == 2) {
        [self Forward:event type:PointerEvent::Type::DOWN];
    } else {
        [super otherMouseDown:event];
    }
}

/**
 * @brief Forward wheel-button input and leave other mouse buttons to AppKit.
 * @param event Native auxiliary mouse event.
 */
- (void)otherMouseDragged:(NSEvent*)event {
    if (event.buttonNumber == 2) {
        [self Forward:event type:PointerEvent::Type::MOVE];
    } else {
        [super otherMouseDragged:event];
    }
}

/**
 * @brief Forward wheel-button input and leave other mouse buttons to AppKit.
 * @param event Native auxiliary mouse event.
 */
- (void)otherMouseUp:(NSEvent*)event {
    if (event.buttonNumber == 2) {
        [self Forward:event type:PointerEvent::Type::UP];
    } else {
        [super otherMouseUp:event];
    }
}

/**
 * @brief Forward motion while AppKit retains the mouse grab.
 * @param event Native drag event.
 */
- (void)mouseDragged:(NSEvent*)event {
    if (move_grip_) {
        /*
         * Keep the original grip in window points across changes in backing scale.
         * Only a client-approved press can enter this branch.
         */
        NSWindow* window = self.window;
        if (!owner_ || owner_->IsInputBlocked() || !window ||
            (window.styleMask & NSWindowStyleMaskFullScreen)) {
            move_grip_.reset();
            return;
        }
        const NSPoint cursor = [window convertPointToScreen:event.locationInWindow];
        [window setFrameOrigin:NSMakePoint(cursor.x - move_grip_->x, cursor.y - move_grip_->y)];
        return;
    }
    [self Forward:event type:PointerEvent::Type::MOVE];
}

/**
 * @brief Forward hover motion.
 * @param event Native motion event.
 */
- (void)mouseMoved:(NSEvent*)event {
    [self Forward:event type:PointerEvent::Type::MOVE];
}

/**
 * @brief Recreate tracking for the visible client area when AppKit changes its geometry.
 */
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (cursor_tracking_) {
        [self removeTrackingArea:cursor_tracking_];
    }
    cursor_tracking_ = [[NSTrackingArea alloc]
        initWithRect:NSZeroRect
             options:NSTrackingMouseEnteredAndExited | NSTrackingCursorUpdate |
                     (owner_ && !owner_->IsFocusable() ? NSTrackingActiveAlways
                                                       : NSTrackingActiveInActiveApp) |
                     NSTrackingInVisibleRect
               owner:self
            userInfo:nil];
    [self addTrackingArea:cursor_tracking_];
}

/**
 * @brief Hit-test the cursor when AppKit refreshes its tracked client region.
 * @param event Native cursor update event.
 */
- (void)cursorUpdate:(NSEvent*)event {
    [self Forward:event type:PointerEvent::Type::MOVE];
    if (owner_) {
        owner_->ApplyCurrentCursor();
    }
}

/**
 * @brief Resolve the style even when the mouse first enters without further motion.
 * @param event Native enter event.
 */
- (void)mouseEntered:(NSEvent*)event {
    [self cursorUpdate:event];
}

/**
 * @brief Clear the hover position while preserving native drag behavior.
 * @param event Native exit event.
 */
- (void)mouseExited:(NSEvent*)event {
    if (owner_) {
        owner_->ForwardPointerLeave();
    }
}

/**
 * @brief Forward mouse-wheel or trackpad scrolling.
 * @param event Native scroll event.
 */
- (void)scrollWheel:(NSEvent*)event {
    [self Forward:event type:PointerEvent::Type::SCROLL];
}

/**
 * @brief Translate client coordinates and normalize scroll direction.
 * @param event Native mouse event.
 * @param type Portable mouse action.
 */
- (void)Forward:(NSEvent*)event type:(PointerEvent::Type)type {
    /*
     * Changing frame position or z-order can schedule cursorUpdate and
     * mouseEntered at the last tracked location. They are not drag samples.
     */
    if (client_press_ && type == PointerEvent::Type::MOVE &&
        event.type != NSEventTypeLeftMouseDragged) {
        return;
    }
    if (owner_) {
        const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
        PointerEvent  input{type, static_cast<float>(point.x), static_cast<float>(point.y)};
        if ((event.type == NSEventTypeLeftMouseDown || event.type == NSEventTypeLeftMouseDragged) &&
            event.subtype == NSEventSubtypeTabletPoint) {
            input.pressure_ = std::clamp(event.pressure, .01f, 1.f);
        }
        input.extend_selection_ = (event.modifierFlags & NSEventModifierFlagShift) != 0;
        input.toggle_selection_ = (event.modifierFlags & NSEventModifierFlagCommand) != 0;
        input.control_          = (event.modifierFlags & NSEventModifierFlagControl) != 0;
        switch (event.type) {
        case NSEventTypeRightMouseDown:
        case NSEventTypeRightMouseDragged:
        case NSEventTypeRightMouseUp:      input.button_ = PointerEvent::Button::SECONDARY; break;
        case NSEventTypeOtherMouseDown:
        case NSEventTypeOtherMouseDragged:
        case NSEventTypeOtherMouseUp:      input.button_ = PointerEvent::Button::MIDDLE; break;
        default:                           break;
        }
        if (type == PointerEvent::Type::SCROLL) {
            using Phase          = PointerEvent::ScrollPhase;
            const auto  momentum = event.momentumPhase;
            const auto  phase    = momentum != NSEventPhaseNone ? momentum : event.phase;
            const bool  precise  = event.hasPreciseScrollingDeltas;
            const float amount   = precise ? 1.f : 32.f;
            input.scroll_x_      = -static_cast<float>(event.scrollingDeltaX) * amount;
            input.scroll_y_      = -static_cast<float>(event.scrollingDeltaY) * amount;
            input.scroll_source_ =
                momentum != NSEventPhaseNone ? PointerEvent::ScrollSource::MOMENTUM
                : !precise                   ? PointerEvent::ScrollSource::WHEEL
                : phase == NSEventPhaseNone  ? PointerEvent::ScrollSource::WHEEL_FRACTION
                                             : PointerEvent::ScrollSource::PRECISE;
            switch (phase) {
            case NSEventPhaseMayBegin:   return;
            case NSEventPhaseBegan:      input.scroll_phase_ = Phase::BEGAN; break;
            case NSEventPhaseChanged:
            case NSEventPhaseStationary: input.scroll_phase_ = Phase::CHANGED; break;
            case NSEventPhaseEnded:      input.scroll_phase_ = Phase::ENDED; break;
            case NSEventPhaseCancelled:  input.scroll_phase_ = Phase::CANCELLED; break;
            default:                     break;
            }
        }
        owner_->ForwardPointer(input);

        /*
         * AppKit can restore its tracking-area cursor for other-button events
         * without a cursorUpdate. Reassert the resolved drag or release cursor.
         */
        if (owner_ && input.button_ == PointerEvent::Button::MIDDLE && self.window.keyWindow) {
            owner_->ApplyCurrentCursor();
        }
    }
}

/**
 * @brief Defer native teardown until the event returns to the application.
 * @param sender Window requesting closure.
 * @return NO to defer teardown.
 */
- (BOOL)windowShouldClose:(NSWindow*)sender {
    static_cast<void>(owner_->RequestClose());
    return NO;
}

- (BOOL)windowShouldZoom:(NSWindow*)sender toFrame:(NSRect)frame {
    return sender.zoomed ||
           (owner_ && owner_->AllowsFrameAction(XOS::UI::WindowFrameAction::MAXIMIZE));
}

/**
 * @brief Center native buttons in a custom chrome row without replacing their hit targets.
 */
- (void)AlignTitlebarButtons {
    NSWindow* window = self.window;
    if (!window || button_center_ <= 0 || (window.styleMask & NSWindowStyleMaskFullScreen)) {
        return;
    }
    aligning_buttons_ = YES;

    /*
     * Extend the transparent titlebar from its top edge before positioning
     * controls. Keep the native border and all hit targets in the window.
     */
    NSButton* close   = [window standardWindowButton:NSWindowCloseButton];
    NSView*   buttons = close.superview;
    NSView*   strip   = buttons.superview;
    if (strip.superview == self.superview && !close.hidden && strip && buttons) {
        const CGFloat height = std::min(NSHeight(self.bounds), button_center_ * 2);
        if (NSHeight(strip.frame) < height) {
            NSRect bounds = strip.frame;
            if (!strip.superview.isFlipped) {
                bounds.origin.y = NSMaxY(bounds) - height;
            }
            bounds.size.height = height;
            strip.frame        = bounds;
        }
        if (NSHeight(buttons.frame) < height) {
            buttons.frame = strip.bounds;
        }
    }
    const CGFloat center = NSMaxY([self convertRect:self.bounds toView:nil]) - button_center_;
    for (const auto type : {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
        NSButton* button = [window standardWindowButton:type];
        NSView*   parent = button.superview;
        if (!parent || button.hidden) {
            continue;
        }
        const CGFloat y     = [parent convertPoint:NSMakePoint(0, center) fromView:nil].y;
        NSRect        frame = button.frame;
        frame.origin.y      = y - NSHeight(frame) / 2;
        if (NSContainsRect(parent.bounds, frame) && !NSEqualRects(button.frame, frame)) {
            [button setFrameOrigin:frame.origin];
        }
    }
    aligning_buttons_ = NO;
}

/**
 * @brief Handle a deferred AppKit frame reset after a title, language or modal change.
 * @param notification One of this window's native buttons has moved.
 */
- (void)titlebarButtonMoved:(NSNotification*)notification {
    if (aligning_buttons_ || alignment_pending_ || !owner_) {
        return;
    }
    alignment_pending_              = YES;
    __weak NXRDesktopView* weakView = self;
    dispatch_async(dispatch_get_main_queue(), ^{
      NXRDesktopView* view = weakView;
      if (view && view->owner_) {
          view->alignment_pending_ = NO;
          [view AlignTitlebarButtons];
      }
    });
}

/**
 * @brief Restore client alignment after AppKit lays out a resized or restored title bar.
 * @param notification Window update on the main thread.
 */
- (void)windowDidUpdate:(NSNotification*)notification {
    if (button_center_ > 0) {
        [self AlignTitlebarButtons];
    }
}

/**
 * @brief Resume focus-dependent rendering when AppKit directs keys to the window.
 * @param notification Native focus notification.
 */
- (void)windowDidBecomeKey:(NSNotification*)notification {
    [self AlignTitlebarButtons];
    owner_->OnKeyboardFocusChanged(true);
}

/**
 * @brief Cancel an active press when the window loses focus.
 * @param notification Native focus notification.
 */
- (void)windowDidResignKey:(NSNotification*)notification {
    client_press_ = NO;
    move_grip_.reset();
    owner_->OnKeyboardFocusChanged(false);
    owner_->ForwardPointer({PointerEvent::Type::CANCEL});
}

/**
 * @brief Refresh pixels after a client-size change.
 * @param notification Native resize notification.
 */
- (void)windowDidResize:(NSNotification*)notification {
    [self AlignTitlebarButtons];
    owner_->OnGeometryChanged();
}

/**
 * @brief Update owned dropdown placement when only the window origin changes.
 * @param notification Native move notification.
 */
- (void)windowDidMove:(NSNotification*)notification {
    owner_->OnPositionChanged();
}

/**
 * @brief Reevaluate dropdown placement on the new display's work area.
 * @param notification Native screen transition notification.
 */
- (void)windowDidChangeScreen:(NSNotification*)notification {
    owner_->OnScreenChanged();
}

/**
 * @brief Refresh backing size and scale after a monitor transition.
 * @param notification Native backing change notification.
 */
- (void)windowDidChangeBackingProperties:(NSNotification*)notification {
    owner_->OnGeometryChanged();
}

- (void)windowDidMiniaturize:(NSNotification*)notification {
    if (owner_) {
        owner_->ReleaseTileCaches();
    }
}

/**
 * @brief Redraw when a previously minimized window returns.
 * @param notification Native restore notification.
 */
- (void)windowDidDeminiaturize:(NSNotification*)notification {
    owner_->OnGeometryChanged();
}

/**
 * @brief Report that the real display link delivered a tick on the main run loop.
 * @param link Display link delivering the tick.
 */
- (void)DisplayTick:(CADisplayLink*)link {
    if (owner_) {
        if (@available(macOS 14, *)) {
            owner_->OnDisplayTick(link, link.targetTimestamp);
        }
    }
}

@end

namespace {

/**
 * @brief Forward Core Video's display tick to the UI thread with coalescing.
 * @param link Source display link.
 * @param now Current Core Video host timestamp.
 * @param target Requested output timestamp.
 * @param flags Core Video input flags.
 * @param outputFlags Core Video output flags.
 * @param context Borrowed native view, alive while the display link is running.
 * @return Success after the callback is queued.
 */
CVReturn OnCoreVideoTick(
    CVDisplayLinkRef   link,
    const CVTimeStamp* now,
    const CVTimeStamp* target,
    CVOptionFlags      flags,
    CVOptionFlags*     outputFlags,
    void*              context) {
    static_cast<void>(now);
    static_cast<void>(flags);
    static_cast<void>(outputFlags);
    auto* view = (__bridge NXRDesktopView*)context;
    if (!view->tick_queued_.exchange(true)) {
        const auto displayTime = target && (target->flags & kCVTimeStampHostTimeValid)
                                     ? target->hostTime / CVGetHostClockFrequency()
                                     : 0.0;
        const auto posted      = XOS::UI::Window::Clock::now();
        const auto display     = CVDisplayLinkGetCurrentCGDisplay(link);

        /*
         * Capturing the view keeps the Objective-C object alive through UI-thread delivery.
         */
        dispatch_async(dispatch_get_main_queue(), ^{
          if (view->owner_) {
              view->owner_->OnDisplayTick(nil, displayTime, posted, display);
          }
          view->tick_queued_.store(false);
        });
    }
    return kCVReturnSuccess;
}

}

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Install an AppKit material behind the layer that carries Skia content.
 * @param window Native window retaining its existing chrome.
 * @param foreground Layer-backed rendering and responder view.
 * @param backdrop Role used to select AppKit's semantic material.
 * @return Native material role accepted for this window.
 */
WindowBackdrop InstallBackdrop(NSWindow* window, NSView* foreground, WindowBackdrop backdrop) {
    if (backdrop == WindowBackdrop::NONE) {
        window.contentView = foreground;
        return WindowBackdrop::NONE;
    }
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 260000
    if (@available(macOS 26.0, *)) {
        if (backdrop == WindowBackdrop::GLASS) {
            NSGlassEffectView* glass = [[NSGlassEffectView alloc] initWithFrame:foreground.frame];
            foreground.frame         = glass.bounds;
            foreground.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            glass.contentView           = foreground;
            window.contentView          = glass;
            return backdrop;
        }
    }
#endif
    auto* effect    = [[NSVisualEffectView alloc] initWithFrame:foreground.frame];
    effect.material = NSVisualEffectMaterialUnderWindowBackground;
    if (backdrop == WindowBackdrop::SIDEBAR) {
        effect.material = NSVisualEffectMaterialSidebar;
    } else if (backdrop == WindowBackdrop::TRANSIENT) {
        effect.material = NSVisualEffectMaterialPopover;
    }
    effect.blendingMode         = NSVisualEffectBlendingModeBehindWindow;
    effect.state                = NSVisualEffectStateFollowsWindowActiveState;
    foreground.frame            = effect.bounds;
    foreground.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [effect addSubview:foreground];
    window.contentView = effect;
    return backdrop;
}

}

/**
 * @brief Create a layer-backed client area and show the new window.
 * @param options Initial window configuration.
 */
AppKitWindow::AppKitWindow(const WindowOptions& options)
    : Window(options, options.popup_placement_.has_value()) {
    SetNativeKeyboardFocus(false);
    const bool borderless = options.borderless_ || options.layered_;
    const bool extendContent =
        options.extend_content_into_titlebar_ && !borderless && !options.popup_placement_;
    NSWindowStyleMask style = borderless ? NSWindowStyleMaskBorderless : NSWindowStyleMaskTitled;
    if (extendContent) {
        style |= NSWindowStyleMaskFullSizeContentView;
    }
    if (options.closable_ && !borderless) {
        style |= NSWindowStyleMaskClosable;
    }
    if (options.resizable_) {
        style |= NSWindowStyleMaskResizable;
    }
    if (!borderless && AllowsFrameAction(WindowFrameAction::MINIMIZE)) {
        style |= NSWindowStyleMaskMiniaturizable;
    }
    if (!IsFocusable()) {
        style |= NSWindowStyleMaskNonactivatingPanel;
    }
    const auto rect = NSMakeRect(0, 0, options.width_, options.height_);
    const bool tool = GetRole() == WindowRole::TOOL;
    if (tool || !IsFocusable()) {
        if (!borderless && tool && !options.modal_) {
            style |= NSWindowStyleMaskUtilityWindow;
        }
        auto* panel = [[NXRToolPanel alloc] initWithContentRect:rect
                                                      styleMask:style
                                                        backing:NSBackingStoreBuffered
                                                          defer:NO];

        /*
         * A modal panel stays attached to its owner without floating over
         * independent documents or disappearing on application deactivation.
         */
        panel.floatingPanel = tool && !options.modal_;
        panel.hidesOnDeactivate =
            tool && !options.modal_ && (IsFocusable() || options.popup_placement_.has_value());
        if (tool) {
            panel.excludedFromWindowsMenu = YES;
            panel.collectionBehavior =
                (panel.collectionBehavior & ~NSWindowCollectionBehaviorParticipatesInCycle) |
                NSWindowCollectionBehaviorIgnoresCycle;
        }
        window_ = panel;
    } else if (borderless) {
        window_ = [[NXRBorderlessWindow alloc] initWithContentRect:rect
                                                         styleMask:style
                                                           backing:NSBackingStoreBuffered
                                                             defer:NO];
        [(NXRBorderlessWindow*)window_
            SetUsesFullDisplayBounds:options.render_mode_ == RenderMode::EXTERNAL];
    } else {
        window_ = [[NXRDesktopWindow alloc] initWithContentRect:rect
                                                      styleMask:style
                                                        backing:NSBackingStoreBuffered
                                                          defer:NO];
    }
    if (!window_) {
        return;
    }

    /*
     * Apply the window appearance before AppKit builds the frame and the material view.
     * A light client inside Dark Aqua would otherwise keep the dark rim and corner treatment.
     */
    if (@available(macOS 10.14, *)) {
        if (options.frame_dark_.has_value()) {
            window_.appearance =
                [NSAppearance appearanceNamed:*options.frame_dark_ ? NSAppearanceNameDarkAqua
                                                                   : NSAppearanceNameAqua];
        }
    }
    if (extendContent) {
        window_.titlebarAppearsTransparent = YES;
        window_.titleVisibility            = NSWindowTitleHidden;
        if (@available(macOS 11.0, *)) {
            window_.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
        }
    }
    if (!borderless) {
        const auto configure = [&](NSWindowButton type, WindowFrameAction action) {
            NSButton* button = [window_ standardWindowButton:type];
            if (!AllowsFrameAction(action)) {
                button.enabled = NO;
            }
            if (!HasCaptionButtons()) {
                button.hidden = YES;
            }
        };
        configure(NSWindowCloseButton, WindowFrameAction::CLOSE);
        configure(NSWindowMiniaturizeButton, WindowFrameAction::MINIMIZE);
        configure(NSWindowZoomButton, WindowFrameAction::MAXIMIZE);
    }

    /*
     * Keep an ordered drawable for Metal and AppKit without showing an empty backing.
     */
    window_.alphaValue = options.render_mode_ == RenderMode::EXTERNAL ? 1 : 0;
    if (borderless) {
        /*
         * Adding NSWindowStyleMaskResizable can enable AppKit's system outline and shadow.
         */
        window_.hasShadow = tool || options.backdrop_ != WindowBackdrop::NONE;
    }
    if (options.layered_ || options.popup_placement_ || options.backdrop_ != WindowBackdrop::NONE) {
        /*
         * Keep the window server's background clear so the client alpha reaches the desktop.
         */
        window_.backgroundColor = NSColor.clearColor;
        window_.opaque          = NO;
    }
    if (options.always_on_top_) {
        SetNativeAlwaysOnTop(true);
    }

    /*
     * The transparent system title bar spans the tab strip. Disable its implicit
     * move independently of the client's permission to call Window::BeginMove.
     */
    const bool clientMove = extendContent && options.custom_title_bar_ &&
                            options.client_drag_regions_only_ && !options.modal_ && !tool;
    window_.movable = options.draggable_ && !clientMove;
    if (options.min_width_ || options.min_height_) {
        window_.contentMinSize =
            NSMakeSize(std::max(1, options.min_width_), std::max(1, options.min_height_));
    }
    if (options.max_width_ || options.max_height_) {
        const auto maximum     = window_.contentMaxSize;
        window_.contentMaxSize = NSMakeSize(
            options.max_width_ ? options.max_width_ : maximum.width,
            options.max_height_ ? options.max_height_ : maximum.height);
    }
    window_.releasedWhenClosed = NO;
    auto* view                 = [[NXRDesktopView alloc] initWithFrame:window_.contentView.bounds];
#if defined(NXR_UI_APPKIT_METAL)
    if (GetRequestedRenderMode() == RenderMode::GPU) {
        metal_ = std::make_unique<MetalRenderer>(window_.opaque);
        if (!metal_->IsValid()) {
            metal_.reset();
        }
    }
    if (!metal_ && options.render_mode_ != RenderMode::EXTERNAL) {
        raster_ = std::make_unique<AppKitRasterRenderer>();
    }
#else
    if (options.render_mode_ != RenderMode::EXTERNAL) {
        raster_ = std::make_unique<AppKitRasterRenderer>();
    }
#endif
    view->owner_                    = this;
    view->client_drag_regions_only_ = clientMove;
    if (extendContent && HasCaptionButtons()) {
        view->button_center_ = options.titlebar_button_center_;
    }
    if (options.render_mode_ == RenderMode::EXTERNAL) {
        CAMetalLayer* layer   = [CAMetalLayer layer];
        layer.opaque          = NO;
        layer.backgroundColor = NSColor.clearColor.CGColor;
        view.layer            = layer;
    }
    view.wantsLayer = YES;
    [view registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
    if (options.render_mode_ != RenderMode::EXTERNAL) {
        view.layerContentsPlacement = NSViewLayerContentsPlacementTopLeft;
    }
    content_view_       = view;
    const auto backdrop = InstallBackdrop(window_, view, options.backdrop_);
    const bool liquid   = backdrop == WindowBackdrop::GLASS &&
                        [window_.contentView isKindOfClass:NSClassFromString(@"NSGlassEffectView")];
    SetNativeBackdrop(
        backdrop,
        liquid ? WindowBackdropProvider::APPKIT_LIQUID_GLASS : WindowBackdropProvider::APPKIT);
    [NSNotificationCenter.defaultCenter addObserver:view
                                           selector:@selector(systemColorsChanged:)
                                               name:NSSystemColorsDidChangeNotification
                                             object:nil];
    [NSWorkspace.sharedWorkspace.notificationCenter
        addObserver:view
           selector:@selector(systemColorsChanged:)
               name:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification
             object:nil];
    OnAppearanceChanged();
#if defined(NXR_UI_APPKIT_METAL)
    if (metal_) {
        metal_->Attach(view.layer);
    }
#endif
    window_.delegate                = view;
    window_.acceptsMouseMovedEvents = YES;
    [window_ makeFirstResponder:view];
    SetNativeTitle(options.title_);
    if (auto owner = std::dynamic_pointer_cast<AppKitWindow>(options.owner_)) {
        if (options.popup_placement_) {
            if (!PositionNativeToolPopup(*owner, *options.popup_placement_)) {
                DestroyNative();
                return;
            }
        } else {
            const auto parent = owner->window_.frame;
            [window_ setFrameOrigin:NSMakePoint(
                                        NSMidX(parent) - NSWidth(window_.frame) / 2,
                                        NSMidY(parent) - NSHeight(window_.frame) / 2)];
        }
        [owner->window_ addChildWindow:window_ ordered:NSWindowAbove];
    } else {
        [window_ center];
    }
    if (options.anchor_ && !PlaceNative(*options.anchor_)) {
        DestroyNative();
        return;
    }
    if (!IsFocusable() || options.show_without_activation_) {
        [window_ orderFront:nil];
    } else if (options.show_in_background_) {
        [window_ orderBack:nil];
    } else {
        [window_ makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    }
    if (view->button_center_ > 0) {
        /*
         * The titlebar can be laid out independently of the content view.
         */
        for (const auto type :
             {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
            NSButton* button = [window_ standardWindowButton:type];
            if (button) {
                button.postsFrameChangedNotifications = YES;
                [NSNotificationCenter.defaultCenter addObserver:view
                                                       selector:@selector(titlebarButtonMoved:)
                                                           name:NSViewFrameDidChangeNotification
                                                         object:button];
            }
        }
    }
    [view AlignTitlebarButtons];

    /*
     * The first frame is an initial geometry update and can paint without waiting for VSync.
     */
    RequestGeometryFrame();
}

/**
 * @brief Shut down the native objects if construction or registration was interrupted.
 */
AppKitWindow::~AppKitWindow() {
    DestroyNative();
}

/**
 * @brief Report whether AppKit created the window.
 * @return True while an AppKit window exists.
 */
bool AppKitWindow::IsValid() const noexcept {
    return window_ != nil;
}

/**
 * @brief Report support for an owned tool panel with independent AppKit compositing.
 * @return True on this backend.
 */
bool AppKitWindow::SupportsNativeToolPopup() const noexcept {
    return true;
}

/**
 * @brief Translate the anchor through the parent view and constrain it to one NSScreen.
 * @param owner Parent AppKit window.
 * @param placement Client-relative anchor and preferred logical size.
 * @return True for a visible placement on the current desktop.
 */
bool AppKitWindow::PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) {
    auto* parent = dynamic_cast<AppKitWindow*>(&owner);
    if (!window_ || !parent || !parent->content_view_) {
        return false;
    }
    const auto rect       = placement.anchor_;
    const auto logical    = NSMakeRect(rect.left(), rect.top(), rect.width(), rect.height());
    const auto base       = [parent->content_view_ convertRect:logical toView:nil];
    const auto screenRect = [parent->window_ convertRectToScreen:base];
    NSScreen*  screen     = parent->window_.screen;
    const auto midpoint   = NSMakePoint(NSMidX(screenRect), NSMidY(screenRect));
    for (NSScreen* candidate in NSScreen.screens) {
        if (NSPointInRect(midpoint, candidate.frame)) {
            screen = candidate;
            break;
        }
    }
    if (!screen) {
        return false;
    }

    /*
     * AppKit's screen origin is bottom-left. The shared placement rules use a downward axis.
     */
    const auto work   = screen.visibleFrame;
    const auto result = PlaceToolPopup(
        SkRect::MakeLTRB(
            NSMinX(screenRect), -NSMaxY(screenRect), NSMaxX(screenRect), -NSMinY(screenRect)),
        placement.size_,
        SkRect::MakeLTRB(NSMinX(work), -NSMaxY(work), NSMaxX(work), -NSMinY(work)),
        placement.align_right_,
        placement.beside_);
    if (!result) {
        return false;
    }
    const auto frame =
        NSMakeRect(result->left(), -result->bottom(), result->width(), result->height());
    if (!NSEqualRects(frame, window_.frame)) {
        [window_ setFrame:frame display:NO];
    }
    return true;
}

/**
 * @brief Forward the native input through the common client contract.
 * @param event Translated primary-pointer event.
 */
void AppKitWindow::ForwardPointer(PointerEvent event) {
    if (event.button_ != PointerEvent::Button::PRIMARY) {
        if (event.type_ == PointerEvent::Type::MOVE) {
            if (!HasAuxiliaryDrag()) {
                return;
            }
        } else if (
            DispatchAuxiliaryButton(event) || event.type_ == PointerEvent::Type::UP ||
            event.button_ == PointerEvent::Button::MIDDLE) {
            return;
        } else {
            event.type_ = PointerEvent::Type::CONTEXT_MENU;
        }
    }
    DispatchPointer(event);
}

/**
 * @brief Drop the hover location when the pointer exits the view's tracking region.
 */
void AppKitWindow::ForwardPointerLeave() {
    DispatchPointerLeave();
}

/**
 * @brief Apply the retained cursor when AppKit refreshes its pointer tracking.
 */
void AppKitWindow::ApplyCurrentCursor() {
    [(cursor_image_ ?: NSCursor.arrowCursor) set];
}

/**
 * @brief Forward native editing to the active window client.
 * @param event Translated native text event.
 * @return True when handled by the client or consumed as stale native input.
 */
bool AppKitWindow::ForwardTextInput(const TextInputEvent& event) {
    auto* view = static_cast<NXRDesktopView*>(content_view_);

    /*
     * Responder commands can arrive after blur even when no IME callback batch is active.
     */
    if (!window_.keyWindow || discarding_composition_ ||
        (view && view->interpreting_session_ && view->interpreting_session_ != editor_session_)) {
        return true;
    }
    return DispatchTextInput(event);
}

/**
 * @brief Route an AppKit key to the active desktop client.
 * @param event Untranslated key with its native modifiers.
 * @return True if a focused view consumed the key.
 */
bool AppKitWindow::ForwardKeyInput(const KeyEvent& event) {
    return window_.keyWindow && !discarding_composition_ && DispatchKeyInput(event);
}

/**
 * @brief Return the current NSTextInputClient context.
 * @param query Requested text and candidate geometry.
 * @return Portable editor snapshot.
 */
TextInputState AppKitWindow::GetEditorState(TextInputQuery query) const {
    auto* view = static_cast<NXRDesktopView*>(content_view_);
    if (!editor_session_ || !window_.keyWindow || discarding_composition_ ||
        (view && view->interpreting_session_ && view->interpreting_session_ != editor_session_)) {
        return {};
    }
    auto state = QueryTextInput(query);
    if (!state.enabled_ || state.focus_session_ != *editor_session_) {
        return {};
    }
    return state;
}

/**
 * @brief Consume native input addressed to a blocked window after AppKit hit testing.
 * @param blocked True while an active modal owns the window's input.
 */
void AppKitWindow::UpdateNativeInputBlocked(bool blocked) {
    if (!blocked) {
        if (modal_input_monitor_) {
            [NSEvent removeMonitor:modal_input_monitor_];
            modal_input_monitor_ = nil;
        }
        return;
    }
    if (window_ && !modal_input_monitor_) {
        /*
         * Keep the native window in hit testing. An ignored window sends the click to whatever
         * is underneath it, including windows from other applications.
         */
        constexpr NSEventMask kInput =
            NSEventMaskLeftMouseDown | NSEventMaskLeftMouseUp | NSEventMaskLeftMouseDragged |
            NSEventMaskRightMouseDown | NSEventMaskRightMouseUp | NSEventMaskRightMouseDragged |
            NSEventMaskOtherMouseDown | NSEventMaskOtherMouseUp | NSEventMaskOtherMouseDragged |
            NSEventMaskScrollWheel | NSEventMaskGesture | NSEventMaskMagnify | NSEventMaskRotate |
            NSEventMaskSwipe | NSEventMaskPressure | NSEventMaskKeyDown | NSEventMaskKeyUp |
            NSEventMaskFlagsChanged;
        __weak NSWindow* guarded = window_;
        modal_input_monitor_     = [NSEvent
            addLocalMonitorForEventsMatchingMask:kInput
                                         handler:^NSEvent*(NSEvent* event) {
                                           NSWindow* window = guarded;
                                           return window && event.window == window ? nil : event;
                                         }];
    }
    CancelTextComposition();
}

/**
 * @brief Query the current zoom state of the native window.
 * @return True while the window is maximized.
 */
bool AppKitWindow::IsWindowMaximized() const noexcept {
    return window_ && window_.zoomed;
}

/**
 * @brief Measure the native caption controls for client-side layout.
 * @return Bounds reserved for the native window controls.
 */
SkRect AppKitWindow::GetTitleBarButtonsBounds() const noexcept {
    if (!window_ || !content_view_ || (window_.styleMask & NSWindowStyleMaskFullScreen)) {
        return SkRect::MakeEmpty();
    }

    /*
     * The content view is flipped. Use actual AppKit geometry after toolbar and scale changes.
     */
    SkRect result = SkRect::MakeEmpty();
    for (const auto type : {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
        NSButton* button = [window_ standardWindowButton:type];
        if (!button || button.hiddenOrHasHiddenAncestor || !button.window) {
            continue;
        }
        const auto frame = NSIntersectionRect(
            content_view_.bounds, [content_view_ convertRect:button.bounds fromView:button]);
        if (!NSIsEmptyRect(frame)) {
            result.join(
                SkRect::MakeXYWH(NSMinX(frame), NSMinY(frame), NSWidth(frame), NSHeight(frame)));
        }
    }
    return result;
}

/**
 * @brief Let AppKit move the window using its current primary mouse event.
 * @return True when AppKit accepted a matching mouse press.
 */
bool AppKitWindow::BeginNativeMove() {
    NSEvent* event = NSApp.currentEvent;
    if (event.type != NSEventTypeLeftMouseDown || event.window != window_) {
        return false;
    }
    if (event.clickCount == 2) {
        static_cast<void>(PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE));
        return true;
    }

    /*
     * A client-owned title bar keeps server dragging disabled for the entire
     * gesture. Mouse motion stays with the view that received the initial press.
     */
    auto* view = static_cast<NXRDesktopView*>(content_view_);
    if (view && view->client_drag_regions_only_) {
        if (window_.styleMask & NSWindowStyleMaskFullScreen) {
            return false;
        }
        view->move_grip_ = event.locationInWindow;
        return true;
    }
    [window_ performWindowDragWithEvent:event];
    return true;
}

/**
 * @brief Publish an eagerly copied plain text item through AppKit.
 * @param text Validated native UTF-16 code units.
 * @return True when the pasteboard receives the item.
 */
bool AppKitWindow::SetNativeClipboardText(std::u16string_view text) {
    return WriteAppKitClipboard(NSPasteboard.generalPasteboard, text);
}

/**
 * @brief Read the standard clipboard before invoking the synchronous receiver.
 * @param callback Result callback.
 * @return True after delivery.
 */
bool AppKitWindow::RequestNativeClipboardText(ClipboardTextCallback callback) {
    callback(ReadAppKitClipboard(NSPasteboard.generalPasteboard));
    return true;
}

/**
 * @brief Expose the focus session for unsolicited updates without resolving the caret.
 * @return Metadata query suitable for NSTextInputContext invalidation.
 */
TextInputQuery AppKitWindow::GetTextInputUpdateQuery() const noexcept {
    return TextInputQuery::SUMMARY;
}

/**
 * @brief Retire the previous Cocoa conversion on a logical or native focus change.
 * @param state Current client editor context.
 */
void AppKitWindow::UpdateNativeTextInput(const TextInputState& state) {
    const auto session  = state.enabled_ && HasNativeKeyboardFocus()
                              ? std::optional(state.focus_session_)
                              : std::nullopt;
    const auto previous = std::exchange(editor_session_, session);
    if (previous && previous != session && !discarding_composition_) {
        /*
         * Cocoa can synchronously call this view while dismissing the previous conversion.
         */
        discarding_composition_ = true;
        const XOS::Common::ScopeExit finish([this]() noexcept { discarding_composition_ = false; });
        [content_view_.inputContext discardMarkedText];
    }
    if (editor_session_ && !discarding_composition_) {
        [content_view_.inputContext invalidateCharacterCoordinates];
    }
}

/**
 * @brief Defer an interactive resize until the latest client frame can be submitted.
 * @param frame Frame supplied for presentation.
 * @return True if the operation succeeds.
 */
bool AppKitWindow::QueueLiveFrame(CGRect frame) noexcept {
    if (applying_live_frame_ || fullscreen_transition_ || !initial_paint_requested_ || IsClosed() ||
        !window_.visible || GetRequestedRenderMode() == RenderMode::EXTERNAL ||
        CGRectIsEmpty(frame) ||
        (!pending_live_frame_ && CGSizeEqualToSize(window_.frame.size, frame.size))) {
        return false;
    }
    if (!pending_live_frame_ || !CGRectEqualToRect(*pending_live_frame_, frame)) {
        pending_live_frame_ = frame;
        RequestGeometryFrame();
    }
    return true;
}

/**
 * @brief Read the frame metrics.
 * @return The current frame metrics.
 */
WindowMetrics AppKitWindow::GetFrameMetrics() const noexcept {
    auto metrics = GetNativeMetrics();
    if (pending_live_frame_ && metrics.pixel_width_ > 0 && metrics.pixel_height_ > 0) {
        /*
         * Preserve the current title bar inset, including full-size content views.
         */
        const auto currentSize = window_.frame.size;
        auto       bounds      = content_view_.bounds;
        bounds.size.width += pending_live_frame_->size.width - currentSize.width;
        bounds.size.height += pending_live_frame_->size.height - currentSize.height;
        const auto size       = [content_view_ convertRectToBacking:bounds].size;
        metrics.pixel_width_  = static_cast<int>(std::lround(size.width));
        metrics.pixel_height_ = static_cast<int>(std::lround(size.height));
    }
    return metrics;
}

/**
 * @brief Update the AppKit frame when the corresponding client pixels are ready.
 */
void AppKitWindow::ApplyLiveFrame() noexcept {
    if (!pending_live_frame_ || IsClosed()) {
        return;
    }
    const auto target    = GetFrameMetrics();
    const auto frame     = *std::exchange(pending_live_frame_, std::nullopt);
    applying_live_frame_ = true;
    [window_ setFrame:frame display:NO];
    applying_live_frame_ = false;
    const auto actual    = GetNativeMetrics();
#if defined(NXR_UI_APPKIT_METAL)
    if (metal_) {
        metal_->UpdateGeometry(actual, content_view_.bounds);
    }
#endif
    if (actual.pixel_width_ != target.pixel_width_ ||
        actual.pixel_height_ != target.pixel_height_ || actual.scale_ != target.scale_) {
        RetryGeometryFrame();
    }
}

/**
 * @brief Flush any remaining placement when native tracking stops.
 */
void AppKitWindow::EndLiveResize() noexcept {
    /*
     * Never apply an unpainted last drag just because tracking ended. The normal
     * scheduler keeps this target until ApplyLiveFrame publishes matching pixels.
     */
    if (pending_live_frame_) {
#if defined(NXR_UI_APPKIT_METAL)
        /*
         * This last target has no windowDidResize notification until we apply it.
         * Arm the same synchronous fallback as a native fullscreen or zoom frame.
         */
        if (metal_) {
            metal_geometry_pending_ = true;
        }
#endif
        RetryGeometryFrame();
        if (!updating_layer_) {
            OnPaint();
        }
    }
}

/**
 * @brief AppKit owns the frame throughout native fullscreen entry, exit and cancellation.
 * @param active Whether this state is currently active.
 */
void AppKitWindow::OnFullscreenTransition(bool active) noexcept {
    if (IsClosed()) {
        return;
    }
    if (active) {
        fullscreen_transition_ = true;
        pending_live_frame_.reset();
        return;
    }

    /*
     * A Space change may update the backing after the final windowDidResize.
     */
    const auto current = GetNativeMetrics();
    if (!current.MatchesFrame(submitted_geometry_)) {
        OnGeometryChanged();
    }
    fullscreen_transition_ = false;
}

/**
 * @brief Resize the native backing and invalidate the view at the new geometry.
 */
void AppKitWindow::OnGeometryChanged() noexcept {
    if (applying_live_frame_) {
        return;
    }
    pending_live_frame_.reset();
    auto* view = content_view_;
#if defined(NXR_UI_APPKIT_METAL)
    if (metal_) {
        metal_geometry_pending_ = true;

        /*
         * Cover new bounds immediately, keeping old pixels anchored until presentation.
         */
        metal_->UpdateGeometry(GetNativeMetrics(), view.bounds);
    }
#endif
    RequestGeometryFrame();

    /*
     * AppKit may suppress displayIfNeeded while moving the window between Spaces.
     * Draw directly into its current transaction, including the glass foreground.
     */
    if (fullscreen_transition_ && !updating_layer_ && initial_paint_requested_ &&
        GetRequestedRenderMode() != RenderMode::EXTERNAL) {
        OnPaint();
        return;
    }
    [view setNeedsDisplay:YES];

    /*
     * AppKit may resize a visible window outside the mouse tracking loop,
     * including the first drag event and zoom. Publish matching pixels before this
     * transaction can expose the old top-left image in a larger client rectangle.
     * Nested changes remain dirty until the current layer update has finished.
     */
    const bool visible = window_.visible && !window_.miniaturized;
    if (view && (visible || static_cast<NXRDesktopView*>(view)->live_resize_) &&
        initial_paint_requested_ && !updating_layer_ &&
        GetRequestedRenderMode() != RenderMode::EXTERNAL) {
        [view displayIfNeeded];
    }
}

/**
 * @brief Resolve semantic AppKit colors to the same sRGB space used by Skia.
 */
void AppKitWindow::OnAppearanceChanged() noexcept {
    if (@available(macOS 10.14, *)) {
        NSAppearance* appearance = content_view_.effectiveAppearance;
        const auto    name       = [appearance bestMatchFromAppearancesWithNames:@[
            NSAppearanceNameAqua,
            NSAppearanceNameDarkAqua,
            NSAppearanceNameAccessibilityHighContrastAqua,
            NSAppearanceNameAccessibilityHighContrastDarkAqua
        ]];
        const bool    dark       = [name isEqualToString:NSAppearanceNameDarkAqua] ||
                          [name isEqualToString:NSAppearanceNameAccessibilityHighContrastDarkAqua];
        const bool contrast =
            NSWorkspace.sharedWorkspace.accessibilityDisplayShouldIncreaseContrast ||
            [name isEqualToString:NSAppearanceNameAccessibilityHighContrastAqua] ||
            [name isEqualToString:NSAppearanceNameAccessibilityHighContrastDarkAqua];
        WindowAppearance resolved{
            .dark_               = dark,
            .increased_contrast_ = contrast,
            .reduced_motion_ = NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion,
            .reduced_transparency_ =
                NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceTransparency};
        if (@available(macOS 11.0, *)) {
            const auto color = [](NSColor* native) -> std::optional<SkColor> {
                NSColor* srgb = [native colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
                if (!srgb) {
                    return std::nullopt;
                }
                const auto channel = [](CGFloat value) {
                    return std::lround(std::clamp(value, CGFloat{0}, CGFloat{1}) * 255);
                };
                return SkColorSetRGB(
                    channel(srgb.redComponent),
                    channel(srgb.greenComponent),
                    channel(srgb.blueComponent));
            };
            __block WindowAppearance system = resolved;
            [appearance performAsCurrentDrawingAppearance:^{
              system.accent_ = color(NSColor.controlAccentColor).value_or(system.accent_);
              system.window_background_  = color(NSColor.windowBackgroundColor);
              system.content_background_ = color(NSColor.textBackgroundColor);
            }];
            resolved = system;
        }
        SetNativeAppearance(resolved);
    }
}

/**
 * @brief Schedule placement for dropdowns without repainting idle windows during a move.
 */
void AppKitWindow::OnPositionChanged() noexcept {
    NotifyDesktopPlacementChanged();
    for (NSWindow* child in window_.childWindows) {
        if (child.styleMask & NSWindowStyleMaskNonactivatingPanel) {
            RequestFrame();
            return;
        }
    }
}

/**
 * @brief Render from AppKit and defer any C++ exception to the application pump.
 */
void AppKitWindow::OnPaint() noexcept {
    if (updating_layer_ || !initial_paint_requested_) {
        return;
    }
    const auto retained = weak_from_this().lock();
    updating_layer_     = true;
    bool synchronize    = pending_live_frame_.has_value() || fullscreen_transition_;
#if defined(NXR_UI_APPKIT_METAL)
    synchronize = synchronize || metal_geometry_pending_ ||
                  (metal_ && static_cast<NXRDesktopView*>(content_view_)->live_resize_);
#endif
    if (synchronize) {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
    }
    PaintFromNativeCallback();
#if defined(NXR_UI_APPKIT_METAL)
    /*
     * During a drag we can hold the window itself. Once AppKit chose the size we
     * cannot postpone the matching pixels to another tick. A stalled/failed GPU
     * gets one CPU pass before this transaction closes, never a stretched frame.
     */
    if (synchronize && !IsClosed() && metal_geometry_pending_ && metal_ &&
        (first_frame_revealed_ || pending_live_frame_ || fullscreen_transition_) &&
        (!pending_live_frame_ || !static_cast<NXRDesktopView*>(content_view_)->live_resize_)) {
        raster_retry_ = true;
        RetryGeometryFrame();
        PaintFromNativeCallback();
        raster_retry_ = false;
        if (!IsClosed() && metal_ && !metal_geometry_pending_) {
            RequestFrame();
        }
    }
#endif
    if (synchronize) {
        [CATransaction commit];
    }
    updating_layer_ = false;
    if (pending_frame_action_) {
        /*
         * Zoom and restore can change AppKit's window geometry inside the active layer update.
         * Let AppKit finish that update before asking it to change the native window state.
         */
        const auto owner = weak_from_this();
        auto*      loop  = CFRunLoopGetMain();
        CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{
          if (auto window = std::static_pointer_cast<AppKitWindow>(owner.lock())) {
              if (const auto action = std::exchange(window->pending_frame_action_, {})) {
                  static_cast<void>(window->PerformFrameAction(*action));
              }
          }
        });
        CFRunLoopWakeUp(loop);
    }
}

/**
 * @brief Ask AppKit to update the backing layer in the current run-loop mode.
 */
void AppKitWindow::ScheduleNativePaint() {
    /*
     * AppKit can call updateLayer while the NSWindow is still being constructed.
     */
    initial_paint_requested_ = true;
    if (pending_live_frame_) {
        /*
         * Drive the target directly, outside the old view's updateLayer callback.
         */
        OnPaint();
        return;
    }
    auto* view = content_view_;
    [view setNeedsDisplay:YES];
    [view displayIfNeeded];
}

/**
 * @brief Reflect AppKit's key-window transitions in the editor and native conversion session.
 * @param focused True while this is the key window.
 */
void AppKitWindow::OnKeyboardFocusChanged(bool focused) {
    SetNativeKeyboardFocus(focused);
    if (focused) {
        UpdateTextInput();
    } else {
        CancelTextComposition();
        UpdateNativeTextInput({});
    }
    NotifyAccessibilityFocusChanged();
}

/**
 * @brief Notify assistive clients after the focused Skia control has changed.
 */
void AppKitWindow::OnAccessibilityFocusChanged() {
    auto* view = static_cast<NXRDesktopView*>(content_view_);
    if (view && window_.keyWindow) {
        const auto* adapter = view->accessibility_.get();
        id          focused = adapter ? [view accessibilityFocusedUIElement] : nil;
        NSAccessibilityPostNotification(
            focused ?: view, NSAccessibilityFocusedUIElementChangedNotification);
    }
}

/**
 * @brief Notify assistive clients that the committed scene has changed.
 */
void AppKitWindow::OnAccessibilityTreeChanged() noexcept {
    if (auto* view = content_view_) {
        NSAccessibilityPostNotification(view, NSAccessibilityLayoutChangedNotification);
    }
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

/**
 * @brief Discard a monitor-specific subscription before rendering on the new output.
 */
void AppKitWindow::OnScreenChanged() noexcept {
    if (@available(macOS 14, *)) {
        if (display_link_screen_ && display_link_screen_ != window_.screen) {
            [display_link_ invalidate];
            display_link_        = nil;
            display_link_screen_ = nil;
            ResetVSync();
            RequestFrame();
        }
    }
    if (video_display_link_ &&
        CVDisplayLinkGetCurrentCGDisplay(video_display_link_) !=
            [window_.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]) {
        CVDisplayLinkStop(video_display_link_);
        ResetVSync();
        RequestFrame();
    }
    OnPositionChanged();
}

/**
 * @brief Release a display-paced frame for native AppKit redraw.
 * @param sender AppKit display link, or nil for a Core Video tick.
 * @param nativeTimeSeconds Target presentation timestamp supplied by the OS.
 * @param posted Local enqueue time for a Core Video tick.
 * @param sourceDisplay Source display.
 */
void AppKitWindow::OnDisplayTick(
    CADisplayLink*                   sender,
    double                           nativeTimeSeconds,
    std::optional<Clock::time_point> posted,
    CGDirectDisplayID                sourceDisplay) noexcept {
    if (!sender) {
        if (!video_display_link_ || !CVDisplayLinkIsRunning(video_display_link_) ||
            sourceDisplay != CVDisplayLinkGetCurrentCGDisplay(video_display_link_)) {
            return;
        }
        CVDisplayLinkStop(video_display_link_);
    } else if (@available(macOS 14, *)) {
        if (sender != display_link_ || sender.paused) {
            return;
        }

        /*
         * Keep the native clock running across consecutive requests. Pause on the first
         * idle tick so a long paint does not pay a display-link restart on every frame.
         */
        if (!std::exchange(display_link_pending_, false)) {
            display_link_.paused = YES;
            return;
        }
    }
    const auto nativeTimeUs =
        nativeTimeSeconds > 0 && std::isfinite(nativeTimeSeconds)
            ? std::optional(static_cast<std::uint64_t>(nativeTimeSeconds * 1000000.0))
            : std::nullopt;
    SignalVSync({}, nativeTimeUs, posted);
}

#pragma clang diagnostic pop

/**
 * @brief Convert the title from UTF-8 and update the native window.
 * @param title Title bytes.
 */
void AppKitWindow::SetNativeTitle(std::string_view title) {
    window_.title = [[NSString alloc] initWithBytes:title.data()
                                             length:title.size()
                                           encoding:NSUTF8StringEncoding]
                        ?: @"";
}

/**
 * @brief Borrow the presentation handle and current output from the exclusive window.
 * @return Native descriptor valid while the window is open, or an empty descriptor.
 */
NativeDrawable AppKitWindow::GetExternalDrawable() const noexcept {
    if (IsClosed() || !window_ || GetRequestedRenderMode() != RenderMode::EXTERNAL) {
        return {};
    }
    const auto frame = window_.frame;
    return {
        .kind_      = NativeDrawable::Kind::APPLE_LAYER,
        .handle_    = (__bridge void*)content_view_.layer,
        .screen_id_ = [window_.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue],
        .position_  = std::pair{
                                static_cast<int>(std::lround(NSMinX(frame))),
                                static_cast<int>(
                std::lround(NSMaxY(NSScreen.screens.firstObject.frame) - NSMaxY(frame)))}
    };
}

/**
 * @brief Request a borderless client extent in logical units.
 * @param width Requested width in points.
 * @param height Requested height in points.
 * @return True when the native resize request was accepted.
 */
bool AppKitWindow::SetClientSize(int width, int height) {
    if (IsClosed() || width < 1 || height < 1 || width > 16384 || height > 16384) {
        return false;
    }

    /*
     * Embedders can resize repeatedly between Pump calls, outside the run loop's pool.
     * Drain transient AppKit layout and Metal objects as soon as this resize is applied.
     */
    @autoreleasepool {
        [window_ setContentSize:NSMakeSize(width, height)];
    }
    return true;
}

/**
 * @brief Apply a window anchor using the platform work area.
 * @param anchor Reference point or element for positioning.
 * @return True if the operation succeeds.
 */
bool AppKitWindow::PlaceNative(WindowAnchor anchor) {
    if (!window_ || window_.miniaturized || (window_.styleMask & NSWindowStyleMaskFullScreen)) {
        return false;
    }
    NSScreen* screen = window_.screen ?: NSScreen.mainScreen;
    if (!screen) {
        return false;
    }
    const auto work = screen.visibleFrame;
    const auto old  = window_.frame;
    const auto rect = Detail::AnchorFrame(
        anchor, SkIRect::MakeWH(NSWidth(work), NSHeight(work)), NSWidth(old), NSHeight(old));
    if (rect.isEmpty()) {
        return false;
    }
    const auto frame = NSMakeRect(
        NSMinX(work) + rect.left(), NSMaxY(work) - rect.bottom(), rect.width(), rect.height());
    [window_ setFrame:frame display:window_.visible];
    return NSContainsRect(work, window_.frame);
}

/**
 * @brief Position the top-left corner in this backend's desktop coordinate system.
 * @param x Left edge in desktop units.
 * @param y Top edge in desktop units.
 * @return True when the native shell accepts the requested origin.
 */
bool AppKitWindow::SetDesktopPosition(int x, int y) {
    if (IsClosed() || !window_ || (window_.styleMask & NSWindowStyleMaskFullScreen)) {
        return false;
    }
    [window_ setFrameTopLeftPoint:NSMakePoint(x, NSMaxY(NSScreen.screens.firstObject.frame) - y)];
    return true;
}

/**
 * @brief Read the current client area in desktop coordinates.
 * @return Client rectangle in desktop coordinates.
 */
std::optional<SkRect> AppKitWindow::GetDesktopClientBounds() const {
    if (IsClosed() || !window_ || !window_.visible || window_.miniaturized) {
        return std::nullopt;
    }
    const auto rect = [window_ convertRectToScreen:[content_view_ convertRect:content_view_.bounds
                                                                       toView:nil]];
    return SkRect::MakeXYWH(
        NSMinX(rect),
        NSMaxY(NSScreen.screens.firstObject.frame) - NSMaxY(rect),
        NSWidth(rect),
        NSHeight(rect));
}

/**
 * @brief Return physical size, logical scale and native screen frequency.
 * @return Current drawable metrics.
 */
WindowMetrics AppKitWindow::GetNativeMetrics() const noexcept {
    if (!window_ || window_.miniaturized) {
        return {};
    }

    auto*      view    = content_view_;
    const auto backing = [view convertRectToBacking:view.bounds];
    float      refresh = 0;
    if (@available(macOS 12, *)) {
        refresh = static_cast<float>(window_.screen.maximumFramesPerSecond);
    }
    return {
        static_cast<int>(std::lround(backing.size.width)),
        static_cast<int>(std::lround(backing.size.height)),
        static_cast<float>(window_.backingScaleFactor),
        refresh};
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

/**
 * @brief Subscribe to the window's current display link for one tick.
 * @return True when AppKit or Core Video subscribes to the current output.
 */
bool AppKitWindow::ArmVSync() {
    auto* screen = window_.screen;
    if (!screen) {
        return false;
    }
    if (@available(macOS 14, *)) {
        /*
         * Keep one screen clock across key-window changes and renderer recovery so an
         * outstanding tick survives focus transfers without a worker-thread relaying it.
         */
        if (display_link_screen_ != screen) {
            [display_link_ invalidate];
            display_link_        = [screen displayLinkWithTarget:content_view_
                                                 selector:@selector(DisplayTick:)];
            display_link_screen_ = display_link_ ? screen : nil;
            if (display_link_) {
                [display_link_ addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
            }
        }
        if (display_link_) {
            if (video_display_link_ && CVDisplayLinkIsRunning(video_display_link_)) {
                CVDisplayLinkStop(video_display_link_);
            }

            /*
             * Let a high-refresh or variable-refresh display pace this window up to its
             * current maximum. AppKit may lower the effective rate for power or visibility.
             */
            const float maximum = static_cast<float>(screen.maximumFramesPerSecond);
            if (maximum > 0 && display_link_.preferredFrameRateRange.preferred != maximum) {
                display_link_.preferredFrameRateRange = CAFrameRateRangeMake(1, maximum, maximum);
            }
            display_link_pending_ = true;
            if (display_link_.paused) {
                display_link_.paused = NO;
            }
            return true;
        }
    }
    NSNumber* display = screen.deviceDescription[@"NSScreenNumber"];
    if (!display) {
        return false;
    }
    if (!video_display_link_) {
        if (CVDisplayLinkCreateWithCGDisplay(display.unsignedIntValue, &video_display_link_) !=
            kCVReturnSuccess) {
            return false;
        }
        CVDisplayLinkSetOutputCallback(
            video_display_link_, OnCoreVideoTick, (__bridge void*)content_view_);
    }
    const auto id = display.unsignedIntValue;
    if (CVDisplayLinkGetCurrentCGDisplay(video_display_link_) != id &&
        CVDisplayLinkSetCurrentCGDisplay(video_display_link_, id) != kCVReturnSuccess) {
        return false;
    }
    return CVDisplayLinkIsRunning(video_display_link_) ||
           CVDisplayLinkStart(video_display_link_) == kCVReturnSuccess;
}

#pragma clang diagnostic pop

/**
 * @brief Query the native display clock for this drawable.
 * @return True while a native subscription is supported.
 */
bool AppKitWindow::HasNativeVSync() const noexcept {
    return window_.screen != nil;
}

/**
 * @brief Acquire this paint pass's drawable from the selected renderer.
 * @param metrics Physical frame geometry from AppKit.
 * @return Native Metal surface or retained CPU raster.
 */
sk_sp<SkSurface> AppKitWindow::AcquireFrameSurface(WindowMetrics metrics) {
#if defined(NXR_UI_APPKIT_METAL)
    if (metal_ && !raster_retry_) {
        if (metal_->IsValid()) {
            /*
             * Configure the target bounds once, before requesting the corresponding texture.
             * A second size change after present can discard the just-submitted drawable.
             */
            auto bounds = content_view_.bounds;
            if (pending_live_frame_) {
                bounds.size.width += pending_live_frame_->size.width - window_.frame.size.width;
                bounds.size.height += pending_live_frame_->size.height - window_.frame.size.height;
            }
            const bool resizing = pending_live_frame_.has_value() || metal_geometry_pending_ ||
                                  static_cast<NXRDesktopView*>(content_view_)->live_resize_;
            using Presentation = MetalRenderer::Presentation;

            /*
             * A resize may overtake the first drawable before its reveal callback.
             */
            auto presentation = Presentation::ASYNC;
            if (fullscreen_transition_) {
                presentation = Presentation::FULLSCREEN;
            } else if (pending_live_frame_) {
                presentation = Presentation::RETAINED;
            } else if (first_frame_revealed_ && resizing) {
                presentation = Presentation::TRANSACTION;
            }
            if (auto surface = metal_->Acquire(metrics, bounds, presentation)) {
                return surface;
            }
            if (metal_->IsValid()) {
                /*
                 * A busy drawable pool or obsolete size can recover at the next native tick.
                 */
                if (!metal_retry_pending_ && window_.visible) {
                    metal_retry_pending_ = RequestVSync([this](Clock::time_point) {
                        metal_retry_pending_ = false;
                        RequestFrame();
                    });
                    if (!metal_retry_pending_) {
                        const auto owner = weak_from_this();
                        dispatch_after(
                            dispatch_time(DISPATCH_TIME_NOW, 16 * NSEC_PER_MSEC),
                            dispatch_get_main_queue(),
                            ^{
                              if (const auto window = owner.lock()) {
                                  window->RequestFrame();
                              }
                            });
                    }
                }
                return nullptr;
            }
        }

        /*
         * Keep the existing backing layer, view, responder and native subviews in place.
         */
        metal_.reset();
    }
    if (!raster_) {
        raster_ = std::make_unique<AppKitRasterRenderer>();
    }
#endif
    const bool opaque = window_.opaque;
    if (auto shared = shared_raster_.Acquire(metrics, opaque)) {
        return shared;
    }
    return raster_->Acquire(metrics, opaque);
}

#if defined(NXR_UI_APPKIT_METAL)
/**
 * @brief Submit a Metal drawable directly or hand CPU pixels to Core Animation.
 * @param surface Completed Skia frame.
 * @return True when the frame was submitted.
 */
bool AppKitWindow::PresentFrameSurface(SkSurface& surface) {
    if (!metal_ || raster_retry_) {
        return Window::PresentFrameSurface(surface);
    }
    const auto initial = first_frame_revealed_ ? std::nullopt : std::optional(GetFrameMetrics());
    if (metal_->Present(surface, weak_from_this(), initial)) {
        submitted_geometry_     = GetFrameMetrics();
        metal_geometry_pending_ = false;
        ApplyLiveFrame();
        if (HasPendingDisplayPaint() && !IsClosed() &&
            !static_cast<NXRDesktopView*>(content_view_)->live_resize_) {
            metal_->PrepareAnimatedDrawable();
        }
        return true;
    }
    if (metal_->IsValid()) {
        /*
         * A timeout leaves the previous contents attached until the next paced paint.
         */
        RequestFrame();
        return false;
    }

    /*
     * The current paint still has a Skia surface wrapping the native drawable.
     */
    RetryGeometryFrame();
    return false;
}
#endif

/**
 * @brief Release frame references after native submission or an aborted paint.
 */
void AppKitWindow::FinishFrameSurface() noexcept {
#if defined(NXR_UI_APPKIT_METAL)
    if (metal_ && !raster_retry_) {
        metal_->Finish();
        if (pending_live_frame_) {
            /*
             * A skipped live submission must keep both the previous pixels and their geometry.
             * The next display tick will acquire a texture for the latest pending dimensions.
             */
            metal_->UpdateGeometry(GetNativeMetrics(), content_view_.bounds);
        }
        return;
    }
#endif
    shared_raster_.Finish();
    raster_->Finish();
}

#if defined(NXR_UI_APPKIT_METAL)
/**
 * @brief Request a CPU recovery frame after a failed Metal command completes off-thread.
 */
void AppKitWindow::OnMetalSubmissionFailed() noexcept {
    if (metal_ && !IsClosed()) {
        metal_->Invalidate();
        RetryGeometryFrame();
    }
}
#endif

/**
 * @brief Restore window opacity once its backing contains the scene at the current size.
 * @param metrics Geometry of the completed drawable or committed raster.
 */
void AppKitWindow::RevealFirstFrame(WindowMetrics metrics) noexcept {
    if (!window_ || IsClosed() || first_frame_revealed_) {
        return;
    }
    const auto current = GetNativeMetrics();
    if (current.pixel_width_ != metrics.pixel_width_ ||
        current.pixel_height_ != metrics.pixel_height_ || current.scale_ != metrics.scale_) {
        /*
         * A resize or display change may finish between submission and native presentation.
         */
        RetryGeometryFrame();
        return;
    }
    first_frame_revealed_ = true;
    window_.alphaValue    = 1;
    if (!window_.opaque && window_.hasShadow) {
        [window_ invalidateShadow];
    }
}

/**
 * @brief Publish an immutable Skia frame to the render server.
 * @param pixels Borrowed top-down BGRA pixels.
 * @return True when the native layer received new contents.
 */
bool AppKitWindow::Present(const SkPixmap& pixels) {
    @autoreleasepool {
        auto* layer = content_view_.layer;
        if (!layer || !raster_) {
            return false;
        }
        const bool shared   = shared_raster_.HasFrame();
        const id   contents = shared ? (__bridge id)shared_raster_.Publish(pixels)
                                     : CFBridgingRelease(raster_->MakeImage(pixels));
        if (!contents) {
            if (shared) {
                RetryGeometryFrame();
            }
            return false;
        }
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer.contentsScale = window_.backingScaleFactor;
        layer.contents      = contents;
        submitted_geometry_ = GetFrameMetrics();
#if defined(NXR_UI_APPKIT_METAL)
        if (metal_) {
            metal_->ShowRaster();
        }
        metal_geometry_pending_ = false;
#endif
        ApplyLiveFrame();
        if (!first_frame_revealed_) {
            const auto owner   = weak_from_this();
            const auto metrics = GetNativeMetrics();
            [CATransaction setCompletionBlock:^{
              if (const auto window = std::static_pointer_cast<AppKitWindow>(owner.lock())) {
                  window->RevealFirstFrame(metrics);
              }
            }];
        }
        [CATransaction commit];
        if (shared) {
            shared_raster_.ObservePresentation();
            raster_->ReleaseCachedBuffers();
        }
        return true;
    }
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

/**
 * @brief Break the display-link retain cycle and close the native window.
 */
void AppKitWindow::DestroyNative() noexcept {
    if (!window_) {
        return;
    }
    NSWindow*  parent            = window_.parentWindow;
    const bool restoreOwnerFocus = IsModal() && window_.keyWindow && NSApp.active;
    UpdateNativeInputBlocked(false);
    if (@available(macOS 14, *)) {
        [display_link_ invalidate];
    }
    display_link_        = nil;
    display_link_screen_ = nil;
    if (video_display_link_) {
        CVDisplayLinkStop(video_display_link_);
        CVDisplayLinkRelease(video_display_link_);
        video_display_link_ = nullptr;
    }
    auto* view   = static_cast<NXRDesktopView*>(content_view_);
    view->owner_ = nullptr;
    [view unregisterDraggedTypes];
    [NSNotificationCenter.defaultCenter removeObserver:view];
    [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:view];
    window_.delegate = nil;
    [parent removeChildWindow:window_];
    [window_ close];
    if (restoreOwnerFocus && NSApp.active && parent.visible) {
        auto* ownerView = static_cast<NXRDesktopView*>(parent.delegate);
        auto* owner     = ownerView ? ownerView->owner_ : nullptr;

        /*
         * A close observer can open another modal. Leave its keyboard ownership intact.
         */
        if (owner && !owner->IsClosed() && !owner->IsInputBlocked()) {
            [parent makeKeyWindow];
        }
    }
#if defined(NXR_UI_APPKIT_METAL)
    metal_.reset();
#endif
    raster_.reset();
    content_view_ = nil;
    window_       = nil;
}

#pragma clang diagnostic pop

/**
 * @brief Forward a client-drawn caption control to AppKit.
 * @param action Window operation requested by the application.
 * @return True after delivery to the native window.
 */
bool AppKitWindow::PerformNativeFrameAction(WindowFrameAction action) {
    if (!window_) {
        return false;
    }
    if (action == WindowFrameAction::MINIMIZE || action == WindowFrameAction::MAXIMIZE ||
        action == WindowFrameAction::RESTORE || action == WindowFrameAction::TOGGLE_MAXIMIZE) {
        if (updating_layer_) {
            pending_frame_action_ = action;
            return true;
        }
        pending_frame_action_.reset();
    }
    switch (action) {
    case WindowFrameAction::MINIMIZE: [window_ miniaturize:nil]; return true;
    case WindowFrameAction::MAXIMIZE:
        if (window_.miniaturized) {
            [window_ deminiaturize:nil];
        }
        if (!window_.zoomed) {
            [window_ zoom:nil];
        }
        return true;
    case WindowFrameAction::RESTORE:
        if (window_.miniaturized) {
            [window_ deminiaturize:nil];
        } else if (window_.zoomed) {
            [window_ zoom:nil];
        }
        return true;
    case WindowFrameAction::ACTIVATE:        [window_ makeKeyAndOrderFront:nil]; return true;
    case WindowFrameAction::HIDE:            [window_ orderOut:nil]; return true;
    case WindowFrameAction::TOGGLE_MAXIMIZE: [window_ zoom:nil]; return true;
    case WindowFrameAction::BRING_TO_TOP:    [window_ orderFront:nil]; return true;
    case WindowFrameAction::CLOSE:           return false;
    }
    return false;
}

/**
 * @brief Select the native floating or normal stacking level.
 * @param enabled True to retain floating placement while the application is inactive.
 * @return True when the native window is available.
 */
bool AppKitWindow::SetNativeAlwaysOnTop(bool enabled) {
    if (!window_) {
        return false;
    }
    if ([window_ isKindOfClass:NSPanel.class]) {
        auto* panel             = static_cast<NSPanel*>(window_);
        panel.floatingPanel     = enabled;
        panel.hidesOnDeactivate = !enabled && !IsModal();
    }
    window_.level = enabled ? NSFloatingWindowLevel : NSNormalWindowLevel;
    return true;
}

}
