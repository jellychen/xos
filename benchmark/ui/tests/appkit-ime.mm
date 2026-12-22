/**
 * @file appkit-ime.mm
 * @brief Tests text composition through the real AppKit NSTextInputClient.
 */

#include "ui/view/controller/basic/text-field.h"
#include "ui/view/controller/basic/spin-box.h"
#include "ui/backend/platform/macos/appkit-clipboard.h"
#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/container/split-view.h"

#include "../../../common/functional/scope-exit.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/runtime.h>

#include <array>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <optional>

namespace XOS::UI {

namespace {

/**
 * @brief Captures AppKit conversion retirement and reproduces late text from the old editor.
 */
struct ImeSessionProbe {
    /**
     * @brief Client view for the two logical editors.
     */
    NSView<NSTextInputClient>* view_;

    /**
     * @brief Native context whose current conversion belongs to that view.
     */
    NSTextInputContext* context_;

    /**
     * @brief Number of times Cocoa was told to drop this view's conversion.
     */
    unsigned discards_ = 0;

    /**
     * @brief Whether all cancellation callbacks saw no exposed editor selection.
     */
    bool private_during_discard_ = true;
};

/**
 * @brief Borrowed fixture used only during the two temporary AppKit method replacements.
 */
thread_local ImeSessionProbe* imeProbe;

/**
 * @brief Exposes whether the editor retained a preedit after the native context was disabled.
 */
class ImeSessionEditor final : public TextField {
public:

    using TextField::HasMarkedText;

    /**
     * @brief Exercise scoped queries or require a full snapshot for the comparison run.
     * @param fullSnapshots True to resolve text and geometry for every request.
     */
    void SetFullSnapshots(bool fullSnapshots) noexcept {
        full_snapshots_ = fullSnapshots;
    }

protected:

    /**
     * @brief Return the requested snapshot or the full comparison snapshot.
     * @param query Scope selected by the native adapter.
     * @return Current editor context.
     */
    TextInputState QueryTextInputState(TextInputQuery query) const override {
        return TextField::QueryTextInputState(full_snapshots_ ? TextInputQuery::FULL : query);
    }

private:

    /**
     * @brief True for the full-snapshot comparison path.
     */
    bool full_snapshots_ = false;
};

/**
 * @brief Cocoa's conversion cancellation used by the test and every unrelated input context.
 */
IMP originalDiscard;

/**
 * @brief Cocoa's key interpretation used outside the fixture view.
 */
IMP originalInterpret;

/**
 * @brief Exercise an input source that sends edits back while Cocoa retires its conversion.
 * @param context Native input context receiving cancellation.
 * @param selector Original Cocoa method selector.
 */
void ObserveDiscard(NSTextInputContext* context, SEL selector) {
    if (imeProbe && context == imeProbe->context_) {
        ++imeProbe->discards_;
        imeProbe->private_during_discard_ &= [imeProbe->view_ selectedRange].location == NSNotFound;
        [imeProbe->view_ insertText:@"stale" replacementRange:NSMakeRange(NSNotFound, 0)];
        [imeProbe->view_ setMarkedText:@"old"
                         selectedRange:NSMakeRange(3, 0)
                      replacementRange:NSMakeRange(NSNotFound, 0)];
        [imeProbe->view_ unmarkText];
    }
    reinterpret_cast<void (*)(NSTextInputContext*, SEL)>(originalDiscard)(context, selector);
}

/**
 * @brief Simulate two editing callbacks generated in the same AppKit key interpretation.
 * @param view AppKit receiver of the native key batch.
 * @param selector Original Cocoa method selector.
 * @param events AppKit key events passed for interpretation.
 */
void DeliverImeBatch(NSView* view, SEL selector, NSArray<NSEvent*>* events) {
    if (imeProbe && view == imeProbe->view_) {
        [imeProbe->view_ insertText:@"!" replacementRange:NSMakeRange(NSNotFound, 0)];
        [imeProbe->view_ insertText:@"late" replacementRange:NSMakeRange(NSNotFound, 0)];
    } else {
        reinterpret_cast<void (*)(NSView*, SEL, NSArray<NSEvent*>*)>(originalInterpret)(
            view, selector, events);
    }
}

/**
 * @brief Find the fixture view without depending on asynchronous desktop activation.
 * @return Content view of the native integration window, or nil if it has closed.
 */
NSView* GetIntegrationView() {
    for (NSWindow* window in NSApp.windows) {
        if ([window.title isEqualToString:@"NXR UI integration check"]) {
            return window.contentView;
        }
    }
    return nil;
}

/**
 * @brief Distinguish an external application taking focus from a failed paint check.
 */
enum class CaretObservation {
    MATCHED,
    DEACTIVATED,
    FAILED
};

/**
 * @brief Give a fixture window real AppKit keyboard focus and observe the transition.
 * @param app Application pumping native events.
 * @param window Expected keyboard window.
 * @return True when AppKit activates the application and makes the window key.
 */
bool FocusWindow(Application& app, NSWindow* window) {
    using namespace std::chrono_literals;
    if (!window) {
        return false;
    }
    if (!NSApp.active) {
        if (@available(macOS 14, *)) {
            [NSApp activate];
        } else {
            [NSApp activateIgnoringOtherApps:YES];
        }
    }
    [window makeKeyAndOrderFront:nil];
    const auto deadline = Window::Clock::now() + 1s;
    while ((!NSApp.active || NSApp.keyWindow != window) && Window::Clock::now() < deadline &&
           app.Pump(15ms)) {
    }
    return NSApp.active && NSApp.keyWindow == window;
}

/**
 * @brief Wait for the current raster to show or hide the empty editor's insertion caret.
 * @param app Native application driving window frames.
 * @param view Fixture content view holding the editor's Skia image.
 * @param keyWindow Window whose active keyboard focus is required during the observation.
 * @param centerY Expected editor midpoint in logical client coordinates.
 * @param visible True when the caret should be painted at the first insertion position.
 * @param phase Check being measured, used to diagnose failures.
 * @param timeout Maximum time to wait for presentation.
 * @return Matching pixels, external deactivation or a failed frame expectation.
 */
CaretObservation WaitForCaret(
    Application&              app,
    NSView*                   view,
    NSWindow*                 keyWindow,
    float                     centerY,
    bool                      visible,
    std::string_view          phase,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(850)) {
    using namespace std::chrono_literals;
    const auto              sample   = [view convertSizeToBacking:NSMakeSize(8.25, centerY)];
    const auto              x        = static_cast<std::size_t>(sample.width);
    const auto              y        = static_cast<std::size_t>(sample.height);
    const auto              deadline = Window::Clock::now() + timeout;
    std::optional<unsigned> sampledBlue;
    id                      previous = nil;
    std::size_t             frames   = 0;
    while (Window::Clock::now() < deadline && app.Pump(15ms)) {
        if (!NSApp.active) {
            return CaretObservation::DEACTIVATED;
        }
        if (NSApp.keyWindow != keyWindow) {
            std::cerr << "Caret " << phase << " changed to an unexpected key window\n";
            return CaretObservation::FAILED;
        }
        const id contents = view.layer.contents;
        if (!contents || contents == previous) {
            continue;
        }
        previous = contents;
        ++frames;
        const auto image = (__bridge CGImageRef)contents;
        if (!image || CGImageGetBitsPerPixel(image) != 32 || x >= CGImageGetWidth(image) ||
            y >= CGImageGetHeight(image)) {
            continue;
        }
        if (const auto data = CGDataProviderCopyData(CGImageGetDataProvider(image))) {
            const auto offset = y * CGImageGetBytesPerRow(image) + x * 4;
            if (offset < static_cast<std::size_t>(CFDataGetLength(data))) {
                sampledBlue = CFDataGetBytePtr(data)[offset];
            }
            CFRelease(data);
            if (sampledBlue && (*sampledBlue < 100) == visible) {
                return CaretObservation::MATCHED;
            }
        }
    }
    std::cerr << "Caret " << phase << " timed out after " << frames << " observed frames, blue "
              << sampledBlue.value_or(256) << ", AppKit key " << view.window.keyWindow
              << ", app active " << NSApp.active << '\n';
    return CaretObservation::FAILED;
}

/**
 * @brief Verify the full blink cycle and an edit restart under one native keyboard focus.
 * @param app Application hosting the editor.
 * @param view Native view receiving frame contents.
 * @param field Hosted editor used for caret positioning and edits.
 * @return Result of the first failing phase, or success after the edit restart.
 */
CaretObservation ObserveCaretCycle(Application& app, NSView* view, TextField& field) {
    using namespace std::chrono_literals;
    field.SetSelection(0, 0);
    constexpr std::array phases{"initial show", "first hide", "second show", "second hide"};
    const auto           centerY = field.GetBounds().centerY();
    for (std::size_t phase = 0; phase < phases.size(); ++phase) {
        const auto result =
            WaitForCaret(app, view, view.window, centerY, phase % 2 == 0, phases[phase]);
        if (result != CaretObservation::MATCHED) {
            return result;
        }
    }
    field.SetSelection(0, 0);
    return WaitForCaret(app, view, view.window, centerY, true, "edit restart", 250ms);
}
}

/**
 * @brief Resolve and apply a native tracking event for a hosted control.
 * @param window Portable window receiving the resolved cursor.
 * @param point Client point in logical pixels.
 * @param expected Portable cursor expected for the tested region.
 * @return True when native tracking installs the corresponding AppKit cursor.
 */
bool CheckAppKitCursorUpdate(Window& window, SkPoint point, CursorKind expected) {
    @autoreleasepool {
        auto* view = GetIntegrationView();
        if (!view) {
            return false;
        }
        NSEvent* event = [NSEvent enterExitEventWithType:NSEventTypeCursorUpdate
                                                location:[view convertPoint:NSMakePoint(point.x(), point.y())
                                                                     toView:nil]
                                           modifierFlags:0
                                               timestamp:0
                                            windowNumber:view.window.windowNumber
                                                 context:nil
                                             eventNumber:0
                                          trackingNumber:0
                                                userData:nil];
        if (!event) {
            return false;
        }
        [view cursorUpdate:event];
        NSCursor* cursor = NSCursor.arrowCursor;
        if (expected == CursorKind::TEXT) {
            cursor = NSCursor.IBeamCursor;
        } else if (expected == CursorKind::COL_RESIZE) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            cursor = NSCursor.resizeLeftRightCursor;
#pragma clang diagnostic pop
        }
        return window.GetCursor().shape_ == expected && NSCursor.currentCursor == cursor;
    }
}

/**
 * @brief Verify the caret against presented pixels after both edits and real key-window changes.
 * @param app Application hosting the fixture.
 * @param field Focused test editor.
 * @return True when the caret alternates and a new caret position restores it immediately.
 */
bool CheckAppKitCaret(Application& app, TextField& field) {
    using namespace std::chrono_literals;
    @autoreleasepool {
        auto* view = GetIntegrationView();
        if (!view || !field.SetText("")) {
            return false;
        }
        auto result = CaretObservation::DEACTIVATED;
        for (int attempt = 0; attempt < 2 && result == CaretObservation::DEACTIVATED; ++attempt) {
            if (!FocusWindow(app, view.window)) {
                std::cerr << "Could not activate the AppKit caret fixture\n";
                return false;
            }
            result = ObserveCaretCycle(app, view, field);
        }
        if (result == CaretObservation::DEACTIVATED) {
            std::cerr << "AppKit deactivated during both caret runs\n";
        }
        if (result != CaretObservation::MATCHED) {
            return false;
        }

        auto peer = app.OpenWindow(
            {.title_       = "NXR caret focus peer",
             .width_       = 120,
             .height_      = 100,
             .render_mode_ = RenderMode::CPU});
        if (!peer) {
            return false;
        }
        NSWindow* nativePeer = nil;
        for (NSWindow* native in NSApp.windows) {
            if ([native.title isEqualToString:@"NXR caret focus peer"]) {
                nativePeer = native;
                break;
            }
        }
        const auto centerY = field.GetBounds().centerY();
        const bool hidden =
            FocusWindow(app, nativePeer) &&
            WaitForCaret(app, view, nativePeer, centerY, false, "focus loss", 250ms) ==
                CaretObservation::MATCHED;
        peer->Close();
        return hidden && FocusWindow(app, view.window) &&
               WaitForCaret(app, view, view.window, centerY, true, "focus return", 250ms) ==
                   CaretObservation::MATCHED;
    }
}

/**
 * @brief Focus the integration window before starting native keyboard-dependent checks.
 * @param app Application pumping AppKit activation events.
 * @return True when the integration window is the active AppKit keyboard recipient.
 */
bool FocusAppKitIntegrationWindow(Application& app) {
    return FocusWindow(app, GetIntegrationView().window);
}

/**
 * @brief Deliver an Enter or Escape command to the actual AppKit keyboard recipient.
 * @param app Application pumping native activation.
 * @param title Window title unique to the fixture.
 * @param enter True to submit, false to cancel.
 * @return True when the target window obtained focus and received the selector.
 */
bool SendAppKitDialogCommand(Application& app, std::string_view title, bool enter) {
    NSString* name = [[NSString alloc] initWithBytes:title.data()
                                              length:title.size()
                                            encoding:NSUTF8StringEncoding];
    for (NSWindow* window in NSApp.windows) {
        if (window.isVisible && [window.title isEqualToString:name] && FocusWindow(app, window)) {
            const SEL command = enter ? @selector(insertNewline:) : @selector(cancelOperation:);
            [window.contentView doCommandBySelector:command];
            return true;
        }
    }
    return false;
}

/**
 * @brief Deliver native marked text and a committed Chinese candidate through AppKit.
 * @param app Application driving the native keyboard focus transition.
 * @param field Focused input view attached to the active test window.
 * @return True if AppKit preedit, commit and candidate anchor reach the view.
 */
bool CheckAppKitIme(Application& app, TextField& field) {
    @autoreleasepool {
        auto* view = GetIntegrationView();
        if (!view || ![view conformsToProtocol:@protocol(NSTextInputClient)]) {
            std::cerr << "AppKit IME fixture has no native text input client\n";
            return false;
        }
        if (!FocusWindow(app, view.window)) {
            std::cerr << "AppKit IME fixture did not acquire keyboard focus, app active "
                      << NSApp.active << ", visible " << view.window.visible << ", eligible "
                      << view.window.canBecomeKeyWindow << ", fixture window "
                      << view.window.windowNumber << ", key window " << NSApp.keyWindow.windowNumber
                      << '\n';
            return false;
        }
        id<NSTextInputClient> input = static_cast<id<NSTextInputClient>>(view);
        [input setMarkedText:@"ni"
               selectedRange:NSMakeRange(2, 0)
            replacementRange:NSMakeRange(NSNotFound, 0)];
        if (![input hasMarkedText] || !field.GetText().empty() ||
            !NSEqualRanges([input selectedRange], NSMakeRange(2, 0))) {
            const auto selection = [input selectedRange];
            std::cerr << "AppKit preedit did not expose the marked selection, marked "
                      << [input hasMarkedText] << ", selection " << selection.location << ':'
                      << selection.length << ", key window " << view.window.keyWindow << '\n';
            return false;
        }
        const auto candidate = [input firstRectForCharacterRange:[input markedRange]
                                                     actualRange:nullptr];
        [input insertText:@"你" replacementRange:[input markedRange]];
        if ([input hasMarkedText] || field.GetText() != "你" || candidate.size.height <= 0 ||
            !field.SetText("one two")) {
            std::cerr << "AppKit candidate did not commit or provide geometry, marked " <<
                [input hasMarkedText] << ", candidate height " << candidate.size.height << '\n';
            return false;
        }
        field.SetSelection(0, 0);
        [input doCommandBySelector:@selector(moveWordForward:)];
        if (!NSEqualRanges([input selectedRange], NSMakeRange(3, 0))) {
            std::cerr << "AppKit moveWordForward did not move to the first word's end\n";
            return false;
        }
        [input doCommandBySelector:@selector(moveWordForward:)];
        [input doCommandBySelector:@selector(moveWordBackwardAndModifySelection:)];
        if (!NSEqualRanges([input selectedRange], NSMakeRange(4, 3))) {
            std::cerr
                << "AppKit moveWordBackwardAndModifySelection did not select the second word\n";
            return false;
        }
        [input doCommandBySelector:@selector(deleteWordBackward:)];
        if (field.GetText() != "one ") {
            std::cerr << "AppKit deleteWordBackward did not remove the selected word\n";
            return false;
        }
        [input doCommandBySelector:@selector(undo:)];
        if (field.GetText() != "one two") {
            std::cerr << "AppKit undo did not restore the deleted word\n";
            return false;
        }
        return true;
    }
}

/**
 * @brief Verify AppKit conversion confirmation, editor switches and native keyboard focus loss.
 * @param app Application providing the native view and key-window transitions.
 * @return True when edits, undo and native conversion state remain with their respective editors.
 */
bool CheckAppKitImeSessions(Application& app) {
    @autoreleasepool {
        auto window = app.OpenWindow(
            {.title_       = "NXR UI integration check",
             .width_       = 400,
             .height_      = 170,
             .resizable_   = false,
             .borderless_  = true,
             .draggable_   = false,
             .render_mode_ = RenderMode::CPU});
        auto  root   = std::make_shared<ElementGroup>();
        auto  first  = std::make_shared<ImeSessionEditor>();
        auto  second = std::make_shared<ImeSessionEditor>();
        auto* view   = static_cast<NSView<NSTextInputClient>*>(GetIntegrationView());
        if (!window || !root->AddChild(first) || !root->AddChild(second) ||
            !FocusWindow(app, view.window)) {
            return false;
        }
        auto host = ElementHost::Attach(window, root);
        root->Layout(SkSize::Make(400, 170));
        if (!host || !first->RequestFocus() || !first->SetText("A😎B") ||
            !second->SetText("other") || !view.inputContext) {
            return false;
        }
        const auto mark = [&](NSString* text) {
            [view setMarkedText:text
                   selectedRange:NSMakeRange(text.length, 0)
                replacementRange:NSMakeRange(NSNotFound, 0)];
        };
        first->SetSelection(1, 3);
        mark(@"你好");
        [view unmarkText];
        const bool confirmed = first->GetText() == "A你好B" && !first->HasMarkedText() &&
                               host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                               first->GetText() == "A😎B" &&
                               NSEqualRanges(view.selectedRange, NSMakeRange(1, 2));

        ImeSessionProbe probe{.view_ = view, .context_ = view.inputContext};
        const auto      discard =
            class_getInstanceMethod(probe.context_.class, @selector(discardMarkedText));
        const auto interpret = class_getInstanceMethod(view.class, @selector(interpretKeyEvents:));
        originalDiscard      = method_getImplementation(discard);
        originalInterpret    = method_getImplementation(interpret);
        imeProbe             = &probe;
        method_setImplementation(discard, reinterpret_cast<IMP>(ObserveDiscard));
        method_setImplementation(interpret, reinterpret_cast<IMP>(DeliverImeBatch));
        const XOS::Common::ScopeExit restore([&]() noexcept {
            method_setImplementation(interpret, originalInterpret);
            method_setImplementation(discard, originalDiscard);
            imeProbe = nullptr;
        });

        mark(@"ni");
        const auto beforeSwitch = probe.discards_;
        const bool switched     = second->RequestFocus() && probe.discards_ == beforeSwitch + 1 &&
                              !first->HasMarkedText() && !second->HasMarkedText() &&
                              first->GetText() == "A😎B" && second->GetText() == "other";

        const bool reset = first->RequestFocus() && first->SetText("start");
        first->SetSelection(5, 5);
        bool changedFocus = false;
        first->SetOnTextChanged([&](TextField&) { changedFocus = second->RequestFocus(); });
        auto* key = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                     location:NSZeroPoint
                                modifierFlags:0
                                    timestamp:0
                                 windowNumber:view.window.windowNumber
                                      context:nil
                                   characters:@"!"
                  charactersIgnoringModifiers:@"!"
                                    isARepeat:NO
                                      keyCode:kVK_ANSI_1];
        [view keyDown:key];
        first->SetOnTextChanged({});
        const bool isolated = reset && changedFocus && first->GetText() == "start!" &&
                              second->GetText() == "other" && !second->HasMarkedText();

        mark(@"pending");
        const auto beforeBlur = probe.discards_;
        NSWindow*  native     = view.window;
        auto       peer =
            app.OpenWindow({.title_ = "NXR IME focus peer", .render_mode_ = RenderMode::CPU});
        NSWindow* nativePeer = nil;
        for (NSWindow* candidate in NSApp.windows) {
            if ([candidate.title isEqualToString:@"NXR IME focus peer"]) {
                nativePeer = candidate;
                break;
            }
        }
        const bool lostFocus = peer && FocusWindow(app, nativePeer);
        [view insertText:@"after blur" replacementRange:NSMakeRange(NSNotFound, 0)];
        // An editing selector can arrive after the window loses focus, just like a commit.
        [view doCommandBySelector:@selector(selectAll:)];
        [view doCommandBySelector:@selector(deleteBackward:)];
        const bool cleared = lostFocus && !second->HasMarkedText() &&
                             second->GetText() == "other" && probe.discards_ > beforeBlur &&
                             probe.private_during_discard_;
        if (peer) {
            peer->Close();
        }
        const bool regained = FocusWindow(app, native);
        mark(@"new");
        [view insertText:@"新" replacementRange:view.markedRange];
        const bool resumed = regained && !second->HasMarkedText() && second->GetText() == "other新";
        window->Close();
        if (!confirmed || !switched || !isolated || !cleared || !resumed) {
            std::cerr << "AppKit IME: confirmed=" << confirmed << " switched=" << switched
                      << " isolated=" << isolated << " cleared on blur=" << cleared
                      << " resumed=" << resumed << '\n';
        }
        return confirmed && switched && isolated && cleared && resumed;
    }
}

/**
 * @brief Measure AppKit selection and commit callbacks against a half-million-character editor.
 * @param app Application providing the real NSTextInputClient view.
 * @param output Destination for callback and candidate layout timings.
 * @return True if the selection, marked replacement, surrounding text and caret remain correct.
 */
bool CheckAppKitLargeInputQueries(Application& app, std::ostream& output) {
    @autoreleasepool {
        auto window = app.OpenWindow(
            {.title_       = "NXR UI integration check",
             .width_       = 720,
             .height_      = 480,
             .render_mode_ = RenderMode::CPU});
        auto  field = std::make_shared<ImeSessionEditor>();
        auto  host  = ElementHost::Attach(window, field);
        auto* view  = static_cast<NSView<NSTextInputClient>*>(GetIntegrationView());
        if (!host || !view || !FocusWindow(app, view.window) || !field->RequestFocus() ||
            !field->SetMultiline(true)) {
            return false;
        }
        field->Layout(SkSize::Make(720, 480));
        std::string tail;
        tail.reserve(1500000);
        for (int index = 0; index < 500000; ++index) {
            tail += "文";
        }
        const auto document = "A😎Z" + tail;
        const auto elapsed  = [](Window::Clock::time_point start) {
            return std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count();
        };
        for (const bool full : {true, false}) {
            // Commit distinct display text so each first geometry query needs a new shape.
            const auto committed = (full ? "A字Z" : "A文Z") + tail;
            field->SetFullSnapshots(full);
            if (!field->SetText(document)) {
                return false;
            }
            field->SetSelection(1, 3);
            [view setMarkedText:@"候補候"
                   selectedRange:NSMakeRange(2, 0)
                replacementRange:NSMakeRange(1, 2)];
            const auto range = view.markedRange;
            if (!view.hasMarkedText || !NSEqualRanges(range, NSMakeRange(1, 3))) {
                return false;
            }
            std::array<double, 64> selection{};
            for (auto& sample : selection) {
                const auto selectionStart = Window::Clock::now();
                const auto selected       = [view selectedRange];
                sample                    = elapsed(selectionStart);
                if (!NSEqualRanges(selected, NSMakeRange(3, 0))) {
                    return false;
                }
            }
            std::ranges::sort(selection);
            NSRange    returned{};
            const auto nearby      = [view attributedSubstringForProposedRange:NSMakeRange(0, 5)
                                                              actualRange:&returned];
            const auto commitStart = Window::Clock::now();
            [view insertText:full ? @"字" : @"文" replacementRange:range];
            const auto commitMs       = elapsed(commitStart);
            const auto selected       = view.selectedRange;
            const auto candidateStart = Window::Clock::now();
            const auto candidate   = [view firstRectForCharacterRange:selected actualRange:nullptr];
            const auto candidateMs = elapsed(candidateStart);
            if (!NSEqualRanges(returned, NSMakeRange(0, 5)) ||
                ![nearby.string isEqualToString:@"A候補候Z"] || view.hasMarkedText ||
                !NSEqualRanges(selected, NSMakeRange(2, 0)) || candidate.size.height <= 1 ||
                field->GetText() != committed) {
                return false;
            }
            output << (full ? "Full" : "Scoped") << " AppKit editor query (ms), selection p50 "
                   << selection[selection.size() / 2] << ", commit callback " << commitMs
                   << ", immediate candidate " << candidateMs << '\n';
        }
        if (!field->SetText(document)) {
            return false;
        }
        field->SetSelection(1, 3);
        const auto rect = [&] {
            return [view firstRectForCharacterRange:view.selectedRange actualRange:nullptr];
        };
        const auto original = rect();
        [view setMarkedText:@"候補候"
               selectedRange:NSMakeRange(3, 0)
            replacementRange:NSMakeRange(1, 2)];
        const auto markedRange = view.markedRange;
        const auto preview     = rect();
        if (!view.hasMarkedText || !NSEqualRanges(markedRange, NSMakeRange(1, 3)) ||
            field->GetText() != document || preview.size.height <= 1) {
            return false;
        }
        const auto confirmStart = Window::Clock::now();
        [view insertText:@"候補候" replacementRange:markedRange];
        const auto confirmed     = rect();
        const auto confirmMs     = elapsed(confirmStart);
        const auto confirmedText = "A候補候Z" + tail;
        if (view.hasMarkedText || !NSEqualRanges(view.selectedRange, NSMakeRange(4, 0)) ||
            !NSEqualRects(confirmed, preview) || field->GetText() != confirmedText) {
            return false;
        }
        const auto undoStart = Window::Clock::now();
        [view doCommandBySelector:@selector(undo:)];
        const auto undone = rect();
        const auto undoMs = elapsed(undoStart);
        if (!NSEqualRanges(view.selectedRange, NSMakeRange(1, 2)) ||
            !NSEqualRects(undone, original) || field->GetText() != document) {
            return false;
        }
        const auto redoStart = Window::Clock::now();
        [view doCommandBySelector:@selector(redo:)];
        const auto redone = rect();
        const auto redoMs = elapsed(redoStart);
        if (!NSEqualRanges(view.selectedRange, NSMakeRange(4, 0)) ||
            !NSEqualRects(redone, preview) || field->GetText() != confirmedText) {
            return false;
        }
        output << "Previously measured AppKit editor geometry (ms), confirm " << confirmMs
               << ", undo " << undoMs << ", redo " << redoMs << '\n';
        window->Close();
        return true;
    }
}

/**
 * @brief Query AppKit's candidate position immediately after each native edit command.
 * @param field Focused editor that receives the native input commands.
 * @return True when two emoji advance the caret and Left returns it to their shared boundary.
 */
bool CheckAppKitEmojiCaret(TextField& field) {
    @autoreleasepool {
        auto* view = GetIntegrationView();
        if (!view || ![view conformsToProtocol:@protocol(NSTextInputClient)] ||
            !field.SetText("")) {
            return false;
        }
        id<NSTextInputClient> input  = static_cast<id<NSTextInputClient>>(view);
        const auto            sample = [&](NSUInteger offset) -> std::optional<CGFloat> {
            const auto range = [input selectedRange];
            if (!NSEqualRanges(range, NSMakeRange(offset, 0))) {
                return std::nullopt;
            }
            return NSMinX([input firstRectForCharacterRange:range actualRange:nullptr]);
        };
        const auto start = sample(0);
        [input insertText:@"😎" replacementRange:NSMakeRange(NSNotFound, 0)];
        const auto first = sample(2);
        [input insertText:@"😎" replacementRange:NSMakeRange(NSNotFound, 0)];
        const auto end = sample(4);
        [input doCommandBySelector:@selector(moveLeft:)];
        const auto middle = sample(2);
        return start && first && end && middle && field.GetText() == "😎😎" && *start < *first &&
               *first < *end && std::abs(*middle - *first) < 0.75;
    }
}

/**
 * @brief Exercise AppKit marked text, numeric submission and native keyboard stepping.
 * @param spin Hosted decimal stepper with a focused editor and range from minus one to one.
 * @return True when AppKit converts the draft and step into the expected committed values.
 */
bool CheckAppKitSpinBox(SpinBox& spin) {
    @autoreleasepool {
        auto* view = GetIntegrationView();
        if (!view || ![view conformsToProtocol:@protocol(NSTextInputClient)]) {
            return false;
        }
        id<NSTextInputClient> input = static_cast<id<NSTextInputClient>>(view);
        [input setMarkedText:@"-0.125"
               selectedRange:NSMakeRange(6, 0)
            replacementRange:NSMakeRange(0, 4)];
        if (![input hasMarkedText] || spin.GetValue() != 0 ||
            !NSEqualRanges([input markedRange], NSMakeRange(0, 6)) ||
            !NSEqualRanges([input selectedRange], NSMakeRange(6, 0))) {
            return false;
        }
        [input insertText:@"-0.125" replacementRange:[input markedRange]];
        [input doCommandBySelector:@selector(insertNewline:)];
        if ([input hasMarkedText] || spin.GetValue() != -0.13) {
            return false;
        }
        [input doCommandBySelector:@selector(moveUp:)];
        return spin.GetValue() == 0.87;
    }
}

/**
 * @brief Send the AppKit arrow event through the non-editor keyboard path of a live window.
 * @param split Hosted splitter with keyboard focus and at least two laid-out panes.
 * @return True when the native arrow increases the first pane's weight.
 */
bool CheckAppKitSplitKeyboard(SplitView& split) {
    @autoreleasepool {
        auto* view = GetIntegrationView();
        if (!view) {
            return false;
        }
        auto pane = std::dynamic_pointer_cast<SplitPane>(split.GetChildren().front());
        if (!pane) {
            return false;
        }
        const auto before     = pane->GetWeight();
        NSString*  characters = [NSString stringWithFormat:@"%C", (unichar)NSRightArrowFunctionKey];
        NSEvent*   event      = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                          location:NSZeroPoint
                                     modifierFlags:0
                                         timestamp:0
                                      windowNumber:view.window.windowNumber
                                           context:nil
                                        characters:characters
                       charactersIgnoringModifiers:characters
                                         isARepeat:NO
                                           keyCode:kVK_RightArrow];
        if (!event) {
            return false;
        }
        [view keyDown:event];
        return pane->GetWeight() > before;
    }
}

/**
 * @brief Verify borderless and owned utility windows through their live AppKit properties.
 * @return True when both requested native styles are applied.
 */
bool CheckAppKitWindowStyles() {
    @autoreleasepool {
        NSWindow* owner = nil;
        NSWindow* tool  = nil;
        for (NSWindow* window in NSApp.windows) {
            if ([window.title isEqualToString:@"NXR UI integration check"]) {
                owner = window;
            } else if ([window.title isEqualToString:@"NXR UI utility check"]) {
                tool = window;
            }
        }
        return owner && tool && !(owner.styleMask & NSWindowStyleMaskTitled) &&
               !(owner.styleMask & NSWindowStyleMaskResizable) && !owner.movable &&
               tool.parentWindow == owner && tool.canBecomeKeyWindow && !tool.canBecomeMainWindow &&
               [tool isKindOfClass:NSPanel.class];
    }
}

/**
 * @brief Check that a custom title area still uses AppKit's window controls.
 * @param app Application under test.
 * @return True for a titled window with a transparent title bar and native close button.
 */
bool CheckAppKitTitlebarExtension(Application& app) {
    @autoreleasepool {
        const auto window = app.OpenWindow({
            .title_ = "NXR AppKit custom title bar",
            .width_ = 220,
            .height_ = 150,
            .render_mode_ = RenderMode::CPU,
            .custom_title_bar_ = true,
        });
        if (!window) {
            return false;
        }
        const auto result = [&] {
            for (NSWindow* native in NSApp.windows) {
                if ([native.title isEqualToString:@"NXR AppKit custom title bar"]) {
                    constexpr auto style = NSWindowStyleMaskTitled | NSWindowStyleMaskFullSizeContentView;
                    const auto controls = window->GetTitleBarButtonsBounds();
                    return !controls.isEmpty() && controls.left() >= 0 && controls.top() >= 0 &&
                           controls.right() <= 220 && !window->GetAppearance().client_title_bar_required_ &&
                           (native.styleMask & style) == style &&
                           native.titleVisibility == NSWindowTitleHidden &&
                           native.titlebarAppearsTransparent &&
                           [native standardWindowButton:NSWindowCloseButton] != nil;
                }
            }
            return false;
        }();
        window->Close();
        return result;
    }
}

/**
 * @brief Verify AppKit frame transitions, floating levels and one-time ordering.
 * @param app Application under test.
 * @return True when the live windows reflect the requested native actions.
 */
bool CheckAppKitWindowActions(Application& app) {
    @autoreleasepool {
        auto window = app.OpenWindow({.title_ = "NXR AppKit frame actions", .always_on_top_ = true});
        auto tool = app.OpenWindow({.title_ = "NXR AppKit stacking tool", .tool_window_ = true});
        auto frameless = app.OpenWindow({
            .title_ = "NXR AppKit resizable frameless",
            .width_ = 180,
            .height_ = 120,
            .borderless_ = true,
            .render_mode_ = RenderMode::CPU,
        });
        NSWindow* native = nil;
        NSWindow* panel  = nil;
        NSWindow* custom = nil;
        for (NSWindow* candidate in NSApp.windows) {
            if ([candidate.title isEqualToString:@"NXR AppKit frame actions"]) {
                native = candidate;
            } else if ([candidate.title isEqualToString:@"NXR AppKit stacking tool"]) {
                panel = candidate;
            } else if ([candidate.title isEqualToString:@"NXR AppKit resizable frameless"]) {
                custom = candidate;
            }
        }
        const auto observed = [](bool match, const char* operation) {
            if (!match) {
                std::cerr << "AppKit window did not apply " << operation << '\n';
            }
            return match;
        };
        const auto wait = [&](auto predicate) {
            using namespace std::chrono_literals;
            const auto deadline = Window::Clock::now() + 2s;
            while (!predicate() && Window::Clock::now() < deadline && app.Pump(20ms)) {
            }
            return predicate();
        };
        const bool valid = observed(window && tool && native && panel, "window creation") &&
                           observed(frameless && custom && !custom.hasShadow &&
                                        !(custom.styleMask & NSWindowStyleMaskTitled) &&
                                        (custom.styleMask & NSWindowStyleMaskResizable),
                                    "shadow-free resizable frameless style") &&
                           observed(native.level == NSFloatingWindowLevel &&
                                        window->SetAlwaysOnTop(false) &&
                                        native.level == NSNormalWindowLevel,
                                    "initial and runtime topmost levels") &&
                           observed(tool->SetAlwaysOnTop(true) &&
                                        panel.level == NSFloatingWindowLevel &&
                                        !panel.hidesOnDeactivate && tool->SetAlwaysOnTop(false) &&
                                        panel.level == NSNormalWindowLevel,
                                    "tool window ordering") &&
                           observed(window->BringToTop() && native.orderedIndex < panel.orderedIndex,
                                    "one-time ordering") &&
                           observed(window->Maximize() && native.zoomed, "maximization") &&
                           observed(window->Minimize() && wait([&] { return native.miniaturized; }),
                                    "minimization") &&
                           observed(window->Restore() &&
                                        wait([&] { return !native.miniaturized && native.zoomed; }),
                                    "restoration from minimization") &&
                           observed(window->Restore() && !native.zoomed, "restoration from zoom");
        if (tool) {
            tool->Close();
        }
        if (frameless) {
            frameless->Close();
        }
        return window && window->RequestClose() && valid;
    }
}

/**
 * @brief Exercise a native control on the modal owner's exposed area.
 * @param app Application that dispatches the queued mouse press and release.
 * @param blocked True while the owner has a live modal.
 * @return True when the owner still wins hit testing and the control follows modal policy.
 */
bool CheckAppKitModalInput(Application& app, bool blocked) {
    @autoreleasepool {
        auto* view = GetIntegrationView();
        auto* owner = view.window;
        if (!owner || owner.ignoresMouseEvents) {
            return false;
        }
        /*
         * Owner-modal panels accept keyboard input but stay out of the Window
         * menu and the normal document cycling order.
         */
        if (blocked) {
            bool found = false;
            for (NSWindow* child in owner.childWindows) {
                if ([child.title isEqualToString:@"NXR UI modal check"]) {
                    found = [child isKindOfClass:NSPanel.class] && child.canBecomeKeyWindow &&
                            !child.canBecomeMainWindow && child.excludedFromWindowsMenu &&
                            (child.collectionBehavior & NSWindowCollectionBehaviorIgnoresCycle);
                }
            }
            if (!found) {
                return false;
            }
        }
        auto* button = [NSButton checkboxWithTitle:@"Modal input probe" target:nil action:NULL];
        // The modal and the tool are centered. Leave the probe in the owner's exposed edge.
        button.frame = NSMakeRect(12, view.isFlipped ? NSHeight(view.bounds) - 40 : 18, 84, 22);
        [view addSubview:button];
        const auto where = [view convertPoint:NSMakePoint(NSMinX(button.frame) + 8,
                                                         NSMidY(button.frame))
                                       toView:nil];
        const auto point = [owner convertPointToScreen:where];
        const auto hit = [NSWindow windowNumberAtPoint:point belowWindowWithWindowNumber:0];
        if (hit != owner.windowNumber) {
            [button removeFromSuperview];
            return false;
        }
        NSWindow* focused = NSApp.keyWindow;
        for (const auto type : {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp}) {
            NSEvent* event = [NSEvent mouseEventWithType:type
                                              location:where
                                         modifierFlags:0
                                             timestamp:0
                                          windowNumber:hit
                                               context:nil
                                           eventNumber:0
                                            clickCount:1
                                              pressure:1];
            [NSApp postEvent:event atStart:NO];
        }
        const bool pumped = app.Pump(std::chrono::milliseconds(60));
        const bool delivered = button.state == NSControlStateValueOn;
        [button removeFromSuperview];
        return pumped && delivered != blocked && (!blocked || NSApp.keyWindow == focused);
    }
}

/**
 * @brief Verify the actual AppKit clipboard adapter on a private native pasteboard.
 * @return True when plain Unicode text round-trips through the native OS API.
 */
bool CheckAppKitClipboard() {
    @autoreleasepool {
        auto*      board   = [NSPasteboard pasteboardWithUniqueName];
        const auto missing = Detail::ReadAppKitClipboard(board);
        const bool accepted =
            Detail::WriteAppKitClipboard(board, u"剪贴板\nUnicode 👩‍💻");
        const auto text = Detail::ReadAppKitClipboard(board);
        [board releaseGlobally];
        return !missing && accepted && text && *text == u"剪贴板\nUnicode 👩‍💻";
    }
}

}
