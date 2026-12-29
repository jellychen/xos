/**
 * @file ui-tests.cc
 * @brief Exercises declarative desktop UI and optional native display timing.
 */

#include "../rich-editor-document.h"
#include "../frame-interval.h"

#include "common/files/temporary-directory.h"
#include "common/strings/base64.h"
#include "ui/view/animation/affine-interpolation.h"
#include "ui/view/animation/animation-timeline.h"
#include "ui/view/animation/frame-clock.h"
#include "ui/view/attr/desktop-theme.h"
#include "ui/view/attr/theme-bindings.h"
#include "ui/view/controller/ext/sublime-editor-theme.h"
#include "ui/ui.h"
#include "ui/builder/view-factory.h"
#include "ui/backend/application.h"
#include "ui/backend/key-event.h"
#include "ui/backend/unicode.h"
#include "ui/backend/platform/linux/wayland/frame-timestamp.h"
#include "ui/backend/platform/linux/wayland/key-repeat.h"
#include "ui/backend/platform/windows/win32-dpi.h"
#include "ui/backend/utf8-surrounding-text.h"
#include "ui/backend/window-options.h"
#include "ui/renderer/text/text-layout.h"
#include "ui/renderer/text/text-paragraph.h"
#include "ui/view/controller/basic/text-block-layout.h"
#include "ui/view/controller/basic/text-word-navigation.h"
#include "ui/view/controller/ext/markdown-parser.h"
#include "ui/renderer/tile/tile-cache.h"
#include "ui/view/views.h"
#include "builder-probe.h"
#include "frame-deadline-probe.h"
#include "../large-editor-document.h"
#include "../sublime-editor-document.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode.h"

#include "common/thread/event-looper.h"
#include "common/thread/post-task-and-reply.h"
#include "common/thread/stop-source.h"
#include "common/thread/task-thread.h"

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <string_view>
#include <thread>
#include <typeinfo>
#include <utility>

namespace XOS::UI {

/**
 * @brief Measure native display-paced scrolling in a five-million-character editor.
 * @param app Native desktop session on the current thread.
 * @param mode Required renderer of the submitted frames.
 * @param document Empty for numbered lines or "single-paragraph" for one wrapped paragraph.
 * @return True when the native frame and caret checks pass.
 */
bool CheckNativeLargeEditor(Application& app, RenderMode mode, std::string_view document);

/**
 * @brief Exercise wheel damping while an editor receives native display frames.
 * @param app Current native application.
 * @return True when delayed wheel updates and direct device deltas behave as configured.
 */
bool CheckNativeEditorScroll(Application& app);

/**
 * @brief Measure and verify twenty thousand simultaneous visible draws.
 * @param output Stream receiving frame times.
 * @param extended True for fifty thousand simultaneously visible elements.
 * @return True if all reference pixels and draw counts match.
 */
bool CheckDensePaint(std::ostream& output, bool extended);

/**
 * @brief Measure raw Yoga layout and element-tree synchronization in a dense scene.
 * @param output Stream receiving layout timings.
 * @return True when the measured resizes and style edits produce the expected geometry.
 */
bool CheckDenseLayout(std::ostream& output);

/**
 * @brief Measure a changing grid in a native window at the display cadence.
 * @param app Native application for the selected window system.
 * @param output Stream receiving per-phase frame timings.
 * @param extended True for fifty thousand simultaneously visible elements.
 * @param mode Skia renderer required by the benchmark.
 * @param scene Workload to measure, or the interactive tiled grid.
 * @return True if every sample exercises the requested workload.
 */
bool CheckNativeDensePaint(
    Application&     app,
    std::ostream&    output,
    bool             extended,
    RenderMode       mode,
    std::string_view scene);

/**
 * @brief Compare batched and individual opaque fills on compatible GPU surfaces.
 * @param canvas Live canvas from a GPU window.
 * @return True if the two rendering paths produce the same pixels.
 */
bool CheckNativeSolidRects(SkCanvas& canvas);

/**
 * @brief Verify tile damage and subpixel alignment at integer and fractional scales.
 * @param canvas Canvas used to create compatible test surfaces.
 * @return True when the cached pixels match direct rendering.
 */
bool CheckTileDamageAndScale(SkCanvas& canvas);

/**
 * @brief Measure direct drawing, tile reuse and tile rebuilding on a common workload.
 * @param output Stream receiving frame times.
 * @return True when all paths pass the pixel checks.
 */
bool CheckTilePaint(std::ostream& output);

/**
 * @brief Compare the cumulative height index with a direct reference model.
 * @return True when batch changes, lookup and append agree with the reference.
 */
bool CheckListHeightIndex();

/**
 * @brief Measure cumulative height updates separately from layout and drawing.
 * @param output Stream receiving per-update timings.
 * @return True when the measured workload produces the expected geometry.
 */
bool CheckListHeightPerformance(std::ostream& output);

int RunNativeWebViewChecks(int argc, char** argv);

/**
 * @brief Verify GIF loading and frame disposal on a raster or GPU target.
 * @param destination Optional GPU surface provider.
 * @return True when the expected frames are reproduced.
 */
bool CheckGifView(SkCanvas* destination);

/** @brief Exercise local and archived UI resources through the same component APIs. */
bool CheckAssets();

/**
 * @brief Verify chart data, hit testing and painting on the active renderer.
 * @param destination Optional GPU surface provider.
 * @return True when the chart geometry and pixels match.
 */
bool CheckCharts(SkCanvas* destination);

/**
 * @brief Verify charts in a native window with the requested renderer.
 * @param kind Native window backend to exercise.
 * @param mode Required render mode for submitted frames.
 * @return True when rendering and hosted interaction both pass.
 */
bool CheckNativeCharts(BackendKind kind, RenderMode mode);

/**
 * @brief Measure dense scatter preparation, picking and cached painting.
 * @return True when the benchmark draws and picks the expected points.
 */
bool BenchmarkCharts();

/**
 * @brief Verify GIF timing with a native window's repaint loop.
 * @param kind Desktop backend under test.
 * @return True when the GIF plays both passes and emits completion once.
 */
bool CheckNativeGifView(BackendKind kind);

/**
 * @brief Verify a million-node tree with bounded viewport work and deep disclosure.
 * @return True when the tree fixtures pass.
 */
bool CheckTreeView();

/**
 * @brief Validate the tree on an actual native display and renderer.
 * @param kind Desktop backend.
 * @param mode Expected render mode.
 * @return True when native viewport frames pass.
 */
bool CheckNativeTreeView(BackendKind kind, RenderMode mode);

#if defined(__linux__)
/**
 * @brief Check the native descriptor wait and the separate GLib dispatch phase.
 * @return True on successful readiness and callback ordering.
 */
bool CheckLinuxEventPoll();
#endif

#if defined(__APPLE__)
/**
 * @brief Route Quartz contact and momentum packets through a real AppKit drawing view.
 * @param app Native AppKit application.
 * @return True when momentum stays in the accepting viewport and ends on the native phase.
 */
bool CheckAppKitCommandMenu();
bool CheckAppKitScrollRouting(Application& app);

/**
 * @brief Exercise composition through a real native AppKit text input client.
 * @param app Application pumping native keyboard focus events.
 * @param field Focused hosted editor.
 * @return True when native text composition commits successfully.
 */
bool CheckAppKitIme(Application& app, TextField& field);

/**
 * @brief Acquire the real AppKit key window for the integration fixture.
 * @param app Application pumping activation and window events.
 * @return True when the fixture can receive keyboard input.
 */
bool FocusAppKitIntegrationWindow(Application& app);

/**
 * @brief Exercise Cocoa conversion confirmation and native or logical focus boundaries.
 * @param app Application hosting the native text input client.
 * @return True when late edits cannot reach the next editor and confirmation is undoable.
 */
bool CheckAppKitImeSessions(Application& app);

/**
 * @brief Measure native input callbacks on a half-million-character editor.
 * @param app Application providing the native editor window.
 * @param output Destination for native callback timings.
 * @return True when both full and scoped snapshots produce the expected editor state.
 */
bool CheckAppKitLargeInputQueries(Application& app, std::ostream& output);

/**
 * @brief Exercise live Skia controls through the native AppKit accessibility protocol.
 * @param app Application hosting test elements.
 * @return True when the system sees correct semantic data and working actions.
 */
bool CheckAppKitAccessibility(Application& app);

/**
 * @brief Check shaped emoji caret placement through the native input client before painting.
 * @param field Focused editor receiving AppKit input.
 * @return True if the native insertion point follows the emoji boundaries.
 */
bool CheckAppKitEmojiCaret(TextField& field);

/**
 * @brief Verify native AppKit tracking installs the cursor for the hosted control.
 * @param window Window receiving the resolved hover cursor.
 * @param point Position in window-local logical pixels.
 * @param expected Cursor chosen by the control at that point.
 * @return True when the corresponding AppKit cursor is installed.
 */
bool CheckAppKitCursorUpdate(Window& window, SkPoint point, CursorKind expected);

/**
 * @brief Exercise native caret blinking through the presented AppKit backing image.
 * @param app Application hosting the native editor.
 * @param field Focused hosted editor.
 * @return True when the caret blinks and reappears after an edit action.
 */
bool CheckAppKitCaret(Application& app, TextField& field);

/**
 * @brief Exercise a decimal stepper through the current AppKit text input client.
 * @param spin Hosted decimal stepper receiving native input.
 * @return True when native composition and commands commit the expected values.
 */
bool CheckAppKitSpinBox(SpinBox& spin);

/**
 * @brief Route an AppKit arrow through a focused non-editor control.
 * @param split Hosted splitter with a visible divider.
 * @return True if the platform event adjusts the split.
 */
bool CheckAppKitSplitKeyboard(SplitView& split);

/**
 * @brief Validate two actual AppKit windows against their requested native style.
 * @return True when the fixed borderless window and its utility panel are configured.
 */
bool CheckAppKitWindowStyles();

/** @brief Verify AppKit retains its controls around a custom title area. */
bool CheckAppKitTitlebarExtension(Application& app);

/**
 * @brief Check native stacking, minimization and zoom from the window facade.
 * @param app Application hosting the test windows.
 * @return True when AppKit applies the requested actions.
 */
bool CheckAppKitWindowActions(Application& app);

/**
 * @brief Verify a three-level menu opens and closes real AppKit tool panels.
 * @param app Application hosting the native menu owner.
 * @return True after hovering and activating the nested command.
 */
bool CheckAppKitMenuCascade(Application& app);

/**
 * @brief Check native hit testing and dispatch on the visible modal owner.
 * @param app Application dispatching the native event queue.
 * @param blocked True while a modal blocks the owner.
 * @return True when the owner keeps its hit area and enforces modal input policy.
 */
bool CheckAppKitModalInput(Application& app, bool blocked);

/**
 * @brief Exercise the actual AppKit clipboard adapter without using the user's clipboard.
 * @return True when the private pasteboard round-trip succeeds.
 */
bool CheckAppKitClipboard();

/**
 * @brief Exercise rendering and timers inside AppKit's tracking mode.
 * @param app Current native test application.
 * @return True if tracking mode handles layout and presentation at each size.
 */
bool CheckAppKitLiveResize(Application& app);

/**
 * @brief Check complete viewport coverage across native maximize and restore.
 * @param app Current native test application.
 * @param mode Requested renderer.
 * @return True if all client quadrants are drawn and presented at each size.
 */
bool CheckAppKitMaximizedFrame(Application& app, RenderMode mode);

/**
 * @brief Check an explicit CPU choice and the GPU default on separate transparent AppKit windows.
 * @param app AppKit test application.
 * @return True when both modes submit frames and preserve per-pixel alpha after resize.
 */
bool CheckAppKitLayeredRenderers(Application& app);

/**
 * @brief Check native visual-effect materials with both AppKit drawing paths.
 * @param app AppKit test application.
 * @return True when the backgrounds stay under the foreground after appearance and size changes.
 */
bool CheckAppKitVisualEffects(Application& app);

/**
 * @brief Exercise the AppKit file-URL destination callback.
 * @param app Native AppKit test application.
 * @return True when only an opted-in destination receives the offered paths.
 */
bool CheckAppKitFileDrop(Application& app);

/**
 * @brief Check temporary Metal drawable loss and raster recovery on the original AppKit window.
 * @param app Application providing the native desktop and display events.
 * @return True when the view presents after transient and permanent failures.
 */
bool CheckAppKitMetalRecovery(Application& app);

/**
 * @brief Exercise a native WebKit child alongside the Skia window content.
 * @param app Current native test application.
 * @return True when HTML rendering, layout and browser detachment succeed.
 */
bool CheckAppKitWebView(Application& app);

/**
 * @brief Check geometry, keyboard focus and retirement of a native AppKit dropdown.
 * @param app Application hosting the native windows.
 * @param failure Receives the phase that failed, when applicable.
 * @return True when the menu follows its anchor and dismisses correctly.
 */
bool CheckAppKitToolPopup(Application& app, std::string_view& failure);

/**
 * @brief Verify a visible non-key window still receives native display ticks.
 * @param app Live AppKit event-loop owner.
 * @return True when consecutive paced frames are drawn in the non-key window.
 */
bool CheckAppKitNonKeyDisplayClock(Application& app);

/**
 * @brief Deliver the native AppKit selector for Enter or Escape to a message box.
 * @param app Application pumping native activation events.
 * @param title Window title unique to the fixture.
 * @param enter True to submit, false to cancel.
 * @return True when the target window received the selector.
 */
bool SendAppKitDialogCommand(Application& app, std::string_view title, bool enter);
#elif defined(_WIN32)
/**
 * @brief Verify normal and layered Win32 presentation from the paint procedure.
 * @param app Current native test application.
 * @return True when the native pump handles layout, presentation and timers.
 */
bool CheckWin32Paint(Application& app);

/**
 * @brief Check desktop pixels while a client is still painting its new frame.
 * @param app Application owning the Win32 test window.
 * @return True if the desktop covered the newly exposed client edges.
 */
bool CheckWin32ResizeCoverage(Application& app);

/**
 * @brief Verify one transparent Win32 presentation path through native resize.
 * @param app Current native test application.
 * @param mode Required renderer for each submitted frame.
 * @return True for a working native paint and resize path in that mode.
 */
bool CheckWin32LayeredPaint(Application& app, RenderMode mode);

/**
 * @brief Verify the stacking and show state of a native Win32 window.
 * @param app Application owning the HWND.
 * @return True when native state transitions match the window facade requests.
 */
bool CheckWin32WindowActions(Application& app);

/**
 * @brief Check native background materials and ordinary chrome on Win32.
 * @param app Application providing window and message services.
 * @return True when both DWM material choices submit usable client frames.
 */
bool CheckWin32Backdrops(Application& app);

/**
 * @brief Verify that the Win32 owner enforces modal input and caption policy.
 * @param blocked True while a modal blocks the owner.
 * @return True when the HWND follows that policy.
 */
bool CheckWin32ModalInput(bool blocked);

/**
 * @brief Verify native UTF-16 input stays with its original Win32 editor.
 * @param app Current native test application.
 * @return True when logical and native focus transitions discard partial characters.
 */
bool CheckWin32Input(Application& app);

/**
 * @brief Check the wheel unit conversion without modifying desktop preferences.
 * @return True when signed steps, page mode and zero settings are correctly translated.
 */
bool CheckWin32WheelPolicy();

/**
 * @brief Exercise a Win32 viewport through wheel and primary pointer messages.
 * @param app Application providing the Win32 test window.
 * @return True when native wheel routing, capture cancellation and drag handoff match.
 */
bool CheckWin32Pointer(Application& app);

/**
 * @brief Exercise the window's native UI Automation fragment from a client apartment.
 * @param app Application supplying the Win32 fixture window.
 * @return True when controls and logical rows respond through native UI Automation.
 */
bool CheckWin32Accessibility(Application& app);
#elif defined(__linux__)
/**
 * @brief Verify native window ordering and state under an EWMH window manager.
 * @return True when the manager applies the requested window actions.
 */
bool CheckX11WindowActions();

/**
 * @brief Verify X11 client chrome can hand an edge drag to the window manager.
 * @return True when resize hits the configured limits and a fixed window still receives clicks.
 */
bool CheckX11ClientFrameResize();

/**
 * @brief Retire native X11 windows from inside a synchronized frame callback.
 * @return True when the nested pump keeps the remaining event queue usable.
 */
bool CheckX11PresentReentrancy();

/**
 * @brief Confirm a window can still repaint after the X server fails to provide native ticks.
 * @param rejectRequest True to inject a server error and verify recovery on remap.
 * @return True when repainting and any requested native clock recovery succeed.
 */
bool CheckX11UnavailablePresentClock(bool rejectRequest);

/**
 * @brief Inspect the X11 drawable pixels before and after a GPU window resize.
 * @return True when both native buffers contain the expected image.
 */
bool CheckX11PresentedPixels();

/**
 * @brief Verify full and partial transparency on the CPU and GPU X11 drawables.
 * @return True when both native frame transports retain premultiplied alpha.
 */
bool CheckX11LayeredPixels();

/**
 * @brief Check that buffered X11 resize and exposure events draw the latest geometry once.
 * @return True when one final-size frame was submitted.
 */
bool CheckX11ResizeBurst();

/**
 * @brief Change the desktop DPI on a private X11 server with an open window.
 * @return True when layout, input and window metrics follow the desktop DPI.
 */
bool CheckX11DpiChange();

/**
 * @brief Exercise the X11 keyboard and local Compose path.
 * @return True when input, focus navigation and undo work through native events.
 */
bool CheckX11Input();

/**
 * @brief Verify exactly one native delivery per X11 wheel and XInput2 valuator sample.
 * @param precise True when a virtual high-resolution input device supplies the samples.
 * @return True when the real window and list received the correct movement.
 */
bool CheckX11Scroll(std::string_view mode);

/**
 * @brief Exercise Wayland keyboard events from a nested Weston session.
 * @return True when native key and Compose input stay with the intended editor.
 */
bool CheckWaylandInput();

/**
 * @brief Verify per-window renderer selection with alpha under a Wayland compositor.
 * @return True after CPU and GPU frames have been submitted.
 */
bool CheckWaylandLayeredRenderers();

/**
 * @brief Exercise text-input-v3 transactions and native keyboard focus on a private compositor.
 * @return True when native composition, undo and focus isolation checks pass.
 */
bool CheckWaylandIme();

/**
 * @brief Verify Wayland configure coalescing and shared-buffer recovery on a private server.
 * @param renderer Requested Skia renderer for the resize fixture.
 * @param layered True to require an alpha-capable buffer with premultiplied pixels.
 * @param fractional True to negotiate native per-surface fractional scale.
 * @return True after the expected surfaces were submitted and a native callback delivered.
 */
bool CheckWaylandConfigure(RenderMode renderer, bool layered, bool fractional);

/**
 * @brief Inject an EGL failure during native drawing and check raster recovery.
 * @param backend Linux desktop backend being exercised.
 * @param phase Native call and mapping stage at which to fail.
 * @return True when the window continues with CPU drawing and native display callbacks.
 */
bool CheckEglRecovery(BackendKind backend, std::string_view phase);
#endif

namespace {

/**
 * @brief Provides a headless window for portable component tests.
 */
class TestWindow : public Window {
public:

    /**
     * @brief Create an in-memory window facade.
     * @param options Common window properties, including the interactive drag policy.
     * @param updateQuery Context pushed after host frames and editing operations.
     * @param displayClock True to accept explicitly advanced test display ticks.
     */
    explicit TestWindow(
        const WindowOptions& options      = {},
        TextInputQuery       updateQuery  = TextInputQuery::FULL,
        bool                 displayClock = false)
        : Window(options), update_query_(updateQuery), display_clock_(displayClock) {
    }

    /**
     * @brief Dispatch input through the real platform facade press guard.
     * @param event Synthetic mouse event in logical pixels.
     */
    void SendPointer(PointerEvent event) {
        DispatchPointer(event);
    }

    void SendPointerLeave() { DispatchPointerLeave(); }

    /**
     * @brief Reproduce a platform keyboard-focus transition.
     * @param focused True while the window is the native keyboard recipient.
     */
    void SendKeyboardFocus(bool focused) {
        SetNativeKeyboardFocus(focused);
    }

    void SetTestDark(bool dark) noexcept {
        SetNativeAppearance({.dark_ = dark});
    }

    /**
     * @brief Deliver a desktop motion preference through the window facade.
     * @param reduced True to request static interaction feedback.
     */
    void SetTestReducedMotion(bool reduced) noexcept {
        SetNativeAppearance({.reduced_motion_ = reduced});
    }

    /**
     * @brief Exercise the platform paint entry point with a controllable submission result.
     * @param submit True when the test backend should accept the frame.
     */
    void PaintForTest(bool submit = true) noexcept {
        present_test_frame_ = submit;
        PaintFromNativeCallback(true);
        present_test_frame_ = true;
    }

    /**
     * @brief Simulate a native geometry notification.
     * @param metrics New physical size and scale of the native window.
     * @param notify False to model a geometry notification delayed until after drawing.
     */
    void SetTestGeometry(WindowMetrics metrics, bool notify = true) noexcept {
        metrics_ = metrics;
        if (notify) {
            RequestGeometryFrame();
        }
    }

    /**
     * @brief Run an event when the next paint allocates a backing.
     * @param action One-shot event on the UI thread.
     */
    void OnNextSurfaceAllocation(std::function<void()> action) {
        surface_action_ = std::move(action);
    }

    /**
     * @brief Deliver a display tick before the benchmark samples the drawable.
     */
    void SignalTestFrame() noexcept {
        SignalVSync();
    }

    /**
     * @brief Return the number of semantic updates sent to the test backend.
     * @return Count of committed accessibility tree notifications.
     */
    [[nodiscard]] int GetAccessibilityUpdateCount() const noexcept {
        return accessibility_updates_;
    }

    /**
     * @brief Show how many presses reached the native move implementation.
     * @return Number of native moves attempted.
     */
    [[nodiscard]] int GetMoveCount() const noexcept {
        return moves_;
    }

    /**
     * @brief Get the current test clipboard value.
     * @return Borrowed clipboard text.
     */
    [[nodiscard]] std::u16string_view GetClipboard() const noexcept {
        return clipboard_;
    }

    /**
     * @brief Allow or reject writes to exercise cut error handling.
     * @param writable True for successful writes.
     */
    void SetClipboardWritable(bool writable) noexcept {
        writable_ = writable;
    }

    /**
     * @brief Deliver the pending clipboard result after any intervening editor actions.
     */
    void DeliverClipboard() {
        if (auto callback = std::exchange(read_, {})) {
            callback(clipboard_);
        }
    }

private:

    /**
     * @brief Accept a title without a native window.
     * @param title Unused title.
     */
    void SetNativeTitle(std::string_view title) override {
        static_cast<void>(title);
    }

    /**
     * @brief Return the synthetic test viewport.
     * @return Current simulated drawable geometry.
     */
    WindowMetrics GetNativeMetrics() const noexcept override {
        return metrics_;
    }

    /**
     * @brief Deliver a synthetic nested event while allocating a native backing.
     * @param width Physical target width.
     * @param height Physical target height.
     * @return Raster allocated for the original request.
     */
    sk_sp<SkSurface> CreateSurface(int width, int height) override {
        if (auto action = std::exchange(surface_action_, {})) {
            action();
        }
        return Window::CreateSurface(width, height);
    }

    /**
     * @brief Report whether the fixture accepts manually delivered display ticks.
     * @return True for a paced fixture.
     */
    bool HasNativeVSync() const noexcept override {
        return display_clock_;
    }

    /**
     * @brief Accept a request for the next manually delivered display tick.
     * @return True for a paced fixture.
     */
    bool ArmVSync() override {
        return display_clock_;
    }

    /**
     * @brief Accept a completed raster.
     * @param pixels Borrowed raster.
     * @return True to acknowledge the complete test frame.
     */
    [[nodiscard]] bool Present(const SkPixmap& pixels) override {
        static_cast<void>(pixels);
        return present_test_frame_;
    }

    /**
     * @brief Record the publication of one committed accessibility update.
     */
    void OnAccessibilityTreeChanged() noexcept override {
        ++accessibility_updates_;
    }

    /**
     * @brief Complete synthetic window teardown.
     */
    void DestroyNative() noexcept override {
    }

    /**
     * @brief Request the configured context for a simulated platform input update.
     * @return Scope of the editor snapshot pushed by the host.
     */
    TextInputQuery GetTextInputUpdateQuery() const noexcept override {
        return update_query_;
    }

    /**
     * @brief Record the native move operation selected by the host.
     * @return True to consume the pointer press.
     */
    bool BeginNativeMove() override {
        ++moves_;
        return true;
    }

    /**
     * @brief Save the current selection to the simulated clipboard if writable.
     * @param text Borrowed UTF-16 contents.
     * @return True when the clipboard accepts the text.
     */
    bool SetNativeClipboardText(std::u16string_view text) override {
        if (!writable_) {
            return false;
        }
        clipboard_ = text;
        return true;
    }

    /**
     * @brief Store the read callback to mimic an asynchronous Linux clipboard response.
     * @param callback Result callback.
     * @return True when accepted.
     */
    bool RequestNativeClipboardText(ClipboardTextCallback callback) override {
        read_ = std::move(callback);
        return true;
    }

    /**
     * @brief Context requested by the simulated platform on input updates.
     */
    TextInputQuery update_query_;

    /**
     * @brief Whether the fixture accepts requests and manually delivered display ticks.
     */
    bool display_clock_;

    /**
     * @brief Current synthetic drawable geometry.
     */
    WindowMetrics metrics_{320, 240, 1, 0};

    /**
     * @brief Optional event fired during the next backing allocation.
     */
    std::function<void()> surface_action_;

    /**
     * @brief Count of accepted synthetic native moves.
     */
    int moves_ = 0;

    /**
     * @brief Number of committed accessibility tree notifications.
     */
    int accessibility_updates_ = 0;

    /**
     * @brief Whether the headless backend accepts the current test frame.
     */
    bool present_test_frame_ = true;

    /**
     * @brief Most recently published test clipboard value.
     */
    std::u16string clipboard_;

    /**
     * @brief Pending asynchronous test clipboard callback.
     */
    ClipboardTextCallback read_;

    /**
     * @brief True while the fake clipboard accepts writes.
     */
    bool writable_ = true;
};

/**
 * @brief End the test on the first failed condition.
 * @param passed Test condition.
 * @param issue Message to print on failure.
 */
void Require(bool passed, std::string_view issue) {
    if (!passed) {
        std::cerr << issue << '\n';
        std::exit(1);
    }
}

/** @brief Preserve a 60-to-120 Hz monitor transition under irregular message delivery. */
void CheckDisplayClock() {
    using namespace std::chrono_literals;
    Detail::FrameClock animation;
    const auto origin = Window::Clock::time_point{} + 1s;
    FrameSubmission frame{};
    frame.display_paced_ = true;
    frame.draw_started_ = origin + 12ms;
    frame.submitted_ = origin + 16ms;
    auto& tick = frame.display_tick_.emplace();
    tick.requested_ = origin - 5ms;
    tick.posted_ = origin - 1ms;
    tick.received_ = origin + 8ms;
    auto gap = Sample::FrameInterval::Measure(origin, frame);
    Require(gap && gap->before_request == 0ms && gap->wait == 0ms && gap->delivery == 8ms &&
            gap->dispatch == 4ms && gap->draw == 4ms, "exclude wait hidden by the preceding submission");
    tick.requested_ = origin + 3ms;
    tick.posted_.reset();
    gap = Sample::FrameInterval::Measure(origin, frame);
    Require(gap && gap->before_request == 3ms && gap->wait == 5ms && !gap->delivery &&
            gap->dispatch == 4ms && gap->draw == 4ms, "use combined tick wait without a worker timestamp");
    frame.display_paced_ = false;
    Require(!Sample::FrameInterval::Measure(origin, frame), "ignore unpaced resize paints");
    Require(animation.Sample(origin, origin + 5ms, true) == origin &&
            animation.Sample({}, origin + 18ms, true) == origin &&
            animation.Sample(origin + 16ms, origin + 20ms, true) == origin + 16ms,
            "an extra native paint must not run ahead of the next display sample");
    Require(animation.Sample({}, origin + 100ms, true) == origin + 100ms &&
            animation.Sample(origin + 90ms, origin + 101ms, true) == origin + 100ms &&
            animation.Sample({}, origin + 102ms, false) == origin + 102ms,
            "animation time stays monotonic after missed ticks and clock loss");
    for (int hz : {60, 90, 120, 144}) {
        Detail::FrameClock paced;
        const auto timeout = std::chrono::nanoseconds(3000000000LL / hz);
        Require(paced.Sample(origin, origin, true, hz) == origin &&
                paced.Sample({}, origin + timeout - 1us, true, hz) == origin &&
                paced.Sample(origin, origin + timeout + 1us, true, hz) == origin + timeout + 1us &&
                paced.Sample(origin + timeout + 2ms, origin + timeout + 3ms, true, hz) ==
                    origin + timeout + 2ms,
                "hold resize paints, release stale ticks in three refreshes and resume pacing");
    }
    Detail::DisplayClock clock;
    const auto start = Window::Clock::time_point{} + 4s;
    Require(clock.Sample(2000000, start) == start &&
            clock.Sample(2016667, start + 22ms) == start + 16667us,
            "use native display intervals despite delayed UI dispatch");
    Require(clock.Sample(2033334, start + 32ms) == start + 32ms,
            "keep a deadline for the current display tick immediately eligible");
    clock.ResetSource();
    Require(clock.Sample(300, start + 40ms) == start + 40ms &&
            clock.Sample(8633, start + 51ms) == start + 48333us,
            "rebase a new output epoch and immediately use its 120 Hz interval");
    Require(clock.Sample(UINT64_MAX, start + 58ms) == start + 58ms &&
            clock.Sample({}, start + 66ms) == start + 66ms,
            "recover from a discontinuous or missing display server timestamp");
}

/**
 * @brief Check compositor timestamp rollover, equal samples and clock discontinuities.
 */
void CheckWaylandFrameTimestamp() {
    std::optional<std::uint64_t> last;
    const auto                   first =
        Detail::UpdateWaylandFrameTimestamp(last, std::numeric_limits<std::uint32_t>::max() - 7);
    const auto wrapped = Detail::UpdateWaylandFrameTimestamp(last, 8);
    Require(
        first && wrapped && *wrapped - *first == 16000 &&
            Detail::UpdateWaylandFrameTimestamp(last, 8) == wrapped,
        "unwrap Wayland frame milliseconds without inventing extra elapsed time");
    Require(
        !Detail::UpdateWaylandFrameTimestamp(last, 7) &&
            Detail::UpdateWaylandFrameTimestamp(last, 23) == 23000,
        "omit a discontinuous Wayland sample and resume in the new clock domain");
}

/**
 * @brief Check Wayland repeat deadlines and cancellation with a deterministic clock.
 */
void CheckWaylandKeyRepeatSchedule() {
    using namespace std::chrono_literals;
    Detail::WaylandKeyRepeat repeat;
    const auto               start = Detail::WaylandKeyRepeat::Clock::time_point{};
    repeat.Press(14, 1, start);
    Require(!repeat.GetDeadline(), "wait for compositor preferences before repeating a key");

    repeat.Configure(25, 120, start);
    repeat.Press(14, 1, start);
    Require(
        repeat.GetDeadline() == start + 120ms && !repeat.Take(start + 119ms, 1) &&
            repeat.Take(start + 120ms, 1) == 14 && repeat.GetDeadline() == start + 160ms,
        "apply the compositor's initial delay and period");
    Require(
        repeat.Take(start + 310ms, 1) == 14 && repeat.GetDeadline() == start + 320ms &&
            !repeat.Take(start + 310ms, 1),
        "resume on the original cadence without sending a backlog");

    repeat.Press(30, 1, start + 310ms);
    repeat.Release(14);
    Require(repeat.Take(start + 430ms, 1) == 30, "release only the matching held key");
    repeat.Release(30);
    Require(!repeat.GetDeadline(), "stop repeating immediately after release");
    repeat.Press(14, 1, start);
    Require(
        !repeat.Take(start + 120ms, 2) && !repeat.GetDeadline(),
        "discard the held key when the original editor loses focus");

    repeat.Press(14, 2, start);
    Require(repeat.Take(start + 120ms, 2) == 14, "arm repeats in the new focus session");
    repeat.Configure(20, 200, start + 140ms);
    Require(repeat.GetDeadline() == start + 190ms, "honor changed compositor repeat settings");
    repeat.Configure(0, 200, start + 145ms);
    Require(!repeat.GetDeadline(), "stop repeating when the compositor disables it");
}

/** @brief Simulate asynchronous browser frames independently of the host's resize rate. */
class SceneBrowser final : public Detail::NativeWebView {
public:
    void Place(const SkRect& bounds, const SkRect& clip, float scale) override {
        scale_  = scale;
        bounds_ = bounds;
        clip_   = clip;
    }
    void Navigate(std::string_view, bool) override {}
    bool SetUserAgent(std::string_view) override { return true; }
    bool Perform(Command) override { return false; }
    WebNavigationState GetNavigationState() const override { return {}; }
    void SetNavigationCallbacks(NavigationPolicy, NavigationObserver) override {}
    bool EvaluateJavaScript(std::string_view, ScriptCallback) override { return false; }
    void Focus() override {}
    bool ComposesInScene() const noexcept override { return scene_; }
    sk_sp<SkImage> PrepareScene(SkCanvas&) override { return image_; }

    float          scale_  = 0;
    bool           scene_  = true;
    SkRect         bounds_ = SkRect::MakeEmpty();
    SkRect         clip_   = SkRect::MakeEmpty();
    sk_sp<SkImage> image_;
};

class BrowserWindow final : public TestWindow {
public:
    std::shared_ptr<SceneBrowser> browser_ = std::make_shared<SceneBrowser>();

    std::shared_ptr<Detail::NativeWebView> CreateNativeWebView(
        Detail::NativeWebView::ReadyCallback ready) override {
        ready(true);
        return browser_;
    }
};

/** @brief Measure the cost of resolving a nested browser through transformed clips. */
void BenchmarkWebPlacement() {
    auto window = std::make_shared<BrowserWindow>();
    window->browser_->scene_ = false;
    auto root = std::make_shared<ElementGroup>();
    auto leaf = root;
    for (int i = 0; i < 64; ++i) {
        auto group = std::make_shared<ElementGroup>();
        group->SetSize("100%", "100%");
        if (i % 8 == 0) {
            group->SetTransform(SkMatrix::Translate(1, 0));
        }
        Require(leaf->AddChild(group), "nest a web viewport");
        leaf = group;
    }
    auto view = std::make_shared<WebView>();
    view->SetSize("100%", "100%");
    Require(leaf->AddChild(view), "mount nested web viewport");
    auto host = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(160, 120));
    host->SetDrawTimingEnabled(true);
    std::array<double, 512> samples;
    for (auto& us : samples) {
        host->Draw(*surface->getCanvas(), {160, 120, 1, 60});
        us = std::chrono::duration<double, std::micro>(
            host->GetLastDrawTiming()->native_children_).count();
    }
    Require(window->browser_->bounds_ == SkRect::MakeXYWH(8, 0, 160, 120) &&
                window->browser_->clip_ == SkRect::MakeXYWH(8, 0, 152, 120),
            "resolve the unclipped browser viewport and intersect every ancestor");
    std::ranges::sort(samples);
    std::cout << "WebView 64 nested groups, placement p50 " << samples[samples.size() / 2]
              << " us, p95 " << samples[samples.size() * 95 / 100] << " us\n";
}

/** @brief Old browser content stays at its original logical size until replacement. */
void CheckSceneWebResize() {
    auto window  = std::make_shared<BrowserWindow>();
    auto view    = std::make_shared<WebView>();
    auto host    = ElementHost::Attach(window, view);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(240, 120));
    auto page    = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(100, 80));
    page->getCanvas()->clear(SK_ColorRED);
    page->getCanvas()->clipRect(SkRect::MakeWH(40, 80));
    page->getCanvas()->clear(SK_ColorBLUE);
    window->browser_->image_ = page->makeImageSnapshot();
    const auto draw = [&](int width, int height, float scale) {
        auto& canvas = *surface->getCanvas();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clear(SK_ColorWHITE);
        canvas.scale(scale, scale);
        host->Draw(canvas, {width, height, scale, 60});
    };
    SkPixmap pixels;
    draw(100, 80, 1);
    Require(host->NeedsPaintOnWindowMove(), "keep native browser placement current on desktop moves");
    Require(surface->peekPixels(&pixels) && pixels.getColor(39, 20) == SK_ColorBLUE &&
                pixels.getColor(40, 20) == SK_ColorRED, "paint the initial browser marker");
    draw(200, 80, 1);
    Require(surface->peekPixels(&pixels) && pixels.getColor(40, 20) == SK_ColorRED &&
                pixels.getColor(100, 20) == SK_ColorWHITE,
            "never stretch an old browser frame to fill a wider window");
    draw(120, 100, 2);
    Require(surface->peekPixels(&pixels) && pixels.getColor(70, 20) == SK_ColorBLUE &&
                pixels.getColor(90, 20) == SK_ColorRED && pixels.getColor(120, 20) == SK_ColorWHITE,
            "retain logical size and clip old browser pixels on a smaller high-DPI viewport");
    page = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 100));
    page->getCanvas()->clear(SK_ColorGREEN);
    window->browser_->image_ = page->makeImageSnapshot();
    draw(120, 100, 2);
    Require(surface->peekPixels(&pixels) && pixels.getColor(119, 99) == SK_ColorGREEN &&
                pixels.getColor(120, 99) == SK_ColorWHITE,
            "replace retained content with the matching browser frame");
    Require(window->browser_->scale_ == 2 && window->browser_->bounds_ == SkRect::MakeWH(60,50),
            "scene browser receives the new display density");
    draw(120, 100, 1.25f);
    Require(window->browser_->scale_ == 1.25f && window->browser_->bounds_ == SkRect::MakeWH(96,80),
            "a fixed physical extent still changes the browser viewport");
    window->browser_->scene_ = false;
    draw(144, 120, 1.5f);
    Require(window->browser_->scale_ == 1.5f && window->browser_->bounds_ == SkRect::MakeWH(96,80) &&
                window->browser_->clip_ == window->browser_->bounds_,
            "native browser receives new density even at the same logical viewport");
}

/**
 * @brief Keep a declarative browser in layout when its native runtime is unavailable.
 */
void CheckUnavailableWebView() {
    std::string   error;
    LayoutOptions options;
    options.directory_ = std::filesystem::path("assets");
    auto root          = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex><WebView id="browser" width="180" height="90" src="https://example.com/" /></Flex>)",
        options,
        error));
    Require(static_cast<bool>(root), error);
    auto browser = std::dynamic_pointer_cast<WebView>(root->FindViewById("browser"));
    auto host    = ElementHost::Attach(std::make_shared<TestWindow>(), root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(
        browser && host && surface && !browser->SetUrl("unsupported://test"),
        "build a WebView with a supported document source");
    host->Draw(*surface->getCanvas(), {320, 240, 1});
    Require(
        browser->GetBounds().height() == 90 && browser->GetStatus() == WebView::Status::UNAVAILABLE,
        "preserve layout and report the unavailable browser");
    Require(root->RemoveChild(*browser) == browser, "detach the browser element");
    host->Draw(*surface->getCanvas(), {320, 240, 1});
    Require(browser->GetStatus() == WebView::Status::DETACHED, "retire the browser registration");
}

/**
 * @brief Verify nested transform order, pointer localization and cached repaint damage.
 */
void CheckElementTransforms() {
    std::string error;
    auto        root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(<Flex width="100%" height="100%" background="#FFFFFF">
             <Flex id="group" position="absolute" left="20" top="20" width="120" height="120"
                   transform="translate(30px, 20px)">
               <View id="target" position="absolute" left="10" top="10" width="20" height="12"
                     background="#20A050" transform-origin="0px 0px" transform="rotate(90deg) scale(2)" />
             </Flex>
           </Flex>)xml",
        {},
        error));
    Require(static_cast<bool>(root), error);
    auto group  = root->FindViewById("group");
    auto child  = root->FindViewById("target");
    auto window = std::make_shared<TestWindow>();
    Require(!window->PickElement({52, 60}), "return no component without a window client");
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(group && child && host && surface, "attach the transformed scene");
    Require(!window->PickElement({52, 60}), "return no component before the first layout");
    root->SetTileCaching(true);
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {320, 240, 1}); };
    draw();
    draw();
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "read transformed output");
    constexpr auto kGreen = SkColorSetRGB(32, 160, 80);
    Require(
        pixels.getColor(52, 60) == kGreen && pixels.getColor(67, 60) == SK_ColorWHITE,
        "paint translated, rotated and scaled content in CSS order");
    Require(
        child->GetBounds() == SkRect::MakeXYWH(10, 10, 20, 12),
        "transform preserves the Yoga layout rectangle");

    SkPoint targetPoint = SkPoint::Make(-1, -1);
    SkPoint parentPoint = SkPoint::Make(-1, -1);
    std::optional<SkPoint> windowPoint;
    group->AddEventListener("pointer-down", EventPhase::CAPTURE, [&](ViewEvent& event) {
        if (const auto* pointer = std::get_if<PointerEvent>(&event.GetValue())) {
            parentPoint = SkPoint::Make(pointer->x_, pointer->y_);
            windowPoint = event.GetWindowPointerPosition();
        }
    });
    child->AddEventListener("pointer-down", EventPhase::TARGET, [&](ViewEvent& event) {
        Require(
            event.GetWindowPointerPosition() == windowPoint,
            "share one original window point between all pointer phases");
    });
    child->SetPointerHandler([&](const PointerEvent& event) {
        if (event.type_ == PointerEvent::Type::DOWN) {
            targetPoint = SkPoint::Make(event.x_, event.y_);
        }
        return true;
    });
    group->SetEnabled(false);
    Require(
        window->PickElement({52, 60}) == child && host->PickElement({52, 60}) == child &&
            window->PickElement({67, 60}) == group && !window->PickElement({320, 60}) &&
            !window->PickElement({-1, 60}) &&
            !window->PickElement({std::numeric_limits<float>::quiet_NaN(), 60}) &&
            targetPoint.x() == -1,
        "pick in window coordinates through transforms and disabled ancestors without input");
    group->SetEnabled(true);
    host->OnPointer({PointerEvent::Type::DOWN, 52, 60});
    host->OnPointer({PointerEvent::Type::UP, 52, 60});
    Require(
        windowPoint == SkPoint::Make(52, 60),
        "preserve the original window point alongside transformed listener coordinates");
    Require(
        std::abs(targetPoint.x() - 5) < .01f && std::abs(targetPoint.y() - 4) < .01f &&
            std::abs(parentPoint.x() - 2) < .01f && std::abs(parentPoint.y() - 20) < .01f,
        "deliver local pointer positions to both the transformed target and capture listener");

    const auto old = child->GetTransform();
    Require(
        !child->SetAttribute("transform", "rotate(oops)") && child->GetTransform() == old,
        "retain the preceding matrix after an invalid transform attribute");
    Require(
        child->SetAttribute("transform", "matrix(1, 0, 0, 1, 40, 0)"),
        "accept a CSS affine matrix directly");
    draw();
    Require(
        pixels.getColor(52, 60) == SK_ColorWHITE && pixels.getColor(105, 54) == kGreen,
        "clear old tile pixels when transformed content moves");
    child->SetFocusable(true);
    Require(
        child->SetAttribute("focus-transform", "translateX(90px)") && child->RequestFocus(),
        "resolve a state-specific transform when keyboard focus changes");
    draw();
    Require(
        pixels.getColor(105, 54) == SK_ColorWHITE && pixels.getColor(155, 54) == kGreen &&
            window->PickElement({105, 54}) != child && window->PickElement({155, 54}) == child,
        "invalidate tiled paint and hit regions when a state moves the element without layout");
    child->SetEnabled(false);
    Require(
        child->GetTransform() == SkMatrix::Translate(40, 0),
        "fall back to the original transform when the new state has no override");
    child->SetEnabled(true);
    draw();
    Require(
        child->SetOpacity(0) && window->PickElement({105, 54}) == child,
        "pick a transparent component for inspection");
    child->SetVisible(false);
    Require(window->PickElement({105, 54}) == group, "skip hidden components while picking");
    child->SetVisible(true);
    Require(child->SetOpacity(1), "restore opacity for the collapsed-transform check");
    Require(
        child->SetTransform(SkMatrix::Scale(0, 0)), "accept a singular scaling animation frame");
    draw();
    targetPoint = SkPoint::Make(-1, -1);
    host->OnPointer({PointerEvent::Type::DOWN, 105, 54});
    Require(
        pixels.getColor(105, 54) == SK_ColorWHITE && targetPoint.x() == -1 &&
            host->PickElement({105, 54}) == group,
        "exclude collapsed shapes from drawing and hit testing");
    window->Close();
    Require(!window->PickElement({105, 54}), "return no component after closing the window");
}

/**
 * @brief Exercise sibling-local stacking in painting, tile updates and pointer dispatch.
 * @param surface Borrowed raster or GPU test surface allocated at 1024 by 1024 pixels.
 */
void CheckElementStacking(SkSurface& surface) {
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(<Flex width="100%" height="100%" background="#FFFFFF" tile-cache="true">
          <View id="flow-first" width="32" height="20" />
          <View id="flow-second" width="32" height="20" />
          <Flex id="scope" position="absolute" left="100" top="80" width="80" height="80" z-index="-2">
            <View id="nested" width="100%" height="100%" background="#FF0000" z-index="999" />
          </Flex>
          <View id="blue" position="absolute" left="100" top="80" width="80" height="80" background="#0000FF" />
          <View id="green" position="absolute" left="100" top="80" width="80" height="80" background="#00FF00" />
        </Flex>)xml",
        {},
        error));
    Require(static_cast<bool>(root), error);
    for (int index = 0; index < 260; ++index) {
        auto filler = std::make_shared<Element>();
        Require(
            filler->SetAttribute("position", "absolute") && filler->SetAttribute("left", "800") &&
                filler->SetAttribute("top", std::to_string(index * 3)) &&
                filler->SetSize(SkSize::Make(12, 2)) && root->AddChild(filler),
            "populate a tile fixture large enough to use its spatial index");
        filler->SetBackground(SK_ColorBLACK);
    }
    const auto scope      = root->FindViewById("scope");
    const auto nested     = root->FindViewById("nested");
    const auto blue       = root->FindViewById("blue");
    const auto green      = root->FindViewById("green");
    const auto flowFirst  = root->FindViewById("flow-first");
    const auto flowSecond = root->FindViewById("flow-second");
    const auto window     = std::make_shared<TestWindow>();
    const auto host       = ElementHost::Attach(window, root);
    Require(
        scope && nested && blue && green && flowFirst && flowSecond && host,
        "attach the stacking scene");

    const auto draw = [&](int x = 120, int y = 100) {
        host->Draw(*surface.getCanvas(), {1024, 1024, 1});
        std::uint32_t  color = 0;
        const SkPixmap pixel(SkImageInfo::MakeN32Premul(1, 1), &color, sizeof(color));
        Require(surface.readPixels(pixel, x, y), "read the stacked test pixels");
        return pixel.getColor(0, 0);
    };
    Element* target = nullptr;
    root->AddEventListener("pointer-down", EventPhase::CAPTURE, [&](ViewEvent& event) {
        target = &event.GetTarget();
    });
    const auto hit = [&] {
        target = nullptr;
        host->OnPointer({PointerEvent::Type::DOWN, 120, 100});
        host->OnPointer({PointerEvent::Type::UP, 120, 100});
        return target;
    };
    Require(
        scope->GetZIndex() == -2 && nested->GetZIndex() == 999 && draw() == SK_ColorGREEN &&
            hit() == green.get() && window->PickElement({120, 100}) == green,
        "default ties follow sibling insertion order and a nested index cannot escape its parent");
    const auto firstBounds  = flowFirst->GetBounds();
    const auto secondBounds = flowSecond->GetBounds();
    Require(
        scope->SetAttribute("z-index", " +1 ") && !scope->SetAttribute("z-index", "1.5") &&
            !scope->SetAttribute("z-index", "2147483648") && scope->GetZIndex() == 1,
        "accept signed integer indices and preserve the current value on invalid input");
    flowFirst->SetZIndex(500);
    Require(
        hit() == nested.get() && window->PickElement({120, 100}) == nested &&
            draw() == SK_ColorRED && flowFirst->GetBounds() == firstBounds &&
            flowSecond->GetBounds() == secondBounds && root->GetChildren().front() == flowFirst,
        "runtime stacking updates pointer and tile order without moving Yoga children");
    blue->SetZIndex(1);
    Require(
        draw() == SK_ColorBLUE && hit() == blue.get(),
        "ties after a runtime change continue to follow insertion order");
    Require(
        root->MoveChild(3, 2) && draw() == SK_ColorRED && hit() == nested.get(),
        "structural sibling moves rebuild equal-index paint and hit order");
    green->SetZIndex(9);
    Require(
        draw() == SK_ColorGREEN && root->RemoveChild(*green) == green && draw() == SK_ColorRED &&
            hit() == nested.get(),
        "removing an indexed child invalidates cached stack positions");
    Require(
        scope->SetAttribute("z-index", "auto") && draw() == SK_ColorBLUE && hit() == blue.get(),
        "auto restores the default sibling index");

    const auto repick = [&] {
        for (int query = 0; query < 10; ++query) {
            Require(window->PickElement({400, 400}) == root, "pick through an empty region");
        }
    };
    repick();
    Require(blue->SetTransform(SkMatrix::Translate(200, 0)), "move an indexed child by transform");
    repick();
    Require(
        window->PickElement({320, 100}) == blue && window->PickElement({120, 100}) == nested,
        "pick at the transformed position and exclude the previous position");
    Require(blue->SetAttribute("left", "380"), "move the indexed child's layout bounds");
    draw();
    repick();
    Require(
        window->PickElement({600, 100}) == blue && window->PickElement({320, 100}) == root,
        "rebuild point candidates after a Yoga geometry change");
    blue->SetVisible(false);
    Require(window->PickElement({600, 100}) == root, "exclude hidden children from indexed picks");

    blue->SetVisible(true);
    Require(blue->SetTransform(SkMatrix::I()), "restore untransformed positions");
    Require(blue->SetBorder(1, SK_ColorBLACK), "reuse an existing decoration for the shadow");
    draw();
    repick();
    const auto shadow = SkPoint::Make(110, 0);
    Require(
        blue->SetShadow(shadow, 0, SK_ColorRED) && draw(500, 100) == SK_ColorRED &&
            window->PickElement({500, 100}) == root,
        "draw the new shadow outside the component without extending its input bounds");
    Require(
        blue->SetShadow(shadow, 0, SK_ColorTRANSPARENT) && draw(500, 100) == SK_ColorWHITE,
        "clear the shadow when its indexed paint extent shrinks");
}

/**
 * @brief Verify that a deep input path retains its coordinates after capture alters the tree.
 */
void CheckPointerRouteSnapshot() {
    constexpr int kDepth = 14;
    const auto    root   = std::make_shared<ElementGroup>();
    auto          parent = root;
    for (int depth = 0; depth < kDepth; ++depth) {
        auto child = std::make_shared<ElementGroup>();
        child->EditLayout([](YGNodeRef node) {
            YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
            YGNodeStyleSetPosition(node, YGEdgeLeft, 1);
            YGNodeStyleSetPosition(node, YGEdgeTop, 1);
            YGNodeStyleSetWidth(node, 60);
            YGNodeStyleSetHeight(node, 60);
        });
        Require(parent->AddChild(child), "build a pointer route beyond the inline snapshot");
        parent = std::move(child);
    }
    const auto leaf = std::make_shared<Element>();
    Require(
        leaf->SetAttribute("width", "40") && leaf->SetAttribute("height", "40") &&
            parent->AddChild(leaf),
        "attach the deep pointer target");
    int        target = 0;
    int        bubble = 0;
    const auto point  = SkPoint::Make(30, 30);
    root->AddEventListener("pointer-move", EventPhase::CAPTURE, [&](ViewEvent& event) {
        Require(
            &event.GetTarget() == leaf.get() && event.GetWindowPointerPosition() == point &&
                parent->RemoveChild(*leaf) == leaf,
            "detach the hit view while retaining its original event route");
    });
    leaf->AddEventListener("pointer-move", EventPhase::TARGET, [&](ViewEvent& event) {
        const auto& local = std::get<PointerEvent>(event.GetValue());
        Require(
            local.x_ == point.x() - kDepth && local.y_ == point.y() - kDepth &&
                event.GetWindowPointerPosition() == point,
            "retain the original coordinate snapshot after detachment");
        ++target;
    });
    root->AddEventListener("pointer-move", EventPhase::BUBBLE, [&](ViewEvent&) { ++bubble; });
    const auto window  = std::make_shared<TestWindow>();
    const auto host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(100, 100));
    Require(host && surface, "attach the deep pointer fixture");
    host->Draw(*surface->getCanvas(), {100, 100, 1});
    host->OnPointer({PointerEvent::Type::MOVE, point.x(), point.y()});
    Require(target == 1 && bubble == 1, "finish both phases of the retained input route");
}

/**
 * @brief Keep event observation stable while retiring default actions from a superseded press.
 */
void CheckPointerDefaultActionLifetime() {
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex flex-direction="row">
             <Button id="first" width="80" height="32"/>
             <Button id="second" width="80" height="32"/>
           </Flex>)",
        {},
        error));
    Require(static_cast<bool>(root), error);
    const auto first  = std::dynamic_pointer_cast<Button>(root->FindViewById("first"));
    const auto second = std::dynamic_pointer_cast<Button>(root->FindViewById("second"));
    const auto window = std::make_shared<TestWindow>();
    const auto host   = ElementHost::Attach(window, root);
    const auto raster = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(220, 150));
    Require(first && second && host && raster, "prepare a pair of interactive buttons");
    const auto draw = [&] { host->Draw(*raster->getCanvas(), {220, 150, 1}); };
    const auto send = [&](PointerEvent::Type type, float x) { window->SendPointer({type, x, 16}); };
    const auto reattach = [&] {
        Require(root->RemoveChild(*first) == first && root->InsertChild(0, first),
                "detach and reattach the same button");
    };
    int firstClicks    = 0;
    int secondClicks   = 0;
    int observedDowns  = 0;
    int observedUps    = 0;
    int cancellations = 0;
    first->SetOnClick([&] { ++firstClicks; });
    second->SetOnClick([&] { ++secondClicks; });
    first->SetPointerHandler([&](const PointerEvent& event) {
        cancellations += event.type_ == PointerEvent::Type::CANCEL;
        return false;
    });
    root->AddEventListener("pointer-down", EventPhase::BUBBLE, [&](ViewEvent&) { ++observedDowns; });
    root->AddEventListener("pointer-up", EventPhase::BUBBLE, [&](ViewEvent&) { ++observedUps; });
    auto listener = root->AddEventListener("pointer-down", EventPhase::CAPTURE, [&](ViewEvent&) {
        reattach();
    });
    draw();
    send(PointerEvent::Type::DOWN, 30);
    draw();
    send(PointerEvent::Type::UP, 30);
    Require(observedDowns == 1 && observedUps == 0 && firstClicks == 0,
            "finish the original route without arming a reattached target");
    root->RemoveEventListener(listener);

    send(PointerEvent::Type::DOWN, 30);
    reattach();
    draw();
    send(PointerEvent::Type::UP, 30);
    Require(cancellations == 1 && observedUps == 0 && firstClicks == 0,
            "cancel an already captured press and swallow its stale release");

    listener = first->AddEventListener("pointer-down", EventPhase::TARGET, [&](ViewEvent&) {
        first->SetVisible(false);
        first->SetVisible(true);
    });
    send(PointerEvent::Type::DOWN, 30);
    draw();
    send(PointerEvent::Type::UP, 30);
    Require(observedUps == 0 && firstClicks == 0, "retire the press across a visibility change");
    first->RemoveEventListener(listener);

    const auto popup = std::make_shared<ElementGroup>();
    listener = first->AddEventListener("pointer-down", EventPhase::TARGET, [&](ViewEvent&) {
        Require(Popup::Open(*second, popup, SkSize::Make(80, 40)),
                "open a popup from a pointer listener");
    });
    send(PointerEvent::Type::DOWN, 30);
    draw();
    send(PointerEvent::Type::UP, 30);
    Require(Popup::IsOpen(*second) && firstClicks == 0 && observedUps == 0,
            "keep the popup's opening press from activating the old target");
    Popup::Close(*second);
    first->RemoveEventListener(listener);

    listener = first->AddEventListener("pointer-down", EventPhase::TARGET, [&](ViewEvent&) {
        Require(second->RequestFocus(), "focus another control from a pointer listener");
    });
    send(PointerEvent::Type::DOWN, 30);
    send(PointerEvent::Type::UP, 30);
    Require(host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)) && firstClicks == 1 &&
                secondClicks == 1,
            "keep explicit focus while completing a valid pointer click");
    first->RemoveEventListener(listener);

    first->AddEventListener("pointer-up", EventPhase::TARGET, [&](ViewEvent&) {
        send(PointerEvent::Type::DOWN, 110);
    });
    send(PointerEvent::Type::DOWN, 30);
    send(PointerEvent::Type::UP, 30);
    send(PointerEvent::Type::UP, 110);
    Require(firstClicks == 1 && secondClicks == 2 && cancellations == 2,
            "preserve a newer capture established inside an older release listener");

    const auto editor = std::make_shared<TextField>();
    Require(editor->SetSize("60", "32") && root->AddChild(editor),
            "add an editor with a default context menu");
    draw();
    listener = root->AddEventListener("context-menu", EventPhase::CAPTURE, [&](ViewEvent& event) {
        Require(&event.GetTarget() == editor.get() && root->RemoveChild(*editor) == editor &&
                    root->AddChild(editor),
                "recycle the editor from a context-menu listener");
    });
    send(PointerEvent::Type::CONTEXT_MENU, 185);
    Require(!Popup::IsOpen(*editor), "discard a context menu attached to a retired target path");
    root->RemoveEventListener(listener);
    draw();
    send(PointerEvent::Type::CONTEXT_MENU, 185);
    Require(Popup::IsOpen(*editor), "allow a fresh context menu on the reattached editor");
}

/**
 * @brief Measure position queries over a stable grid and verify each returned element.
 * @param output Stream receiving query latency in microseconds.
 */
void CheckDensePicking(std::ostream& output) {
    constexpr int kColumns = 200;
    constexpr int kRows    = 250;
    constexpr int kSide    = 8;
    constexpr int kCount   = kColumns * kRows;
    constexpr int kSamples = 4096;
    constexpr int kWidth   = (kColumns + 1) * kSide;
    constexpr int kHeight  = kRows * kSide;
    auto          root     = std::make_shared<ElementGroup>();
    auto          window   = std::make_shared<TestWindow>();
    auto          host     = ElementHost::Attach(window, root);
    auto          surface  = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(kWidth, kHeight));
    Require(host && surface, "attach the dense picking scene");
    for (int index = 0; index < kCount; ++index) {
        auto child = std::make_shared<Element>();
        child->EditLayout([index](YGNodeRef node) {
            YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
            YGNodeStyleSetPosition(node, YGEdgeLeft, index % kColumns * kSide);
            YGNodeStyleSetPosition(node, YGEdgeTop, index / kColumns * kSide);
            YGNodeStyleSetWidth(node, kSide);
            YGNodeStyleSetHeight(node, kSide);
        });
        Require(root->AddChild(child), "insert a dense picking cell");
    }
    host->Draw(*surface->getCanvas(), {kWidth, kHeight, 1});
    using Microseconds = std::chrono::duration<double, std::micro>;
    const auto gap     = SkPoint::Make(kWidth - 1, kHeight / 2);
    double     warmup  = 0;
    for (int query = 0; query < 32; ++query) {
        const auto begin = Window::Clock::now();
        const auto hit   = window->PickElement(gap);
        warmup           = std::max(warmup, Microseconds(Window::Clock::now() - begin).count());
        Require(hit == root, "pick the root in the empty column");
    }
    output << "First 32 queries (us)  max " << warmup << '\n';
    const auto measure = [&](std::string_view workload, const auto& pick) {
        std::array<double, kSamples> samples{};
        for (int sample = 0; sample < kSamples; ++sample) {
            const auto [point, expected] = pick(sample);
            const auto begin             = Window::Clock::now();
            const auto hit               = window->PickElement(point);
            samples[sample]              = Microseconds(Window::Clock::now() - begin).count();
            Require(hit.get() == expected, "match the expected dense cell");
        }
        std::ranges::sort(samples);
        output << workload << ", " << kCount << " elements (us)  p50 " << samples[kSamples / 2]
               << "  p95 " << samples[kSamples * 95 / 100 - 1] << "  max " << samples.back()
               << '\n';
    };
    const auto children = root->GetChildren();
    measure("Grid picking", [&](int sample) {
        const int index = (sample * 17203) % kCount;
        return std::pair(
            SkPoint::Make(index % kColumns * kSide + 1, index / kColumns * kSide + 1),
            children[index].get());
    });
    measure("Empty column picking", [&](int) { return std::pair(gap, root.get()); });
    measure("Frontmost sibling picking", [&](int) {
        return std::pair(SkPoint::Make(kColumns * kSide - 1, kHeight - 1), children.back().get());
    });

    // Exercise the native event route through the same 50,000-element spatial index.
    std::size_t deliveries = 0;
    root->AddEventListener("pointer-move", EventPhase::CAPTURE, [&](ViewEvent& event) {
        const auto* point = std::get_if<PointerEvent>(&event.GetValue());
        Require(
            point && event.GetWindowPointerPosition() == SkPoint::Make(point->x_, point->y_),
            "deliver window and root coordinates during grid pointer dispatch");
        ++deliveries;
    });
    std::array<double, kSamples> routing{};
    for (int sample = 0; sample < kSamples; ++sample) {
        const auto index = (sample * 17203) % kCount;
        const auto x     = static_cast<float>(index % kColumns * kSide + 1);
        const auto y     = static_cast<float>(index / kColumns * kSide + 1);
        const auto begin = Window::Clock::now();
        host->OnPointer({PointerEvent::Type::MOVE, x, y});
        routing[sample] = Microseconds(Window::Clock::now() - begin).count();
    }
    Require(deliveries == routing.size(), "dispatch every sampled move through the capture path");
    std::ranges::sort(routing);
    output << "Grid pointer routing, " << kCount << " elements (us)  p50 " << routing[kSamples / 2]
           << "  p95 " << routing[kSamples * 95 / 100 - 1] << "  max " << routing.back() << '\n';
}

/**
 * @brief Verify shared interaction states and opacity over cached Skia content.
 * @param surface Borrowed raster or GPU render target.
 */
void CheckElementStates(SkSurface& surface) {
    std::string error;
    const auto  theme = LoadThemeXml(
        R"xml(<Theme>
      <Resource name="color/hover" value="#00FF00" />
      <Style name="states">
        <Item name="hover-background" value="@color/hover" />
        <Item name="transition" value="0.18s cubic-bezier(0.2, 0, 0.2, 1)" />
      </Style>
    </Theme>)xml",
        error);
    Require(theme.has_value(), error);
    LayoutOptions options;
    options.theme_  = &*theme;
    const auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(
      <Flex background="#FFFFFF" width="100%" height="100%" tile-cache="true">
        <Flex id="parent" width="60" height="60">
          <View id="target" style="states" width="60" height="60" focusable="true"
                normal-background="#FF0000" focus-background="#0000FF"
                disabled-background="#000000" disabled-opacity="0.5" />
        </Flex>
        <Flex id="translucent" width="60" height="60" opacity="0.5">
          <View position="absolute" top="0" left="0" width="60" height="60" background="#FF0000" />
          <View position="absolute" top="0" left="0" width="60" height="60" background="#FF0000" />
        </Flex>
        <Flex id="opacity-parent" width="60" height="60" opacity="0.5" tile-cache="true">
          <View id="opacity-child" width="60" height="60" background="#FF0000" opacity="0.5" />
        </Flex>
      </Flex>)xml",
        options,
        error));
    Require(static_cast<bool>(root), error);
    const auto parent      = root->FindViewById("parent");
    const auto target      = root->FindViewById("target");
    const auto translucent = root->FindViewById("translucent");
    const auto opacityParent = root->FindViewById("opacity-parent");
    const auto opacityChild = root->FindViewById("opacity-child");
    const auto host        = ElementHost::Attach(std::make_shared<TestWindow>(), root);
    Require(parent && target && translucent && opacityParent && opacityChild && host,
            "attach the element state fixture");
    Require(root->GetOpacity() == 1 && target->GetEffectiveOpacity() == 1 &&
                opacityChild->GetOpacity() == .5f && opacityChild->GetEffectiveOpacity() == .25f,
            "default opacity to one and multiply an XML child's opacity through its parent");
    Require(
        !target->SetAttribute("transition", "-150ms ease") &&
            !target->SetAttribute("transition", "150ms cubic-bezier(1.1, 0, 0, 1)") &&
            !target->SetAttribute("transition", "150ms linear extra") &&
            !target->SetAttribute("transition", "150 cubic-bezier(0, 0, 0, 1)"),
        "reject malformed transition timing without replacing the themed configuration");
    const auto draw    = [&] { host->Draw(*surface.getCanvas(), {1024, 1024, 1}); };
    const auto pixelAt = [&](int x, int y) {
        std::uint32_t  color = 0;
        const SkPixmap pixel(SkImageInfo::MakeN32Premul(1, 1), &color, sizeof(color));
        Require(surface.readPixels(pixel, x, y), "read an element state test pixel");
        return pixel.getColor(0, 0);
    };
    std::size_t presses = 0;
    target->AddEventListener("pointer-down", EventPhase::TARGET, [&](ViewEvent&) { ++presses; });
    draw();
    Require(
        target->GetState() == ElementState::NORMAL && pixelAt(30, 30) == SK_ColorRED,
        "paint the configured normal state");
    const auto translucentPixel = pixelAt(30, 90);
    Require(
        SkColorGetR(translucentPixel) == 255 &&
            std::abs(static_cast<int>(SkColorGetG(translucentPixel)) - 127) <= 2 &&
            std::abs(static_cast<int>(SkColorGetB(translucentPixel)) - 127) <= 2,
        "apply group opacity once to overlapping children");
    Require(std::abs(static_cast<int>(SkColorGetG(pixelAt(30, 150))) - 191) <= 2,
            "paint the product of parent and child opacity through both tile caches");
    Require(opacityParent->SetOpacity(0) && opacityChild->GetEffectiveOpacity() == 0 &&
                opacityChild->GetOpacity() == .5f,
            "hide the entire subtree without changing its configured local opacity");
    draw();
    Require(pixelAt(30, 150) == SK_ColorWHITE && opacityParent->SetOpacity(1),
            "remove nested cached pixels when the parent becomes transparent");
    draw();
    Require(opacityChild->GetEffectiveOpacity() == .5f &&
                std::abs(static_cast<int>(SkColorGetG(pixelAt(30, 150))) - 127) <= 2,
            "restore each child's own opacity when its parent becomes opaque");
    host->OnPointer({PointerEvent::Type::MOVE, 30, 30});
    draw();
    Require(
        target->GetState() == ElementState::HOVER && pixelAt(30, 30) == SK_ColorGREEN,
        "resolve the themed hover style and refresh cached pixels");
    host->OnPointer({PointerEvent::Type::DOWN, 30, 30});
    host->OnPointer({PointerEvent::Type::UP, 30, 30});
    draw();
    Require(
        presses == 1 && target->GetState() == ElementState::FOCUS &&
            pixelAt(30, 30) == SK_ColorBLUE,
        "focus takes precedence over hover and keeps the enabled pointer route");
    parent->SetEnabled(false);
    host->OnPointer({PointerEvent::Type::DOWN, 30, 30});
    draw();
    const auto disabledPixel = pixelAt(30, 30);
    Require(
        presses == 1 && !target->RequestFocus() && target->GetState() == ElementState::DISABLED &&
            target->GetOpacity() == 0.5f &&
            std::abs(static_cast<int>(SkColorGetR(disabledPixel)) - 127) <= 2 &&
            SkColorGetR(disabledPixel) == SkColorGetG(disabledPixel),
        "disable the subtree and apply its translucent disabled style");
    parent->SetEnabled(true);
    host->OnPointerLeave();
    Require(
        translucent->SetOpacity(0) && !translucent->SetOpacity(1.5f),
        "accept zero opacity and reject out-of-range values");
    draw();
    Require(
        target->GetState() == ElementState::NORMAL && pixelAt(30, 30) == SK_ColorRED &&
            pixelAt(30, 90) == SK_ColorWHITE,
        "restore normal styling and clear old translucent pixels from the tiles");
}

void CheckChoiceInput() {
    std::string error;
    const auto root = BuildLayoutXml(R"xml(
      <Column>
        <Button id="outside" text="Outside" height="30"/>
        <SegmentedControl id="mode" items="Compact|Large|Detail"/>
        <TabView id="tabs" height="64">
          <TabPage title="One"/><TabPage title="Two"/><TabPage title="Three"/>
        </TabView>
        <RadioButton id="a" text="A" group="sizes" checked="true"/>
        <RadioButton id="b" text="B" group="other" checked="true"/>
        <RadioButton id="c" text="C" group="sizes" enabled="false"/>
        <RadioButton id="d" text="D" group="sizes"/>
      </Column>)xml", {}, error);
    auto window = std::make_shared<TestWindow>();
    window->SendKeyboardFocus(true);
    window->SetTestReducedMotion(true);
    auto host = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(root && host && surface, "build keyboard navigation fixture");
    auto mode = host->Find<SegmentedControl>("mode");
    auto tabs = host->Find<TabView>("tabs");
    auto outside = host->Find<Button>("outside");
    Require(mode && tabs && outside, "find selection controls");
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {320, 240, 1, 0}); };
    const auto key = [&](TextCommand key) { return host->OnTextInput(MakeTextCommand(key)); };
    draw();
    const auto first = mode->GetChildren()[0], second = mode->GetChildren()[1];
    const auto last = mode->GetChildren()[2];
    Require(outside->RequestFocus() && mode->SetSelectedIndex(1) && host->GetFocusedElement() == outside &&
                key(TextCommand::TAB) && host->GetFocusedElement() == second &&
                mode->SetSelectedIndex(2) && host->GetFocusedElement() == last,
            "programmatic selection only moves focus inside its own group");
    second->SetEnabled(false);
    Require(key(TextCommand::LEFT) && host->GetFocusedElement() == first &&
                key(TextCommand::END) && host->GetFocusedElement() == last,
            "arrows and End skip disabled segments");
    second->SetEnabled(true);
    first->SetVisible(false);
    Require(key(TextCommand::HOME) && host->GetFocusedElement() == second,
            "Home skips hidden segments");
    first->SetVisible(true);
    second->SetEnabled(false);
    Require(outside->RequestFocus() && key(TextCommand::TAB) && host->GetFocusedElement() == first &&
                mode->GetSelectedIndex() == 1 && key(TextCommand::RIGHT) && host->GetFocusedElement() == last,
            "a disabled selection leaves one reachable keyboard entry without changing the value on Tab");
    second->SetEnabled(true);
    Require(mode->SetSelectedIndex(1), "restore a selectable middle choice");
    Require(mode->SetAttribute("direction", "rtl"), "mirror selection strip");
    draw();
    Require(key(TextCommand::RIGHT) && mode->GetSelectedIndex() == 0 &&
                key(TextCommand::RIGHT) && mode->GetSelectedIndex() == 2,
            "horizontal navigation follows mirrored visual order and wraps");
    mode->SetOnSelectionChanged([&](std::size_t) { outside->RequestFocus(); });
    Require(key(TextCommand::RIGHT) && host->GetFocusedElement() == outside,
            "selection callbacks can redirect focus");
    mode->SetOnSelectionChanged({});
    draw();
    const auto slot = first->GetBounds();
    const float x = mode->GetBounds().left() + slot.centerX();
    const float y = mode->GetBounds().top() + slot.centerY();
    window->SendPointer({PointerEvent::Type::DOWN, x, y});
    window->SendPointer({PointerEvent::Type::UP, x, y});
    Require(mode->GetSelectedIndex() == 0 && host->GetFocusedElement() == first,
            "pointer activation establishes focus on a previously inactive segment");
    window->SendPointerLeave();
    draw();
    const auto revision = first->GetPaintRevision();
    Require(key(TextCommand::ACTIVATE) && first->GetPaintRevision() != revision &&
                first->GetBounds() == slot, "keyboard restores focus artwork without resizing");
    const auto bar = std::dynamic_pointer_cast<ElementGroup>(tabs->GetChildren()[0]);
    Require(bar && key(TextCommand::TAB) && host->GetFocusedElement() == bar->GetChildren()[0] &&
                key(TextCommand::LEFT) && tabs->GetSelectedIndex() == 2 &&
                host->GetFocusedElement() == bar->GetChildren()[2],
            "one tab stop per strip, arrow keys switch pages");
    Require(tabs->MoveChild(2, 1) && host->GetFocusedElement() == bar->GetChildren()[1] &&
                key(TextCommand::HOME) && tabs->GetSelectedIndex() == 0,
            "focus follows a reordered tab");
    const auto a = host->Find<RadioButton>("a"), b = host->Find<RadioButton>("b");
    const auto d = host->Find<RadioButton>("d");
    Require(a && b && d && key(TextCommand::TAB) && host->GetFocusedElement() == a &&
                key(TextCommand::DOWN) && host->GetFocusedElement() == d &&
                d->IsChecked() && !a->IsChecked() && b->IsChecked() &&
                key(TextCommand::DOWN) && a->IsChecked() && !d->IsChecked(),
            "arrow keys skip disabled radios and leave other groups untouched");
}

/** Exercise actual host routing and lifetime, including declarative and programmatic creation. */
void CheckFeedbackAndNavigation() {
    using namespace std::chrono_literals;
    std::string error;
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(R"xml(
        <Flex>
          <Button id="anchor" text="Export" tooltip="Export selected images" width="110" height="32"/>
          <SegmentedControl id="mode" selected-index="1" items="One|Two|Three"/>
          <Breadcrumb id="path" max-visible="4" items="Home|Work|Design|2026|Export"/>
        </Flex>)xml", {}, error));
    Require(root != nullptr, "build navigation and tooltip samples");
    auto anchor = root->FindViewById("anchor");
    auto mode = std::dynamic_pointer_cast<SegmentedControl>(root->FindViewById("mode"));
    auto path = std::dynamic_pointer_cast<Breadcrumb>(root->FindViewById("path"));
    auto hint = BuildLayout(Builder::Button("Export").Tooltip("Export selected images"), {}, error);
    auto choice = std::dynamic_pointer_cast<SegmentedControl>(
        BuildLayout(Builder::SegmentedControl("One|Two|Three").SelectedIndex(1), {}, error));
    Require(anchor && hint && anchor->GetTooltip() == hint->GetTooltip() && mode && choice &&
                mode->GetSelectedIndex() == 1 && choice->GetSelectedIndex() == 1 &&
                path && path->GetChildren().size() == 7, "match XML selection, collapsed paths and hints");
    auto window = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    window->SetTestReducedMotion(true);
    window->SendKeyboardFocus(true);
    auto host = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && surface, "create a notification viewport");
    const auto draw = [&] {
        surface->getCanvas()->clear(SK_ColorWHITE);
        host->Draw(*surface->getCanvas(), {320, 240, 1, 0});
    };
    draw();
    const auto initial = anchor->GetBounds();
    host->SetTooltipDelay(0ms);
    window->SendPointer({PointerEvent::Type::MOVE, 20, 10});
    draw();
    SkPixmap pixels;
    Require(host->IsTooltipVisible() && initial == anchor->GetBounds() && !host->GetFocusedElement() &&
                surface->peekPixels(&pixels) && pixels.getColor(18, 47) != SK_ColorWHITE,
            "tooltip paints without altering focus or layout");
    window->SendPointerLeave();
    draw();
    Require(!host->IsTooltipVisible() && anchor->RequestFocus(), "clear tooltip on pointer exit");
    draw();
    Require(host->IsTooltipVisible() && host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)) &&
                !host->IsTooltipVisible() && host->GetFocusedElement() == anchor,
            "keyboard hint dismisses without disturbing focus");
    anchor->SetTooltip("");
    Require(anchor->GetTooltip().empty(), "clear a tooltip");
    int signals = 0;
    mode->SetOnSelectionChanged([&](std::size_t index) { if (index == 2) ++signals; });
    const auto middle = mode->GetChildren()[1];
    Require(middle->RequestFocus() && host->OnTextInput(MakeTextCommand(TextCommand::RIGHT)) &&
                mode->GetSelectedIndex() == 2 && signals == 1 &&
                host->GetFocusedElement() == mode->GetChildren()[2], "segment focus follows arrow navigation");
    Require(mode->SetSelectedIndex(2) && mode->SetAttribute("items", "One|Two|Three") && signals == 1 &&
                mode->GetChildren()[1] == middle && !mode->SetAttribute("items", "One||Three") &&
                !mode->SetAttribute("selected-index", "3") && mode->GetSelectedIndex() == 2,
            "ignore repeated and invalid segment configuration without changing the control");
    const auto selected = window->GetAccessibilityNode(*mode->GetChildren()[2]);
    Require(selected && selected->role_ == AccessibilityRole::RADIO_BUTTON &&
                std::get<bool>(selected->value_), "expose selected segment to native accessibility");
    std::size_t visited = 0;
    path->SetOnNavigate([&](std::size_t index) { visited = index; });
    Require(!path->SetMaxVisible(2) && !path->SetAttribute("items", "Home|") &&
                path->GetChildren()[4]->RequestFocus() && host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)) &&
                visited == 3 && path->GetItems().size() == 5, "collapsed path preserves original indices");
    const auto overflow = path->GetChildren()[2];
    Require(overflow->RequestFocus() && host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)),
            "open the collapsed path from the keyboard");
    draw();
    Require(host->OnTextInput(MakeTextCommand(TextCommand::ENTER)) && visited == 1 &&
                host->GetFocusedElement() == overflow, "activate the first hidden path and retain focus");
    auto card = std::dynamic_pointer_cast<Toast>(BuildLayout(
        Builder::Toast("Saved", "12 images").Attr("kind", "success").Attr("progress", "0.5"), {}, error));
    Require(card && !card->GetChildren().empty() && card->GetOptions().progress_ == .5f &&
                !card->SetAttribute("progress", "nan") && !card->SetProgress(1.1f) &&
                !card->SetAttribute("duration-ms", "-1") && !card->SetAttribute("kind", "invalid") &&
                card->GetOptions().progress_ == .5f, "keep last valid toast state");
    const auto originalFocus = host->GetFocusedElement();
    int closed = 0;
    auto shown = Toast::Show(*anchor, {.title_ = "A", .action_ = "OK"}, [&](Toast::Result result) {
        if (result == Toast::Result::CLOSED) ++closed;
    });
    draw();
    Require(shown && shown->GetParent() && shown->GetBounds().width() > 0 &&
                shown->GetBounds().width() <= 320 && host->GetFocusedElement() == originalFocus,
            "stack is visible on small screens and does not take focus");
    window->SendPointer({PointerEvent::Type::MOVE, 6, 6});
    Require(anchor->GetStates().Has(ElementState::HOVER) && !shown->GetStates().Has(ElementState::HOVER),
            "empty space around a banner passes through to the underlying control");
    window->SendPointerLeave();
    shown->Dismiss();
    shown->Dismiss();
    Require(closed == 1 && !shown->GetParent() && root->GetChildren().size() == 3,
            "dismiss only once, retiring an empty stack");
    auto keyboard = Toast::Show(*anchor, {.title_ = "Saved", .action_ = "Open"});
    draw();
    const auto actions = std::dynamic_pointer_cast<ElementGroup>(keyboard->GetChildren().front());
    const auto buttons = std::dynamic_pointer_cast<ElementGroup>(actions->GetChildren().back());
    Require(buttons->GetChildren().back()->RequestFocus() &&
                host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)) &&
                !keyboard->GetParent() && host->GetFocusedElement() == originalFocus,
            "escape inside a card returns focus to the original element");
    int primary = 0;
    auto confirmation = Toast::Show(*anchor, {.title_ = "Invite", .action_ = "Join"}, [&](Toast::Result result) {
        if (result == Toast::Result::PRIMARY) ++primary;
    });
    draw();
    const auto confirmBody = std::dynamic_pointer_cast<ElementGroup>(confirmation->GetChildren().front());
    const auto confirmRow = std::dynamic_pointer_cast<ElementGroup>(confirmBody->GetChildren().back());
    const auto veto = confirmation->AddEventListener("action", [](ViewEvent& event) { event.PreventDefault(); });
    Require(confirmRow->GetChildren().back()->RequestFocus() &&
                host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)) &&
                confirmation->GetParent() && primary == 0, "cancel a toast action without closing");
    confirmation->RemoveEventListener(veto);
    Require(host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)) && !confirmation->GetParent() &&
                primary == 1, "perform an accepted toast action exactly once");
    int replaced = 0;
    std::vector<std::shared_ptr<Toast>> cards;
    for (int i = 0; i < 4; ++i) {
        cards.push_back(Toast::Show(*anchor, {.title_ = "Saved"}, [&](Toast::Result result) {
            if (result == Toast::Result::REPLACED) ++replaced;
        }));
    }
    Require(replaced == 1 && cards.back() && !cards.front()->GetParent() &&
            root->GetChildren().size() == 4, "bound the stack and evict the oldest card");
    for (const auto& item : cards) item->Dismiss();
    auto delivery = Notification::Delivery::UNAVAILABLE;
    Notification::Show(*anchor, {.title_ = "Backup", .progress_ = .5f},
        [&](auto value) { delivery = value; });
    Require(delivery == Notification::Delivery::IN_APP && root->GetChildren().size() == 4,
            "interactive notifications are local on every backend");
    auto stack = std::dynamic_pointer_cast<ElementGroup>(root->GetChildren().back());
    std::dynamic_pointer_cast<Toast>(stack->GetChildren().front())->Dismiss();
    int timeouts = 0;
    auto timed = Toast::Show(*anchor, {.title_ = "Saved", .duration_ = 1ms}, [&](Toast::Result result) {
        if (result == Toast::Result::TIMEOUT) ++timeouts;
    });
    draw();
    std::this_thread::sleep_for(4ms);
    draw();
    Require(timeouts == 1 && !timed->GetParent() && root->GetChildren().size() == 3,
            "expire at the requested deadline during a host draw");
    auto paused = Toast::Show(*anchor, {.title_ = "Hold", .duration_ = 10ms});
    draw();
    window->SendPointer({PointerEvent::Type::MOVE, 66, 45});
    std::this_thread::sleep_for(16ms);
    draw();
    Require(paused && paused->GetParent() && paused->GetStates().Has(ElementState::HOVER),
            "pointer over a toast pauses its timer");
    window->SendPointerLeave();
    draw();
    std::this_thread::sleep_for(16ms);
    draw();
    Require(!paused->GetParent(), "leaving the notification resumes the remaining lifetime");
    Notification::Show(*hint, {.title_ = "No owner"}, [&](auto value) { delivery = value; });
    Require(delivery == Notification::Delivery::UNAVAILABLE, "do not post from a detached element");
}

/**
 * @brief Validate XML, themes and mutation during event propagation.
 */
void CheckBuilder() {
    std::string error;
    const auto  theme = LoadThemeXml(
        R"(
        <Theme>
          <Resource name="color/accent" value="#163CBC"/>
          <Style name="Base"><Item name="height" value="32"/></Style>
          <Style name="ButtonTheme" parent="Base" component="Button">
            <Item name="button-color" value="@color/accent"/>
          </Style>
        </Theme>)",
        error);
    Require(theme.has_value(), error);
    std::string   received;
    LayoutOptions options;
    options.theme_    = &*theme;
    options.on_event_ = [&](std::string_view name, ViewEvent&) { received = name; };
    {
        ViewFactory registry;
        const auto tags = registry.GetRegisteredTags();
        Require(!tags.empty() && std::ranges::is_sorted(tags), "discover the active XML registry");
        for (const auto& tag : tags) {
            const auto instance = registry.Create(tag);
            std::string route;
            LayoutOptions contract;
            contract.on_event_ = [&](std::string_view action, ViewEvent&) { route += action; };
            contract.bind_controller_ = [&](std::string_view name, Element& target) {
                return name == "install" && target.GetOpacity() == 0.5f && target.GetParent() &&
                       target.SetOpacity(0.75f);
            };
            const auto xml = "<Flex on-capture-probe='C' on-bubble-probe='B'><" + tag +
                " id='item' opacity='0.5' bind-controller='install' on-probe='T'/></Flex>";
            const auto tree = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(xml, contract, error));
            Require(tree != nullptr, tag + " failed XML construction: " + error);
            const auto item = tree->FindViewById("item");
            const auto* fromCode = instance.get();
            const auto* fromXml = item.get();
            Require(fromCode && fromXml && typeid(*fromCode) == typeid(*fromXml) &&
                        item->GetOpacity() == 0.75f && item->EmitEvent("probe") && route == "CTB",
                    tag + " failed the shared C++/XML control and event contract");
            route.clear();
            const auto spec = Builder::View("Flex").On("capture-probe", "C").On("bubble-probe", "B")
                .Children(Builder::View(tag).Id("item").Opacity(0.5f).Controller("install")
                              .On("probe", "T"));
            const auto coded = std::dynamic_pointer_cast<ElementGroup>(BuildLayout(spec, contract, error));
            Require(coded != nullptr, tag + " failed C++ construction: " + error);
            const auto peer = coded->FindViewById("item");
            const auto* fromNode = peer.get();
            Require(fromNode && typeid(*fromNode) == typeid(*fromXml) &&
                        peer->GetOpacity() == item->GetOpacity() && peer->EmitEvent("probe") &&
                        route == "CTB",
                    tag + " failed C++/XML layout and event parity");
            const auto listener = item->AddEventListener("probe", [&](ViewEvent&) { route += 'L'; });
            route.clear();
            Require(listener && item->EmitEvent("probe") && route == "CTLB", tag + " target listener");
            item->RemoveEventListener(listener);
            route.clear();
            Require(item->EmitEvent("probe") && route == "CTB", tag + " listener removal");
        }
        std::cout << "C++/XML component and event parity: " << tags.size() << " tags\n";
        int calls = 0;
        LayoutOptions bindings;
        bindings.bind_controller_ = [&](std::string_view name, Element& element) {
            ++calls;
            const auto* group = dynamic_cast<ElementGroup*>(&element);
            return name == "accept" && group && group->FindViewById("child");
        };
        Require(!BuildLayoutXml("<Flex bind-controller='accept'><Unknown/></Flex>", bindings, error) &&
                    calls == 0, "invalid descendants must not install application controllers");
        Require(BuildLayoutXml("<Flex bind-controller='accept'><View id='child'/></Flex>",
                               bindings, error) && calls == 1, "controllers can inspect completed children");
        Require(!BuildLayoutXml("<View bind-controller='unknown'/>", bindings, error) &&
                    error.find("unknown") != std::string::npos, "diagnose rejected controller names");
        Require(!BuildLayoutXml("<View bind-controller='missing'/>", {}, error) &&
                    !BuildLayoutXml("<View bind-controller=''/>", bindings, error),
                "diagnose missing controller configuration");
    }
    auto root         = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(
        <Flex width="100%" height="100%" padding="8">
          <Button id="@+id/action" text="Launch" on-click="launch" height="40"/>
          <EditText id="@+id/entry" placeholder="Search"/>
        </Flex>)",
        options,
        error));
    Require(root != nullptr, error);
    root->Layout(SkSize::Make(320, 240));
    auto button = root->FindViewById("action");
    Require(
        button && button->GetBounds().height() == 40 && button->GetBounds().left() == 8,
        "XML precedence and Yoga placement");
    Require(button->EmitEvent("click") && received == "launch", "XML event binding");
    std::string phases;
    root->AddEventListener("change", EventPhase::CAPTURE, [&](ViewEvent&) {
        phases += "capture/";
        Require(root->RemoveChild(*button) != nullptr, "detach event target");
    });
    button->AddEventListener(
        "change", EventPhase::TARGET, [&](ViewEvent&) { phases += "target/"; });
    root->AddEventListener("change", EventPhase::BUBBLE, [&](ViewEvent& event) {
        phases += "bubble";
        event.PreventDefault();
    });
    Require(
        !button->EmitEvent("change") && phases == "capture/target/bubble",
        "dispatch retains original path after detach");
    auto       named   = std::make_shared<Element>();
    const auto name    = std::string(128, 'a');
    const auto other   = std::string(256, 'b');
    bool       sawName = false;
    Require(root->AddChild(named) && named->SetAttribute("id", name), "attach named target");
    root->AddEventListener(name, EventPhase::CAPTURE, [&](ViewEvent&) {
        Require(named->SetAttribute("id", other), "change source string during dispatch");
    });
    named->AddEventListener(
        name, EventPhase::TARGET, [&](ViewEvent& event) { sawName = event.GetType() == name; });
    Require(named->EmitEvent(named->GetId()) && sawName, "retain the event name across mutation");
    Require(
        !BuildLayoutXml("<Button bogus='x'/>", options, error) &&
            error.find("bogus") != std::string::npos,
        "invalid attribute diagnostic");
    Require(
        !BuildLayoutXml("<!DOCTYPE Flex [<!ENTITY x 'X'>]><Flex/>", options, error),
        "reject layout DTD");
}

/**
 * @brief Check custom XML component registration, ordered initialization and file properties.
 */
void CheckCustomComponent() {
    ViewFactory factory;
    Require(
        factory.Register<Detail::BuilderProbe>(
            "WorkspacePanel",
            {
                .after_children_      = {"selected-child", "confirm-child"},
                .after_configuration_ = {"on-ready"},
                .file_attributes_     = {"probe-file"},
    }),
        "register a custom panel and its XML phases");
    Require(
        !factory.Register<Detail::BuilderProbe>(
            "DuplicatePhase",
            {
                .after_children_      = {"selected-child"},
                .after_configuration_ = {"selected-child"},
            }),
        "reject conflicting attribute stages");

    std::string   error;
    std::string   action;
    LayoutOptions options;
    options.factory_   = &factory;
    options.directory_ = std::filesystem::path("test-layout") / "panels";
    options.on_event_  = [&](std::string_view name, ViewEvent&) { action = name; };
    auto panel         = std::dynamic_pointer_cast<Detail::BuilderProbe>(BuildLayoutXml(
        R"(<WorkspacePanel selected-child="content" confirm-child="content"
            probe-file="art.svg" on-ready="showPanel"><Flex id="content"/></WorkspacePanel>)",
        options,
        error));
    Require(panel != nullptr, error);
    Require(action.empty(), "install listeners after custom configuration");
    Require(
        std::filesystem::path(panel->GetFile()) == options.directory_ / "art.svg",
        "resolve a custom relative path");
    Require(factory.Register<Detail::BuilderProbe>("MediaProbe", {.src_accepts_http_ = true}),
            "register a mixed URL and local media source");
    const auto media = std::dynamic_pointer_cast<Detail::BuilderProbe>(BuildLayoutXml(
        R"(<MediaProbe src="https://media.example/video.mp4?q=1&amp;x=2"/>)", options, error));
    Require(media && media->GetFile() == "https://media.example/video.mp4?q=1&x=2",
            "preserve a media URL when the XML file has a base directory");
    Require(
        panel->SetAttribute("confirm-child", "content") && action == "showPanel",
        "deliver the custom component's runtime event");
    Require(
        !BuildLayoutXml(R"(<WorkspacePanel selected-child="missing"/>)", options, error) &&
            error.find("selected-child") != std::string::npos,
        "diagnose invalid post-child attributes by name");
    Require(
        !BuildLayoutXml(R"(<SpinBox><Label/></SpinBox>)", options, error),
        "reject declarative children for fixed composites");
}

/**
 * @brief Verify stacked styles, a cached gradient, inside borders and rounded hit regions.
 */
void CheckThemeAppearance() {
    std::string error;
    const auto  theme = LoadThemeXml(
        R"(<Theme>
            <Resource name="gradient/card" value="0 #FF0000 #0000FF"/>
            <Style name="Card" component="Flex">
                <Item name="border-color" value="#000000"/>
                <Item name="border-width" value="1"/>
                <Item name="background-gradient" value="@gradient/card"/>
            </Style>
            <Style name="AccentFrame"><Item name="border-width" value="4"/></Style>
            <Style name="Corner"><Item name="corner-radius" value="0"/></Style>
            <Style name="BodyFont" component="TextField">
                <Item name="font-family" value="sans-serif"/>
                <Item name="font-weight" value="600"/>
                <Item name="font-style" value="italic"/>
            </Style>
        </Theme>)",
        error);
    Require(theme.has_value(), error);
    LayoutOptions options;
    options.theme_ = &*theme;
    auto root      = BuildLayoutXml(
        R"(<Flex width="64" height="64" style="AccentFrame Corner" corner-radius="14"
                  clip-to-outline="true">
              <View position="absolute" left="0" top="0" width="5" height="5" background="#00FF00"/>
           </Flex>)",
        options,
        error);
    Require(root != nullptr, error);
    int presses = 0;
    root->SetPointerHandler([&](const PointerEvent& event) {
        presses += event.type_ == PointerEvent::Type::DOWN;
        return true;
    });
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(64, 64));
    Require(host && surface, "attach the themed frame");
    auto& canvas = *surface->getCanvas();
    canvas.clear(SK_ColorWHITE);
    host->Draw(canvas, {64, 64, 1, 0});
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "inspect the themed frame pixels");
    Require(
        pixels.getColor(0, 0) == SK_ColorWHITE && pixels.getColor(32, 2) == SK_ColorBLACK,
        "honor the XML radius and layered border width while clipping children");
    const auto left  = pixels.getColor(12, 32);
    const auto right = pixels.getColor(51, 32);
    Require(
        SkColorGetR(left) > SkColorGetB(left) && SkColorGetB(right) > SkColorGetR(right),
        "resolve a gradient token and fill across the logical width");
    window->SendPointer({PointerEvent::Type::DOWN, 1, 1});
    window->SendPointer({PointerEvent::Type::UP, 1, 1});
    window->SendPointer({PointerEvent::Type::DOWN, 32, 32});
    window->SendPointer({PointerEvent::Type::UP, 32, 32});
    Require(presses == 1, "rounded hit testing agrees with the painted clip");
    Require(
        root->SetAttribute("background-gradient", "none") &&
            root->SetAttribute("background", "#00FF00"),
        "replace the gradient with a flat color");
    host->Draw(canvas, {64, 64, 1, 0});
    Require(
        pixels.getColor(32, 32) == SK_ColorGREEN,
        "invalidate the cached gradient on style changes");
    Require(
        BuildLayoutXml("<TextField text='Sample'/>", options, error) != nullptr,
        "share themed font attributes with native text editors");
    Require(!BuildLayoutXml("<Label font-weight='1001'/>", {}, error), "validate font weights");

    auto shadow = BuildLayoutXml(
        R"(
        <Flex width="64" height="64">
          <View position="absolute" left="10" top="10" width="20" height="20"
                background="#FF0000" shadow="8 4 0 #000000"/>
        </Flex>)",
        {},
        error);
    Require(shadow && host->SetRoot(shadow), "build a card with an outside shadow");
    canvas.clear(SK_ColorWHITE);
    host->Draw(canvas, {64, 64, 1, 0});
    Require(
        pixels.getColor(20, 20) == SK_ColorRED && pixels.getColor(34, 20) == SK_ColorBLACK &&
            pixels.getColor(43, 20) == SK_ColorWHITE,
        "paint the shadow outside the card without affecting layout bounds");
}

/**
 * @brief Switch a shared palette across two mounted layouts while preserving editor state.
 */
void CheckLiveThemeSession() {
    Theme light;
    light.SetResource("color/panel", "#FFFFFF");
    light.SetResource("color/ink", "#252525");
    const auto session = std::make_shared<ThemeSession>(light);
    int events = 0;
    LayoutOptions options;
    options.theme_session_ = session;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        Require(action == "theme" && event.GetPhase() == EventPhase::TARGET &&
                    std::get<std::string>(event.GetValue()).empty(),
                "notify a layout after committing its standalone palette");
        ++events;
    };
    constexpr auto kLayout = R"(
        <Flex background="@color/panel" on-theme-changed="theme">
          <TextField id="editor" width="110" height="28" text-color="@color/ink"/>
          <ScrollView id="scroll" width="110" height="30">
            <View height="200" flex-shrink="0"/>
          </ScrollView>
        </Flex>)";
    std::string error;
    const auto first = ElementHost::Attach(std::make_shared<TestWindow>(),
                                          BuildLayoutXml(kLayout, options, error));
    const auto second = ElementHost::Attach(std::make_shared<TestWindow>(),
                                           BuildLayoutXml(kLayout, options, error));
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(180, 80));
    Require(first && second && surface, error);
    first->SetThemeSession(session);
    second->SetThemeSession(session);
    const auto color = [&](const auto& host) {
        host->Draw(*surface->getCanvas(), {180, 80, 1});
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "sample each mounted palette");
        return pixels.getColor(160, 40);
    };
    Require(color(first) == SK_ColorWHITE && color(second) == SK_ColorWHITE && events == 0 &&
                first->GetThemeSession() == second->GetThemeSession(),
            "mount separate layouts on one session");
    const auto editor = first->Find<TextField>("editor");
    const auto scroll = first->Find<ScrollView>("scroll");
    Require(editor && scroll && editor->RequestFocus(), "focus the first mounted editor");
    TextInputEvent input;
    input.type_ = TextInputEvent::Type::COMMIT;
    input.text_ = u"编辑";
    Require(first->OnTextInput(input) && editor->GetText() == "编辑", "edit before switching");
    scroll->ScrollTo(42);
    Require(scroll->GetScrollOffset() == 42, "scroll before switching");
    auto dark = light;
    dark.SetResource("color/panel", "#202020");
    dark.SetResource("color/ink", "#F0F0F0");
    Require(session->SetTheme(dark) && events == 2 && color(first) == 0xff202020 &&
                color(second) == 0xff202020 && first->Find("editor") == editor &&
                scroll->GetScrollOffset() == 42,
            "repaint both layouts while preserving element identity and scroll position");
    Require(first->OnTextInput(MakeTextCommand(TextCommand::UNDO)) && editor->GetText().empty(),
            "retain the focused editor and its undo stack through the palette change");
    Require(session->SetTheme(dark) && events == 2, "skip unchanged palettes and notifications");

    Theme missing;
    missing.SetResource("color/panel", "#00FF00");
    auto invalid = dark;
    invalid.SetResource("color/panel", "#00FF00");
    invalid.SetResource("color/ink", "invalid-color");
    Require(!session->SetTheme(missing) && !session->SetTheme(invalid) && events == 2 &&
                session->GetTheme() == dark && color(first) == 0xff202020 &&
                color(second) == 0xff202020,
            "restore the previous palette when a bound attribute rejects a switch");
}

/**
 * @brief Time shared palette updates across 50,000 existing color bindings.
 * @param output Destination for CPU-side palette application timings.
 */
void CheckThemeSwitchPerformance(std::ostream& output) {
    constexpr std::size_t kCount = 50000;
    Theme light;
    light.SetResource("color/cell", "#EEEEEE");
    auto dark = light;
    dark.SetResource("color/cell", "#252525");
    ThemeSession session(light);
    std::vector<std::shared_ptr<Element>> cells;
    cells.reserve(kCount);
    for (std::size_t index = 0; index < kCount; ++index) {
        auto cell = std::make_shared<Element>();
        Require(cell->SetAttribute("background", "#EEEEEE"), "initialize the timed surface color");
        session.GetBindings().Add(cell, "background", "@color/cell", "#EEEEEE");
        cells.push_back(std::move(cell));
    }
    const auto measure = [&](std::string_view workload, bool alternate) {
        std::array<double, 30> samples{};
        for (std::size_t index = 0; index < samples.size(); ++index) {
            const auto start = Window::Clock::now();
            const bool accepted = session.SetTheme(alternate && index % 2 == 0 ? dark : light);
            samples[index] = std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count();
            Require(accepted, "apply the palette to each timed element");
        }
        std::ranges::sort(samples);
        output << workload << ", " << kCount << " bindings (ms)  p50 " << samples[samples.size() / 2]
               << "  p95 " << samples[samples.size() * 95 / 100 - 1] << "  max " << samples.back() << '\n';
    };
    measure("Palette switch", true);
    measure("Identical palette", false);
}

/**
 * @brief Verify semantic events are routed once and scrolling is coalesced before paint.
 */
void CheckSemanticNotifications() {
    std::vector<std::pair<std::string, EventPhase>> route;
    std::vector<float> offsets;
    std::vector<bool> running;
    std::vector<std::string> selections;
    LayoutOptions options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        if (action == "scroll") {
            offsets.push_back(std::get<float>(event.GetValue()));
        } else if (action == "spinner") {
            running.push_back(std::get<bool>(event.GetValue()));
        } else if (action == "tab") {
            selections.push_back(std::get<std::string>(event.GetValue()));
        } else {
            Require(std::get<float>(event.GetValue()) == 0.75f, "publish the committed fraction");
            route.emplace_back(action, event.GetPhase());
        }
    };
    std::string error;
    const auto root = BuildLayoutXml(R"(
        <Flex on-capture-value-changed="capture" on-bubble-value-changed="bubble">
          <ProgressBar id="bar" value="0.5" height="20" on-value-changed="bar"/>
          <Slider id="slider" value="0.5" height="20" on-value-changed="slider"/>
          <ActivityIndicator id="spinner" running="false" height="20" on-running-changed="spinner"/>
          <TabView id="tabs" height="40" selected-index="1" on-selection-changed="tab">
            <TabPage id="first"/><TabPage id="second"/>
          </TabView>
          <ScrollView id="scroll" height="40" on-scroll-changed="scroll">
            <View height="200" flex-shrink="0"/>
          </ScrollView>
        </Flex>)", options, error);
    const auto host = ElementHost::Attach(std::make_shared<TestWindow>(), root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(180, 160));
    Require(host && surface, error);
    Require(route.empty() && running.empty() && selections.empty(),
            "configure controls before delivering their target events");
    const auto bar = host->Find<ProgressBar>("bar");
    const auto slider = host->Find<Slider>("slider");
    const auto spinner = host->Find<ActivityIndicator>("spinner");
    const auto tabs = host->Find<TabView>("tabs");
    const auto scroll = host->Find<ScrollView>("scroll");
    Require(bar && slider && spinner && tabs && scroll, "find each semantic event source");
    int typed = 0;
    slider->SetOnValueChanged([&](float value) { typed += value == 0.75f; });
    bar->SetValue(0.75f);
    bar->SetValue(0.75f);
    slider->SetValue(0.75f);
    spinner->SetRunning(true);
    spinner->SetRunning(true);
    spinner->SetRunning(false);
    Require(tabs->Select(0) && tabs->Select(0), "select a valid tab twice");
    Require(typed == 1 && running == std::vector<bool>{true, false} &&
                selections == std::vector<std::string>{"0"} &&
                route == std::vector<std::pair<std::string, EventPhase>>{
                    {"capture", EventPhase::CAPTURE}, {"bar", EventPhase::TARGET}, {"bubble", EventPhase::BUBBLE},
                    {"capture", EventPhase::CAPTURE}, {"slider", EventPhase::TARGET}, {"bubble", EventPhase::BUBBLE}},
            "notify one committed change through capture, target and bubble");
    host->Draw(*surface->getCanvas(), {180, 160, 1});
    scroll->ScrollTo(20);
    scroll->ScrollTo(80);
    Require(offsets.empty(), "batch scroll updates before the native paint entry");
    host->Draw(*surface->getCanvas(), {180, 160, 1});
    host->Draw(*surface->getCanvas(), {180, 160, 1});
    Require(offsets == std::vector<float>{0.5f}, "deliver only the final scroll position for the frame");
}

/**
 * @brief Verify vector icon layout, state artwork and runtime decoration changes.
 */
void CheckBorderlessButtons() {
    std::string error;
    // Centering an icon and a caption can put their bounds just below a whole pixel.
    // Packing a label down to its measured width must not replace its last glyphs with dots.
    struct CaptionProbe : Label {
        using Label::Label;
        using Label::DrawText;
        using Label::MeasureContent;
    };
    const auto captionSurface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(160, 32));
    Require(static_cast<bool>(captionSurface), "allocate the caption raster test");
    for (const auto* text : {"Save", "Search", "保存更改"}) {
        CaptionProbe caption(text);
        caption.SetFontSize(12);
        caption.SetTextColor(SK_ColorBLACK);
        const auto natural = caption.MeasureContent();
        const auto render = [&](float width) {
            auto* canvas = captionSurface->getCanvas();
            canvas->clear(SK_ColorWHITE);
            caption.DrawText(*canvas, SkRect::MakeWH(width, 32), false);
            SkPixmap pixels;
            Require(captionSurface->peekPixels(&pixels), "read back a single test caption");
            return std::string(static_cast<const char*>(pixels.addr()), pixels.computeByteSize());
        };
        const auto reference = render(160);
        Require(render(natural.width() - .0001f) == reference && render(natural.width() * .55f) != reference,
                "keep fractional fits and ellipsize genuine overflow");
    }
    const auto automatic = std::dynamic_pointer_cast<Button>(BuildLayout(
        Builder::Button("Save").Icon("check").FontSize(13).AutoIconSize(), {}, error));
    const auto declarative = std::dynamic_pointer_cast<Button>(BuildLayoutXml(
        R"(<Button icon="check" text="Save" font-size="13" icon-size="auto"/>)", {}, error));
    Require(automatic && declarative && automatic->GetIconSize() == 12 &&
            automatic->GetIconSize() == declarative->GetIconSize(),
            "size glyphs against the caption identically in C++ and XML");
    Require(automatic->SetAttribute("font-size", "17") && automatic->GetIconSize() == 16 &&
            automatic->SetIconSize(15) && !automatic->SetIconSize(-1) &&
            !automatic->SetIconSize(std::numeric_limits<float>::infinity()) &&
            automatic->GetIconSize() == 15 && automatic->SetAttribute("icon-size", "auto") &&
            automatic->GetIconSize() == 16, "preserve a valid explicit size until automatic sizing resumes");
    const auto button = std::dynamic_pointer_cast<Button>(BuildLayout(
        Builder::Button("Share").Borderless().Icon("share").IconSize(16).IconGap(6).FontSize(13)
            .PaddingHorizontal(10).PaddingVertical(5).Attr("icon-color", "#FF0000"), {}, error));
    const auto xml = std::dynamic_pointer_cast<Button>(BuildLayoutXml(
        R"(<Button borderless="true" text="Share" icon="share" font-size="13" icon-size="16"
                   icon-gap="6" padding-horizontal="10" padding-vertical="5" icon-color="#FF0000"/>)",
        {}, error));
    Require(button && xml && button->IsBorderless() && xml->IsBorderless(), "build borderless buttons");
    auto row = std::dynamic_pointer_cast<ElementGroup>(BuildLayout(
        Builder::View("Flex").Attr("align-items", "start").Children(
            Builder::Button().Id("action").Borderless().Icon("more").IconSize(16).Padding(0)), {}, error));
    auto action = row ? row->FindViewById("action") : nullptr;
    Require(action != nullptr, "build a tightly fitted toolbar item");
    const auto fits = [&](float width, float height) {
        row->Layout({160, 100});
        return action->GetBounds().width() == width && action->GetBounds().height() == height;
    };
    Require(fits(16, 26), "zero padding removes default button insets but retains minimum height");
    Require(action->SetAttribute("padding", "8") && fits(32, 32), "uniform button padding");
    Require(action->SetAttribute("padding-horizontal", "12") && fits(40, 32), "independent axis padding");
    Require(action->SetAttribute("icon-size", "20") && fits(44, 36), "remeasure after resizing the icon");
    Require(action->SetAttribute("text", "Edit") && action->SetAttribute("font-size", "12"),
            "add a compact caption");
    row->Layout({160, 100});
    const float compactWidth = action->GetBounds().width();
    Require(action->SetAttribute("font-size", "20"), "enlarge the caption");
    row->Layout({160, 100});
    Require(action->GetBounds().width() > compactWidth, "font size reflows the icon and text group");
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(160, 40));
    SkPixmap pixels;
    Require(surface && surface->peekPixels(&pixels), "inspect borderless button");
    auto& canvas = *surface->getCanvas();
    const auto paint = [&](Button& view) {
        canvas.clear(SK_ColorTRANSPARENT);
        view.Layout({160, 40});
        view.Paint(canvas);
    };
    const auto iconStart = [&] {
        for (int x = 0; x < 160; ++x) {
            for (int y = 0; y < 40; ++y) {
                auto color = pixels.getColor(x, y);
                if (SkColorGetR(color) > 220 && SkColorGetG(color) < 20 && SkColorGetA(color) > 100) return x;
            }
        }
        return -1;
    };
    paint(*button);
    const int leading = iconStart();
    Require(leading > 20 && leading < 72 && !pixels.getColor(4, 20), "clear unframed leading button");
    paint(*xml);
    Require(iconStart() == leading, "C++ and XML use the same icon metrics");
    Require(button->SetAttribute("icon-position", "trailing"), "set trailing icon");
    paint(*button);
    const int trailing = iconStart();
    Require(trailing > 80 && trailing < 120, "keep a trailing icon beside the centred caption");
    Require(button->SetAttribute("icon-gap", "16"), "increase gap");
    paint(*button);
    Require(iconStart() == trailing + 5, "centre the complete icon and label group");
    Require(button->SetAttribute("direction", "rtl"), "mirror a trailing icon");
    paint(*button);
    Require(iconStart() == leading - 5, "trailing gap mirrors in RTL");
    button->SetText("");
    paint(*button);
    const int iconOnly = iconStart();
    Require(iconOnly > 70 && iconOnly < 80 && button->SetAttribute("icon-gap", "70"), "centre icon only");
    paint(*button);
    Require(iconStart() == iconOnly, "ignore gaps without a caption");
    for (auto name : {"back", "forward", "up", "down", "check", "share", "more", "search",
                      "minimize", "maximize", "restore", "close", "calendar"}) {
        Require(button->SetAttribute("icon", name), "set stock glyph");
        paint(*button);
        Require(iconStart() >= 0, "paint stock glyph without an image file");
    }
    Require(!button->SetAttribute("icon", "unknown") && !button->SetAttribute("icon-gap", "-1") &&
            !button->SetAttribute("icon-size", "-2"), "reject invalid icon properties");
    button->SetStatePreview(ElementState::HOVER);
    paint(*button);
    const auto hover = SkColorGetA(pixels.getColor(4, 20));
    button->SetStatePreview(ElementState::PRESSED);
    paint(*button);
    Require(hover > 0 && SkColorGetA(pixels.getColor(4, 20)) > hover, "distinct hover and press feedback");
    button->SetStatePreview({});
    button->SetEnabled(false);
    paint(*button);
    Require(!pixels.getColor(4, 20), "disabled borderless button has no background");
    button->SetEnabled(true);
    button->SetText("Edit");
    Require(button->SetAttribute("icon", "none"), "return to text only");
    paint(*button);
    Require(iconStart() < 0, "clear the glyph");
    button->SetBorderless(false);
    paint(*button);
    Require(pixels.getColor(4, 20) != 0, "restore original button surface");
}

/** Exercise toolbar button feedback through a real host, without a stylesheet. */
void CheckBorderlessInput() {
    std::string error;
    auto button = std::dynamic_pointer_cast<Button>(BuildLayout(
        Builder::Button().Borderless().Icon("more").IconSize(16).Padding(0)
            .Attr("accessibility-label", "More"), {}, error));
    auto window = std::make_shared<TestWindow>();
    auto host = ElementHost::Attach(window, button);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(80, 32));
    Require(button && host && surface, "attach toolbar action");
    auto& canvas = *surface->getCanvas();
    window->SendKeyboardFocus(true);
    host->Draw(canvas, {80, 32, 1, 0});
    const auto sample = [&](int x) {
        canvas.clear(SK_ColorTRANSPARENT);
        button->Paint(canvas);
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "read toolbar pixels");
        return pixels.getColor(x, 16);
    };
    const auto send = [&](PointerEvent::Type type, float x = 40) {
        window->SendPointer({type, x, 16});
    };
    int clicks = 0;
    button->SetOnClick([&] { ++clicks; });
    Require(SkColorGetA(sample(40)) > 180 && SkColorGetR(sample(40)) < 60, "dark toolbar ink");
    send(PointerEvent::Type::MOVE);
    const auto hover = SkColorGetA(sample(10));
    send(PointerEvent::Type::DOWN);
    Require(hover && SkColorGetA(sample(10)) > hover, "pointer press deepens toolbar feedback");
    send(PointerEvent::Type::MOVE, 110);
    send(PointerEvent::Type::UP, 110);
    Require(!clicks, "release outside cancels the toolbar click");
    send(PointerEvent::Type::MOVE);
    send(PointerEvent::Type::DOWN);
    send(PointerEvent::Type::UP);
    host->OnPointerLeave();
    const auto node = window->GetAccessibilityNode(*button);
    Require(clicks == 1 && node && node->focused_ && !sample(1) && !sample(10),
            "pointer focus remains accessible without a keyboard ring");
    Require(host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)) && clicks == 2 && sample(1),
            "keyboard activation restores visible focus");
    window->SendKeyboardFocus(false);
    Require(!sample(1), "hide inactive toolbar focus");
    window->SendKeyboardFocus(true);
    Require(button->SetAttribute("focus-ring-color", "transparent") && !sample(1),
            "respect explicit transparent focus color");
    window->SetTestDark(true);
    Require(SkColorGetR(sample(40)) > 220, "light toolbar ink on dark windows");
    button->SetTextColor(SK_ColorWHITE);
    window->SetTestDark(false);
    Require(SkColorGetR(sample(40)) == 255, "preserve explicit white ink");
    button->SetEnabled(false);
    send(PointerEvent::Type::DOWN);
    send(PointerEvent::Type::UP);
    host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE));
    Require(clicks == 2 && !sample(10) && SkColorGetA(sample(40)) < 150,
            "disabled toolbar action is muted and inert");

    auto animated = std::dynamic_pointer_cast<Button>(BuildLayout(
        Builder::Button().Borderless().Icon("more").Transition(), {}, error));
    auto clock = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    auto animatedHost = ElementHost::Attach(clock, animated);
    Require(animated && animatedHost, "attach a toolbar with a display clock");
    animatedHost->Draw(canvas, {80, 32, 1, 0});
    const auto feedback = [&] {
        canvas.clear(SK_ColorTRANSPARENT);
        animated->Paint(canvas);
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "sample toolbar transition");
        return pixels.getColor(10, 16);
    };
    clock->SendPointer({PointerEvent::Type::MOVE, 40, 16});
    Require(animated->GetState() == ElementState::HOVER && !feedback(),
            "unthemed toolbar eases from its transparent resting state");
    clock->SetTestReducedMotion(true);
    animatedHost->OnPointerLeave();
    clock->SendPointer({PointerEvent::Type::MOVE, 40, 16});
    Require(feedback() != 0, "reduced motion presents the hover endpoint immediately");
}

/** Check fractional progress inside the rounded track in both directions. */
void CheckProgressBarOutline() {
    ProgressBar bar;
    Require(bar.SetAttribute("track-height", "10") &&
                bar.SetAttribute("progress-color", "#FF0000") &&
                bar.SetAttribute("track-color", "#0000FF"),
            "prepare distinct track colors");
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(125, 25));
    Require(static_cast<bool>(surface), "allocate a fractional-scale progress drawable");
    auto& canvas = *surface->getCanvas();
    canvas.scale(1.25f, 1.25f);
    const auto draw = [&] {
        canvas.clear(SK_ColorTRANSPARENT);
        bar.Layout(SkSize::Make(100, 20));
        bar.Paint(canvas);
    };
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "inspect the progress silhouette");
    bar.SetValue(0.025f);
    draw();
    Require(pixels.getColor(2, 12) == SK_ColorRED && pixels.getColor(120, 12) == SK_ColorBLUE &&
                pixels.getColor(0, 7) == SK_ColorTRANSPARENT,
            "clip a short left-to-right fill at 125 percent scale");
    Require(bar.SetAttribute("direction", "rtl"), "switch writing direction");
    draw();
    Require(pixels.getColor(122, 12) == SK_ColorRED && pixels.getColor(4, 12) == SK_ColorBLUE &&
                pixels.getColor(124, 7) == SK_ColorTRANSPARENT,
            "mirror the same fill without changing the track outline");
    Require(bar.SetAttribute("raised", "true") && bar.SetAttribute("track-height", "6"),
            "enable rounded desktop progress");
    bar.SetValue(.5f);
    draw();
    Require(pixels.getColor(63, 12) == SK_ColorRED && pixels.getColor(63, 9) != SK_ColorRED &&
            pixels.getColor(61, 12) == SK_ColorBLUE, "rounded RTL fill ends at its measured value");
    bar.SetValue(.01f);
    draw();
    Require(pixels.getColor(124, 8) == SK_ColorTRANSPARENT &&
            SkColorGetR(pixels.getColor(124, 12)) > 0, "short progress stays inside the rail");
}

/**
 * @brief Check CSS shadow stacking, inset clipping and stable geometry on a 2x tiled surface.
 */
void CheckBoxShadows() {
    std::string error;
    const auto root = BuildLayoutXml(R"(
        <Flex background="#FFFFFF">
          <View id="card" position="absolute" left="20" top="20" width="24" height="24"
                corner-radius="4" background="#FFFFFF"
                box-shadow="8px 0 0 4px rgba(255, 0, 0, 0.5), 8px 0 0 4px #0000FF, inset 0 0 0 3px #000000"/>
        </Flex>)", {}, error);
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(144, 128));
    Require(host && surface, error);
    root->SetTileCaching(true);
    const auto card = host->Find("card");
    Require(static_cast<bool>(card), "find the shadowed card");
    auto& canvas = *surface->getCanvas();
    canvas.scale(2, 2);
    const auto draw = [&] { host->Draw(canvas, {144, 128, 2}); };
    draw();
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "sample the 2x shadow geometry");
    const auto sample = [&](int x, int y) { return pixels.getColor(2 * x, 2 * y); };
    const auto overlap = sample(49, 32);
    Require(SkColorGetR(overlap) >= 127 && SkColorGetB(overlap) >= 126 &&
                SkColorGetG(overlap) == 0 && sample(21, 32) == SK_ColorBLACK &&
                sample(32, 32) == SK_ColorWHITE && window->PickElement({49, 32}) == root,
            "stack outer colors and clip the inset without extending pointer hit bounds");
    Require(!card->SetAttribute("box-shadow", "0 3px -4px #AA0000") &&
                !card->SetAttribute("box-shadow", "0 3px rgb(0, 0, 0),") &&
                !card->SetAttribute("box-shadow", "0 0 rgba(0,0,0,2)"),
            "reject invalid layers before replacing the existing stack");
    draw();
    Require(sample(49, 32) == overlap, "retain shadows when parsing fails");
    Require(card->SetAttribute("box-shadow", "-4px 0 6px -1px rgba(0, 0, 0, 50%)"),
            "replace both the inner and outer layers with a blurred shadow");
    draw();
    Require(sample(18, 32) != SK_ColorWHITE && sample(49, 32) == SK_ColorWHITE &&
                sample(21, 32) == SK_ColorWHITE,
            "clear the previous shadow footprint and render the new one");
    Require(card->SetAttribute("box-shadow", "none"), "clear the shadow stack");
    draw();
    Require(sample(18, 32) == SK_ColorWHITE, "remove the shadow from the painted tiles");
}

/**
 * @brief Require opt-in before dispatching a file drop and retain native input routing order.
 */
void CheckFileDropRouting() {
    constexpr auto kPosition = SkPoint::Make(20, 20);
    const std::vector<std::filesystem::path> expected{std::filesystem::path(u8"/tmp/笔记.md"),
                                                      std::filesystem::path("/tmp/images")};
    std::vector<std::string> phases;
    LayoutOptions options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        const auto& files = std::get<FileDropEvent>(event.GetValue());
        Require(files.paths_ == expected && files.position_ == kPosition &&
                    event.GetWindowPointerPosition() == kPosition && event.GetTarget().GetId() == "target",
                "deliver complete paths and the logical drop position through every phase");
        phases.emplace_back(action);
    };
    std::string error;
    const auto root = BuildLayoutXml(R"(
        <Flex on-capture-file-drop="capture" on-bubble-file-drop="bubble">
          <Flex id="target" height="48" on-file-drop="target"><Label text="Drop files"/></Flex>
          <View height="40" accept-file-drop="false" on-file-drop="disabled"/>
        </Flex>)", options, error);
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 100));
    Require(host && surface, error);
    host->Draw(*surface->getCanvas(), {120, 100, 1});
    const auto target = host->Find("target");
    Require(target && !target->AcceptsFileDrop() && !window->CanDropFiles(kPosition) &&
                !window->DispatchFileDrop({kPosition, expected}) && phases.empty(),
            "listeners alone do not enable file drops");
    Require(target->SetAttribute("accept-file-drop", "true") && window->CanDropFiles(kPosition) &&
                window->DispatchFileDrop({kPosition, expected}) &&
                phases == std::vector<std::string>{"capture", "target", "bubble"},
            "route a file drop to an explicitly enabled component");
    target->SetEnabled(false);
    Require(!window->CanDropFiles(kPosition) && !window->DispatchFileDrop({kPosition, expected}),
            "reject an opted-in component while disabled");
    target->SetEnabled(true);
    target->SetAcceptsFileDrop(false);
    Require(!window->CanDropFiles(kPosition), "allow an application to revoke drop acceptance");
}

/**
 * @brief Verify that one physical inside pixel survives DPI changes and tile replay.
 */
void CheckPhysicalBorder() {
    std::string error;
    const auto root = BuildLayoutXml(R"(
        <Flex background="#FFFFFF">
          <View id="card" position="absolute" left="8" top="8" width="32" height="24"
                background="#FFFFFF" border-width="hairline" border-color="#000000"/>
        </Flex>)", {}, error);
    Require(static_cast<bool>(root), error);
    const auto group = std::dynamic_pointer_cast<ElementGroup>(root);
    const auto card = group ? group->FindViewById("card") : nullptr;
    Require(static_cast<bool>(card), "find the inset stroke fixture");
    for (const bool tiled : {false, true}) {
        root->SetTileCaching(tiled);
        Require(card->SetAttribute("border-width", tiled ? "1px" : "hairline"), "physical stroke alias");
        for (const float scale : {1.f, 1.25f, 1.5f, 1.75f, 2.f}) {
            const auto size = static_cast<int>(64 * scale);
            const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(size, size));
            Require(static_cast<bool>(surface), "allocate the target physical scale");
            auto& canvas = *surface->getCanvas();
            canvas.scale(scale, scale);
            root->Layout(SkSize::Make(64, 64));
            root->Paint(canvas);
            root->Paint(canvas);
            SkPixmap pixels;
            const auto left = static_cast<int>(8 * scale);
            const auto center = static_cast<int>(20 * scale);
            Require(surface->peekPixels(&pixels) && pixels.getColor(left - 1, center) == SK_ColorWHITE &&
                        pixels.getColor(left, center) == SK_ColorBLACK &&
                        pixels.getColor(left + 1, center) == SK_ColorWHITE &&
                        pixels.getColor(center, left) == SK_ColorBLACK &&
                        pixels.getColor(center, left + 1) == SK_ColorWHITE,
                    "one physical pixel remains one pixel across raster scales and cached tiles");
        }
    }
}

/**
 * @brief Verify each themeable button state and the geometry of a captured release.
 */
void CheckButtonAppearance() {
    std::string error;
    auto        button = std::dynamic_pointer_cast<Button>(BuildLayoutXml(
        R"(<Button width="64" height="48" corner-radius="12" clip-to-outline="true"
            button-color="#203858" pressed-color="#FF0000" disabled-color="#00FF00"
            focus-ring-color="#0000FF" focus-ring-width="2"/>)",
        {},
        error));
    Require(button != nullptr, error);
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, button);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(64, 48));
    Require(host && surface, "attach the themed button");
    int clicks = 0;
    button->SetOnClick([&] { ++clicks; });
    const auto draw = [&] {
        surface->getCanvas()->clear(SK_ColorWHITE);
        host->Draw(*surface->getCanvas(), {64, 48, 1, 0});
    };
    draw();
    SkPixmap pixels;
    Require(
        surface->peekPixels(&pixels) && pixels.getColor(32, 24) == 0xff203858,
        "paint the ordinary button fill");
    window->SendPointer({PointerEvent::Type::DOWN, 32, 24});
    draw();
    Require(
        pixels.getColor(32, 24) == SK_ColorRED && pixels.getColor(32, 2) == SK_ColorBLUE,
        "paint configurable pressed and focus states");
    window->SendPointer({PointerEvent::Type::MOVE, 0, 0});
    draw();
    Require(
        pixels.getColor(32, 24) == 0xff203858, "disarm the pressed style outside the rounded clip");
    window->SendPointer({PointerEvent::Type::UP, 0, 0});
    Require(clicks == 0, "discard release outside the painted button shape");
    button->SetEnabled(false);
    draw();
    Require(pixels.getColor(32, 24) == SK_ColorGREEN, "paint the configured disabled fill");
}

/**
 * @brief Verify structural edits during drawing leave the current traversal valid.
 */
void CheckDrawingMutation() {
    ElementGroup root;
    auto         editor      = std::make_shared<CanvasView>();
    auto         removed     = std::make_shared<CanvasView>();
    auto         replacement = std::make_shared<CanvasView>();
    for (const auto& child : {editor, removed, replacement}) {
        Require(child->SetAttribute("height", "20"), "give drawing probes a visible height");
    }
    Require(root.AddChild(editor) && root.AddChild(removed), "install drawings");
    int staleDraws = 0;
    int newDraws   = 0;
    editor->SetDrawHandler([&](SkCanvas&, const SkRect&) {
        Require(root.RemoveChild(*removed) && root.AddChild(replacement), "edit a drawing tree");
        editor->SetDrawHandler({});
    });
    removed->SetDrawHandler([&](SkCanvas&, const SkRect&) { ++staleDraws; });
    replacement->SetDrawHandler([&](SkCanvas&, const SkRect&) { ++newDraws; });
    auto       surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(64, 64));
    const auto size    = SkSize::Make(64, 64);
    root.Layout(size);
    root.Paint(*surface->getCanvas());
    Require(staleDraws == 0 && newDraws == 0, "skip removed children during the active frame");
    root.Layout(size);
    root.Paint(*surface->getCanvas());
    Require(newDraws == 1, "paint the replacement after layout on the next frame");
}

/**
 * @brief Check XML navigation, runtime ordering and scrollbar interaction.
 */
void CheckContainers() {
    std::string error;
    auto        tabs = std::dynamic_pointer_cast<TabView>(BuildLayoutXml(
        R"(
       <TabView selected-index="1">
         <TabPage id="a" title="A" flex-grow="1"/>
         <TabPage id="b" title="B" flex-grow="1"/>
       </TabView>)",
        {},
        error));
    Require(tabs && tabs->GetSelectedIndex() == 1, error.empty() ? "select XML tab" : error);
    Require(
        tabs->MoveChild(1, 0) && tabs->GetSelectedIndex() == 0,
        "preserve selected page when rearranging tabs");
    auto first = tabs->FindViewById("b");
    Require(
        first && tabs->RemoveChild(*first) && tabs->GetSelectedIndex() == 0,
        "detach selected page and retain a valid tab");

    auto scrolling = std::dynamic_pointer_cast<ScrollView>(BuildLayoutXml(
        R"(
      <ScrollView width="160" height="100">
        <Button height="170" flex-shrink="0" text="Inside viewport"/>
        <View height="100" flex-shrink="0"/>
      </ScrollView>)",
        {},
        error));
    Require(scrolling != nullptr, error);
    auto host    = ElementHost::Attach(std::make_shared<TestWindow>(), scrolling);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && surface, "attach scrolling test");
    host->Draw(*surface->getCanvas(), {320, 240, 1, 0});
    host->OnPointer({PointerEvent::Type::DOWN, 155, 12});
    host->OnPointer({PointerEvent::Type::MOVE, 155, 95});
    host->OnPointer({PointerEvent::Type::UP, 155, 95});
    Require(scrolling->GetScrollOffset() > 100, "drag the scrollbar over interactive children");
}

/**
 * @brief Verify a themed editor paints a single smooth outline at Retina scale.
 */
void CheckEditorOutline() {
    std::string error;
    auto        root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex background="#000000">
            <TextField id="editor" position="absolute" left="8" top="8" width="80" height="32"
                       corner-radius="7" clip-to-outline="true"
                       border-width="1" border-color="#FF0000" outline-color="#00FF00"
                       outline-width="1" accent-color="#0000FF" background="#FFFFFF"/>
        </Flex>)",
        {},
        error));
    Require(static_cast<bool>(root), error);
    auto editor  = root->FindViewById("editor");
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(192, 96));
    Require(editor && host && surface, "attach the Retina editor fixture");
    auto& canvas = *surface->getCanvas();
    canvas.scale(2, 2);
    const auto draw = [&] { host->Draw(canvas, {192, 96, 2, 0}); };
    draw();
    Require(
        window->PickElement({40, 20}) == editor && window->PickElement({8, 8}) == root &&
            !window->PickElement({100, 35}),
        "pick in logical pixels at Retina scale and respect rounded clipping");
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "inspect physical pixels around the editor");
    Require(
        pixels.getColor(16, 16) == SK_ColorBLACK && pixels.getColor(96, 16) == SK_ColorRED &&
            pixels.getColor(96, 18) == SK_ColorWHITE,
        "paint a single red border and white interior when unfocused");
    bool hasOuterCoverage = false;
    for (int y = 16; y < 24; ++y) {
        for (int x = 16; x < 24; ++x) {
            const auto color = pixels.getColor(x, y);
            Require(SkColorGetG(color) == SkColorGetB(color), "omit the default green outline");
            hasOuterCoverage |=
                SkColorGetR(color) > 0 && SkColorGetR(color) < 255 && SkColorGetG(color) == 0;
        }
    }
    Require(hasOuterCoverage, "retain antialiased outer-corner samples at 2x");
    Require(editor->RequestFocus(), "focus the same editor without changing its geometry");
    draw();
    Require(
        pixels.getColor(96, 16) == SK_ColorBLUE && pixels.getColor(96, 18) == SK_ColorWHITE &&
            pixels.getColor(16, 16) == SK_ColorBLACK,
        "replace the theme outline with one focus outline on the same rounded frame");
}

/** A detached visual preview needs a ring without assigning input focus. */
void CheckFocusPreviews() {
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(160, 36));
    Require(surface != nullptr, "allocate focus preview raster");
    for (const auto* xml : {"<CheckBox/>", "<RadioButton/>", "<Switch/>", "<Slider/>"}) {
        std::string error;
        auto control = BuildLayoutXml(xml, {}, error);
        Require(control != nullptr, "build focus preview fixture");
        control->Layout(SkSize::Make(160, 36));
        const auto sample = [&](ElementState state) {
            control->SetStatePreview(state);
            surface->getCanvas()->clear(SK_ColorWHITE);
            control->Paint(*surface->getCanvas());
            SkPixmap pixels;
            Require(surface->peekPixels(&pixels), "read focus preview");
            const auto* first = pixels.addr32();
            return std::vector<std::uint32_t>(first, first + pixels.width() * pixels.height());
        };
        const auto normal = sample(ElementState::NORMAL);
        Require(normal != sample(ElementState::FOCUS) && normal == sample(ElementState::NORMAL),
                "focus preview must visibly change the control and clear without a residual ring");
    }
}

void CheckAccessibleMedia() {
    for (auto tag : {"ImageView", "GifView", "SvgView", "LottieView", "CanvasView"}) {
        std::string error;
        auto image = BuildLayout(Builder::View(tag).Width(32).Height(32), {}, error);
        auto window = std::make_shared<TestWindow>();
        auto host = ElementHost::Attach(window, image);
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(48, 48));
        Require(image && host && surface, "mount accessible media");
        host->Draw(*surface->getCanvas(), {48, 48, 1, 0});
        Require(window->GetAccessibleElements().empty() &&
                image->SetAttribute("accessibility-label", "Map of the coast"), "skip decorative media");
        auto node = window->GetAccessibilityNode(*image);
        Require(node && node->role_ == AccessibilityRole::IMAGE && !node->focusable_ &&
                node->name_ == "Map of the coast" && !window->PerformAccessibilityAction(
                    *image, AccessibilityAction::PRESS) && image->SetAttribute("accessibility-label", "") &&
                window->GetAccessibleElements().empty(), "expose only named images without an action");
    }
}

/** Check range semantics on every backend, including a nonactivating tool window. */
void CheckAccessibleRanges() {
    auto window = std::make_shared<TestWindow>(WindowOptions{.focusable_ = false});
    auto root = std::make_shared<ElementGroup>();
    auto slider = std::make_shared<Slider>();
    auto progress = std::make_shared<ProgressBar>();
    Require(slider->SetSize({160, 28}) && progress->SetSize({160, 28}) &&
            root->AddChild(slider) && root->AddChild(progress), "mount range fixtures");
    auto host = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(180, 84));
    Require(host && surface, "attach accessible range fixtures");
    host->Draw(*surface->getCanvas(), {180, 84, 1, 0});
    auto bar = std::make_shared<ScrollBar>();
    bar->SetMetrics(500, 100, 100);
    Require(bar->SetSize({16, 24}) && root->AddChild(bar), "mount standalone scrollbar");
    host->Draw(*surface->getCanvas(), {180, 84, 1, 0});
    Require(!window->GetAccessibilityNode(*bar) && bar->SetAttribute("accessibility-label", "Position"),
            "omit implicit scrollbars");
    const auto position = window->GetAccessibilityNode(*bar);
    int changes = 0;
    bar->SetOnScroll([&](double offset) { if (offset == 300) ++changes; });
    Require(position && position->role_ == AccessibilityRole::SCROLL_BAR &&
            std::get<double>(position->value_) == .25 &&
            window->SetAccessibilityRangeValue(*bar, .75) &&
            window->SetAccessibilityRangeValue(*bar, .75) && changes == 1,
            "scroll fraction accounts for viewport and emits once");
    bar->SetMetrics(100, 100, 0);
    Require(!window->GetAccessibilityNode(*bar) && !window->SetAccessibilityRangeValue(*bar, .5),
            "exclude scrollbar without overflow");
    const auto node = window->GetAccessibilityNode(*slider);
    Require(node && node->enabled_ && !node->focusable_ && node->role_ == AccessibilityRole::SLIDER &&
            !window->PerformAccessibilityAction(*slider, AccessibilityAction::FOCUS, {}) &&
            !window->SetAccessibilityRangeValue(*progress, .5) &&
            !window->SetAccessibilityRangeValue(*slider, std::numeric_limits<double>::quiet_NaN()) &&
            !window->SetAccessibilityRangeValue(*slider, -.01) &&
            window->SetAccessibilityRangeValue(*slider, .5) && slider->GetValue() == .5f,
            "range writes preserve focus and reject read-only or invalid changes");
    slider->SetEnabled(false);
    Require(!window->SetAccessibilityRangeValue(*slider, .75), "reject disabled sliders");
    slider->SetEnabled(true);
    Require(root->RemoveChild(*slider) && !window->SetAccessibilityRangeValue(*slider, .75) &&
            slider->GetValue() == .5f, "ignore stale range targets after detachment");
}

/**
 * @brief Verify the compact slider's focus, pointer capture and keyboard endpoints.
 */
void CheckCompactSlider() {
    const auto root   = std::make_shared<ElementGroup>();
    const auto slider = std::make_shared<Slider>();
    slider->SetSize(SkSize::Make(200, 26));
    slider->SetValue(.5f);
    Require(root->AddChild(slider), "attach a compact slider");
    auto       window = std::make_shared<TestWindow>();
    const auto host   = ElementHost::Attach(window, root);
    root->Layout(SkSize::Make(260, 80));
    Require(host && slider->RequestFocus(), "give the slider keyboard focus");
    std::vector<float> events;
    slider->SetOnValueChanged([&](float value) { events.push_back(value); });
    window->SendPointer({PointerEvent::Type::MOVE, 103, 13});
    Require(window->GetCursor().shape_ == CursorKind::GRAB, "show an open hand over the slider");
    window->SendPointer({PointerEvent::Type::DOWN, 103, 13});
    Require(window->GetCursor().shape_ == CursorKind::GRABBING, "close the hand on press");
    Require(events.empty() && slider->GetValue() == .5f, "grab the thumb without a jump");
    window->SendPointer({PointerEvent::Type::MOVE, 230, 13});
    Require(window->GetCursor().shape_ == CursorKind::GRABBING, "keep the drag cursor off the slider");
    window->SendPointer({PointerEvent::Type::UP, 230, 13});
    Require(window->GetCursor().shape_ == CursorKind::ARROW, "restore the cursor at release");
    Require(
        events == std::vector<float>{1}, "clamp a captured drag past the track to its endpoint");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::HOME)) && slider->GetValue() == 0 &&
            host->OnTextInput(MakeTextCommand(TextCommand::RIGHT)) && slider->GetValue() == .01f,
        "change the slider from the keyboard without a pointer");
    window->SendPointer({PointerEvent::Type::DOWN, 150, 13});
    Require(slider->GetValue() > .5f && host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)),
            "cancel a track jump with Escape");
    window->SendPointer({PointerEvent::Type::UP, 180, 13});
    Require(slider->GetValue() == .01f && events.back() == .01f,
            "restore the pre-drag value without committing again on release");
}

/**
 * @brief Check the visible thumb silhouette at both stops, including fractional desktop scales.
 */
void CheckSwitchThumb() {
    Switch control;
    Require(control.SetAttribute("button-color", "#143060") &&
                control.SetAttribute("off-track-color", "#343434"),
            "contrast the switch thumb against both rails");
    control.Layout(SkSize::Make(64, 32));
    for (float scale : {1.f, 1.25f, 1.5f, 1.75f, 2.f, 3.f}) {
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(int(64 * scale), int(32 * scale)));
        Require(surface != nullptr, "allocate switch silhouette raster");
        auto& canvas = *surface->getCanvas();
        canvas.scale(scale, scale);
        for (const auto* raised : {"true", "false"}) {
            Require(control.SetAttribute("raised", raised), "configure switch finish");
            for (bool checked : {false, true}) {
                control.SetChecked(checked);
                for (auto state : {ElementState::NORMAL, ElementState::HOVER, ElementState::PRESSED,
                                   ElementState::FOCUS, ElementState::DISABLED}) {
                    control.SetStatePreview(state);
                    canvas.clear(SK_ColorBLACK);
                    control.Paint(canvas);
                    SkPixmap pixels;
                    Require(surface->peekPixels(&pixels), "read switch silhouette");
                    SkIRect thumb = SkIRect::MakeEmpty();
                    for (int y = 0; y < pixels.height(); ++y) {
                        for (int x = 0; x < pixels.width(); ++x) {
                            if (SkColorGetR(pixels.getColor(x, y)) >= 150) {
                                thumb.join(SkIRect::MakeXYWH(x, y, 1, 1));
                            }
                        }
                    }
                    Require(!thumb.isEmpty() && std::abs(thumb.width() - thumb.height()) <= 1,
                            "keep the switch thumb round to within one physical pixel");
                    Require(std::abs((thumb.left() + thumb.right()) * .5f - (checked ? 27 : 13) * scale) <= 1,
                            "keep the thumb centred in the track cap while pressed");
                }
            }
        }
    }
}

/**
 * @brief Verify meaningful switch state is immediate even when motion is enabled.
 */
void CheckSwitchMotion() {
    auto control = std::make_shared<Switch>();
    auto window  = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    auto host    = ElementHost::Attach(window, control);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(64, 32));
    Require(
        host && surface && control->SetAttribute("button-color", "#008040") &&
            control->SetAttribute("indicator-border-color", "#343434"),
        "create an active switch with contrasting stops");
    auto& canvas = *surface->getCanvas();
    host->Draw(canvas, {64, 32, 1, 0});
    std::vector<bool> changes;
    control->SetOnCheckedChanged([&](bool checked) { changes.push_back(checked); });
    const auto activate = [&] { return host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)); };
    const auto thumbAt  = [&](int x) {
        canvas.clear(SK_ColorTRANSPARENT);
        control->Paint(canvas);
        SkPixmap pixels;
        return surface->peekPixels(&pixels) && pixels.getColor(x, 16) == SK_ColorWHITE;
    };

    Require(control->RequestFocus() && thumbAt(13), "show the deselected start position");
    Require(
        activate() && control->IsChecked() && changes == std::vector<bool>{true} && thumbAt(13) &&
            !thumbAt(27),
        "commit activation without jumping the thumb to its destination");
    Require(
        activate() && !control->IsChecked() && thumbAt(13) &&
            changes == std::vector<bool>{true, false},
        "accept a second reversal immediately from the visible position");
    window->SetTestReducedMotion(true);
    Require(
        activate() && control->IsChecked() && thumbAt(27) && !thumbAt(13),
        "snap on the same keyboard action when the system reduces motion");
    window->SetTestReducedMotion(false);
    Require(
        control->SetAttribute("toggle-animation", "false") &&
            !control->SetAttribute("toggle-animation", "invalid") && activate() && thumbAt(13),
        "support a static switch override without changing semantic events");
}

/**
 * @brief Verify dropdown placement, keyboard preview and click-through prevention.
 */
void CheckComboBox() {
    std::string              error;
    std::vector<std::string> updates;
    LayoutOptions            options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        Require(action == "choose", "deliver the configured selection event");
        updates.push_back(std::get<std::string>(event.GetValue()));
    };
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(
        <Flex>
          <Button id="behind" position="absolute" left="14" top="64" width="104" height="40" />
          <ComboBox id="combo" position="absolute" left="14" top="200" width="104" height="32"
              popup-row-height="32" selected-index="1" items="First|Second|Third|Fourth"
              on-selection-changed="choose" />
          <Button id="other" position="absolute" left="200" top="64" width="92" height="40" />
        </Flex>)",
        options,
        error));
    Require(static_cast<bool>(root), error);
    auto combo  = std::dynamic_pointer_cast<ComboBox>(root->FindViewById("combo"));
    auto behind = std::dynamic_pointer_cast<Button>(root->FindViewById("behind"));
    auto other  = std::dynamic_pointer_cast<Button>(root->FindViewById("other"));
    Require(
        combo && behind && other && combo->GetSelectedIndex() == 1 && updates.empty(),
        "initialize a declarative dropdown without emitting a change");
    Require(
        !combo->SetOptionsGap(-1) && !combo->SetAttribute("popup-gap", "65") &&
            combo->SetAttribute("popup-gap", "3"),
        "configure a bounded logical gap without changing selection");
    int                     behindClicks  = 0;
    int                     outsideClicks = 0;
    int                     outsideUps    = 0;
    std::vector<EventPhase> selectionRoute;
    const auto recordSelection = [&](ViewEvent& event) {
        const Element* receiver = event.GetPhase() == EventPhase::TARGET
                                      ? static_cast<Element*>(combo.get())
                                      : root.get();
        Require(&event.GetTarget() == combo.get() && &event.GetCurrentTarget() == receiver,
                "retain the dropdown as the semantic event target through each phase");
        selectionRoute.push_back(event.GetPhase());
    };
    root->AddEventListener("selection-changed", EventPhase::CAPTURE, recordSelection);
    combo->AddEventListener("selection-changed", EventPhase::TARGET, recordSelection);
    root->AddEventListener("selection-changed", EventPhase::BUBBLE, recordSelection);
    behind->SetOnClick([&] { ++behindClicks; });
    other->SetOnClick([&] { ++outsideClicks; });
    other->AddEventListener("pointer-up", EventPhase::TARGET, [&](ViewEvent&) { ++outsideUps; });
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 400));
    Require(host && surface, "attach a raster-backed dropdown fixture");
    const auto draw = [&](int height = 240) {
        host->Draw(*surface->getCanvas(), {320, height, 1, 0});
    };
    const auto click = [&](float x, float y) {
        window->SendPointer({PointerEvent::Type::DOWN, x, y});
        window->SendPointer({PointerEvent::Type::UP, x, y});
    };
    const auto key = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };

    draw();
    Require(combo->SetAttribute("accessibility-label", "Renderer"), "name the selection control");
    const auto choice = window->GetAccessibilityNode(*combo);
    Require(choice && choice->role_ == AccessibilityRole::COMBO_BOX && choice->name_ == "Renderer" &&
            std::get<std::string>(choice->value_) == "Second" && !choice->expanded_ &&
            !window->PerformAccessibilityAction(*combo, AccessibilityAction::SET_TEXT, u"First") &&
            window->PerformAccessibilityAction(*combo, AccessibilityAction::EXPAND) &&
            window->PerformAccessibilityAction(*combo, AccessibilityAction::EXPAND),
            "expose an independent name and read-only value, opening once");
    draw();
    auto expanded = window->GetAccessibilityNode(*combo);
    Require(expanded && expanded->expanded_ && key(TextCommand::DOWN) &&
            window->PerformAccessibilityAction(*combo, AccessibilityAction::COLLAPSE) &&
            window->PerformAccessibilityAction(*combo, AccessibilityAction::COLLAPSE) &&
            !combo->IsOpen() && combo->GetSelectedIndex() == 1 && updates.empty(),
            "collapse without committing the highlighted option");
    draw();
    click(30, 216);
    Require(combo->IsOpen(), "open the dropdown with a complete pointer press");
    draw();
    click(30, 86);
    Require(
        !combo->IsOpen() && combo->GetSelectedIndex() == 0 && behindClicks == 0 &&
            updates == std::vector<std::string>{"0"},
        "flip near the bottom edge and route local pointer coordinates above the main tree");
    Require(
        selectionRoute ==
            std::vector{EventPhase::CAPTURE, EventPhase::TARGET, EventPhase::BUBBLE},
        "route the committed option through the dropdown's actual ancestry");

    Require(combo->OpenOptions(), "open a second popup over the same anchor");
    draw(400);
    const auto row = std::dynamic_pointer_cast<Label>(host->PickElement({25, 275}));
    Require(row && combo->SetFontSize(11) && row->GetFontSize() == 11 &&
                !combo->SetFontSize(std::numeric_limits<float>::infinity()) && combo->IsOpen(),
            "match visible option typography to the trigger after a live edit");
    const auto* gapTarget = host->PickElement({25, 233}).get();
    Require(!gapTarget || gapTarget == root.get(), "keep the visible clearance outside hit bounds");
    click(25, 275);
    Require(
        !combo->IsOpen() && combo->GetSelectedIndex() == 1,
        "reposition below the anchor after enlarging the viewport");

    Require(combo->RequestFocus() && key(TextCommand::DOWN), "open using the arrow keys");
    draw();
    Require(
        key(TextCommand::DOWN) && combo->GetSelectedIndex() == 1,
        "moving the highlight preserves the committed choice");
    Require(combo->SetItems({"First", "Second", "Third", "Fourth"}) && combo->IsOpen() &&
            combo->GetSelectedIndex() == 1, "rebinding an identical list keeps the popup open");
    Require(
        key(TextCommand::ESCAPE) && !combo->IsOpen() && combo->GetSelectedIndex() == 1,
        "Escape dismisses the keyboard preview");
    Require(
        key(TextCommand::DOWN) && key(TextCommand::END) && key(TextCommand::ENTER) &&
            combo->GetSelectedIndex() == 3 && updates.back() == "3",
        "End followed by Enter commits the final option");
    Require(combo->OpenOptions(), "reopen before the outside-click check");
    draw();
    click(220, 80);
    Require(
        !combo->IsOpen() && outsideClicks == 0 && outsideUps == 0,
        "consume both halves of a dismissing outside press");
    click(220, 80);
    Require(outsideClicks == 1 && outsideUps == 1, "the next press reaches the main tree");

    Require(
        combo->OpenOptions() && key(TextCommand::HOME) && key(TextCommand::DOWN) &&
            combo->SetOptionsSize(SkSize::Make(150, 80)) && combo->SetOptionRowHeight(20) &&
            !combo->SetAttribute("popup-row-height", "0") &&
            !combo->SetAttribute("popup-width", "-1") && combo->IsOpen(),
        "resize the open dropdown without losing its keyboard highlight");
    draw(400);
    Require(
        key(TextCommand::ENTER) && combo->GetSelectedIndex() == 1 && !combo->IsOpen(),
        "commit the highlighted option after live resizing");
    Require(
        combo->OpenOptions() && combo->SetAttribute("popup-max-height", "100"),
        "apply a live maximum height from the shared attribute path");
    draw(400);
    click(136, 265);
    Require(
        !combo->IsOpen() && combo->GetSelectedIndex() == 1,
        "hit an option beyond the original anchor width in the resized popup");
    Require(
        combo->SetAttribute("popup-width", "0") && combo->SetOptionRowHeight(32),
        "restore the anchor-relative width and normal row height");

    std::vector<std::string> items(50000, "Option");
    items.back() = "Last option";
    Require(combo->SetItems(std::move(items)) && combo->OpenOptions(), "open a 50000-option model");
    draw(400);
    const auto option = host->PickElement({25, 255});
    const auto* optionsList = option ? dynamic_cast<ListView*>(option->GetParent()) : nullptr;
    Require(optionsList && std::ranges::none_of(optionsList->GetChildren(), [](const auto& child) {
                return dynamic_cast<ScrollBar*>(child.get()) && child->IsVisible();
            }), "keep long option lists scrollable without a visible scrollbar");
    draw();
    Require(
        key(TextCommand::END) && key(TextCommand::ENTER) && combo->GetSelectedIndex() == 49999 &&
            combo->GetText() == "Last option",
        "navigate a large virtual option model to its end");
    Require(window->PerformAccessibilityAction(*combo, AccessibilityAction::PRESS), "open for assistive input");
    draw(400);
    std::shared_ptr<Element> accessibleList;
    for (auto& element : window->GetAccessibleElements()) {
        if (std::dynamic_pointer_cast<ListView>(element)) accessibleList = element;
    }
    const auto model = accessibleList ? window->GetAccessibilityNode(*accessibleList) : std::nullopt;
    Require(model && model->list_ && model->list_->count_ == 50000, "expose the entire virtual option model");
    const AccessibilityRowId far{model->list_->generation_, 0};
    auto logical = window->GetAccessibilityRow(*accessibleList, far);
    const auto changes = updates.size();
    Require(logical && logical->name_ == "Option" && logical->row_pressable_ &&
            window->PerformAccessibilityRowAction(*accessibleList, far, AccessibilityAction::PRESS) &&
            !combo->IsOpen() && combo->GetSelectedIndex() == 0 && updates.size() == changes + 1 &&
            !window->PerformAccessibilityRowAction(*accessibleList, far, AccessibilityAction::PRESS),
            "activate an offscreen choice once and retire stale row handles");
    Require(combo->OpenOptions(), "open before disabling the trigger");
    combo->SetEnabled(false);
    Require(!combo->IsOpen() && !combo->OpenOptions() &&
            !window->PerformAccessibilityAction(*combo, AccessibilityAction::EXPAND),
            "disable and dismiss an active dropdown");
    combo->SetEnabled(true);
    Require(combo->OpenOptions(), "open before hiding the anchor");
    combo->SetVisible(false);
    draw();
    Require(!combo->IsOpen(), "detach the popup when its anchor becomes hidden");
    Require(
        !BuildLayoutXml("<ComboBox items='A|B' selected-index='2'/>", {}, error),
        "reject an out-of-range declarative selection");
    combo->SetVisible(true);
    draw();
    Require(
        combo->OpenOptions() && combo->SetAttribute("popup-animation", "false") &&
            !combo->IsOpen() && !combo->SetAttribute("popup-animation", "invalid") &&
            combo->OpenOptions(),
        "allow static dropdowns through XML while preserving the selection");
    combo->CloseOptions();

    constexpr float kScale = 1.25f;
    const auto proof = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(400, 500));
    Require(proof && combo->SetAttribute("popup-check-color", "#FF00FF") &&
                combo->SetItems({"Automatic renderer for this machine", "CPU", "GPU"}) &&
                combo->SetSelectedIndex(0) && combo->SetAttribute("popup-max-height", "120"),
            "set up a long caption and traceable selection marks at fractional DPI");
    auto& canvas = *proof->getCanvas();
    canvas.scale(kScale, kScale);
    const auto paint = [&] {
        canvas.clear(SK_ColorBLACK);
        host->Draw(canvas, {400, 500, kScale, 0});
        SkPixmap pixels;
        Require(proof->peekPixels(&pixels), "inspect the software-rendered dropdown");
        return pixels;
    };
    const auto triggerPixels = [&](int left, int right) {
        const auto           pixels = paint();
        std::vector<SkColor> region;
        for (int y = 255; y < 285; ++y) {
            for (int x = left; x < right; ++x) {
                region.push_back(pixels.getColor(x, y));
            }
        }
        return region;
    };
    const auto ellipsized = triggerPixels(55, 118);
    Require(combo->SetAttribute("text-overflow", "clip") && triggerPixels(55, 118) != ellipsized &&
                !combo->SetAttribute("text-overflow", "invalid") &&
                combo->SetAttribute("text-overflow", "ellipsis") &&
                triggerPixels(55, 118) == ellipsized &&
                combo->GetText() == "Automatic renderer for this machine",
            "shape an overflow marker without changing the original option text");

    const auto hasCheck = [](const SkPixmap& pixels, int row) {
        const int centerY = 319 + 40 * row;
        for (int y = centerY - 6; y <= centerY + 6; ++y) {
            for (int x = 28; x <= 42; ++x) {
                const auto color = pixels.getColor(x, y);
                if (SkColorGetR(color) > 190 && SkColorGetB(color) > 190 && SkColorGetG(color) < 90) {
                    return true;
                }
            }
        }
        return false;
    };
    Require(combo->SetAttribute("popup-hover-color", "#C0DCFF") &&
                combo->OpenOptions() && hasCheck(paint(), 0), "paint the initial selection check");
    window->SendPointer({PointerEvent::Type::MOVE, 68, 287});
    const auto hovered = paint();
    Require(hovered.getColor(90, 359) == 0xFFC0DCFF &&
                hovered.getColor(90, 339) == SK_ColorWHITE && combo->GetSelectedIndex() == 0,
            "separate hovered and selected options with a clear gutter at fractional DPI");
    window->SendPointer({PointerEvent::Type::MOVE, 8, 8});
    Require(key(TextCommand::DOWN) && combo->SetSelectedIndex(1),
            "commit the row already highlighted from the keyboard");
    Require(!hasCheck(paint(), 0) && hasCheck(paint(), 1),
            "transfer the visible check even when the keyboard highlight did not move");
    Require(key(TextCommand::UP) && combo->SetSelectedIndex(2),
            "select a row distinct from the old highlight and selection");
    Require(!hasCheck(paint(), 1) && hasCheck(paint(), 2),
            "retire the old check independently of the old highlight");
    Require(combo->SetSelectedIndex({}) && combo->IsOpen() && !hasCheck(paint(), 2),
            "clear a visible selection without closing the menu");
    combo->CloseOptions();

    Require(root->SetAttribute("tile-cache", "true"), "retain the rendered dropdown in a tile");
    const auto closedIndicator = triggerPixels(123, 142);
    Require(combo->OpenOptions() && triggerPixels(123, 142) != closedIndicator,
            "turn the disclosure indicator up in the retained tile");
    Require(key(TextCommand::ESCAPE) && !combo->IsOpen() &&
                triggerPixels(123, 142) == closedIndicator,
            "restore the disclosure indicator after the host dismisses the popup");
}

/**
 * @brief Verify popup opacity is scheduled independently of the stationary panel and its bounds.
 */
void CheckPopupMotion() {
    const auto check = [](bool displayClock, bool reducedMotion, float initial, float resting = 1) {
        auto window =
            std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, displayClock);
        window->SetTestReducedMotion(reducedMotion);
        auto root       = std::make_shared<ElementGroup>();
        auto anchor     = std::make_shared<Button>("Options");
        auto panel      = std::make_shared<ElementGroup>();
        auto option     = std::make_shared<Button>("Run");
        int  selections = 0;
        option->SetOnClick([&] { ++selections; });
        Require(
            anchor->SetSize("100", "28") && option->SetSize("100", "28") && option->SetOpacity(resting) &&
                root->AddChild(anchor) && panel->AddChild(option),
            "build the popup motion fixture");
        auto host    = ElementHost::Attach(window, root);
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(200, 120));
        Require(host && surface, "attach the popup motion fixture");
        host->Draw(*surface->getCanvas(), {200, 120, 1, 0});
        Require(Popup::Open(*anchor, panel, {100, 28}), "open the stationary popup panel");
        Popup::AnimateContent(*option);
        Require(
            option->GetOpacity() == initial && panel->GetOpacity() == 1,
            "animate only foreground content on an available display clock");
        host->Draw(*surface->getCanvas(), {200, 120, 1, 0});
        window->SendPointer({PointerEvent::Type::DOWN, 40, 40});
        window->SendPointer({PointerEvent::Type::UP, 40, 40});
        Require(selections == 1, "receive input without waiting for the animation to end");
        Popup::Close(*anchor);
        Require(!Popup::IsOpen(*anchor), "retire an animated surface immediately");
    };
    check(true, false, .82f);
    check(true, false, .82f * .64f, .64f);
    check(false, false, 1);
    check(true, true, 1);
}

/**
 * @brief Verify scrollbar emphasis and pointer capture at integer and fractional pixel scales.
 */
void CheckScrollbarPaintStates() {
    for (const float scale : {1.f, 1.5f, 2.f}) {
        auto bar  = std::make_shared<ScrollBar>();
        auto root = std::make_shared<ElementGroup>();
        Require(
            bar->SetSize("16", "120") && bar->SetAttribute("track-color", "transparent") &&
                bar->SetAttribute("thumb-color", "#FF0000") &&
                bar->SetAttribute("thumb-hover-color", "#00FF00") &&
                bar->SetAttribute("thumb-drag-color", "#0000FF") &&
                !bar->SetAttribute("thumb-drag-color", "invalid") && root->AddChild(bar),
            "configure an overlay scrollbar with three visual states");
        bar->SetMetrics(200, 50, 0);
        auto       window  = std::make_shared<TestWindow>();
        auto       host    = ElementHost::Attach(window, root);
        const auto width   = static_cast<int>(48 * scale);
        const auto height  = static_cast<int>(120 * scale);
        auto       surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
        Require(host && surface, "attach the scaled scrollbar fixture");
        const auto draw = [&] {
            auto&               canvas = *surface->getCanvas();
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.clear(SK_ColorWHITE);
            canvas.scale(scale, scale);
            host->Draw(canvas, {width, height, scale, 0});
        };
        const auto read = [&](int x, int y) {
            SkPixmap pixels;
            Require(surface->peekPixels(&pixels), "inspect the raster scrollbar fixture");
            return pixels.getColor(static_cast<int>(x * scale), static_cast<int>(y * scale));
        };

        draw();
        Require(
            read(8, 12) == SK_ColorRED && read(2, 12) == SK_ColorWHITE,
            "paint the idle thumb inside its full interaction width");
        window->SendPointer({PointerEvent::Type::MOVE, 8, 12});
        draw();
        Require(
            read(8, 12) == SK_ColorGREEN && read(2, 12) == SK_ColorWHITE,
            "tint the hovered thumb at the same visible width");
        window->SendPointer({PointerEvent::Type::DOWN, 8, 12});
        draw();
        Require(
            read(8, 12) == SK_ColorBLUE && read(2, 12) == SK_ColorWHITE,
            "tint the captured thumb without changing its width or offset");
        window->SendPointer({PointerEvent::Type::MOVE, 40, 72});
        draw();
        Require(read(8, 72) == SK_ColorBLUE, "retain the drag state outside the track");
        window->SendPointer({PointerEvent::Type::UP, 40, 72});
        draw();
        Require(read(8, 72) == SK_ColorRED, "return to the resting state when capture ends");
    }
}

/**
 * @brief Exercise ISO date validation, reusable rendering and anchored keyboard selection.
 */
void CheckCalendars() {
    using namespace std::chrono;
    const auto  leap  = year(2024) / 2 / 29;
    const auto  march = year(2024) / 3 / 1;
    std::string error;
    Require(
        !BuildLayoutXml("<CalendarView date='1900-02-29'/>", {}, error) &&
            !BuildLayoutXml("<DatePicker date='2024-2-03'/>", {}, error) &&
            !BuildLayoutXml(
                "<DatePicker minimum-date='2024-03-01' maximum-date='2024-02-29'/>", {}, error),
        "reject invalid civil dates and inverted ranges");
    auto strings = StringCatalog::Parse(
        R"(
      <Strings>
        <Locale id="zh-CN">
          <String id="calendar.date-label" value="{year}年{month}月{day}日" />
          <String id="calendar.month-title" value="{year}年{month}月" />
          <String id="calendar.weekday.mon" value="一" />
        </Locale>
      </Strings>)",
        error);
    Require(strings.has_value(), error);
    auto& language = LocalizationManager::GetInstance();
    language.Configure(std::move(*strings), "zh-CN");
    std::vector<std::string> updates;
    Theme                    theme;
    theme.SetResource("color/selection", "#087E67");
    theme.SetStyle(
        "MonthTest",
        {
            {"accent-color", "@color/selection"}
    });
    LayoutOptions options;
    options.theme_    = &theme;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        Require(action == "picker", "route the date event to the configured XML action");
        updates.push_back(std::get<std::string>(event.GetValue()));
    };
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(
      <Flex>
        <CalendarView id="month" style="MonthTest" date="2024-02-29" minimum-date="2024-02-01"
                      maximum-date="2024-03-10" />
        <DatePicker id="date" position="absolute" left="14" top="330" height="36"
                    date="2024-02-29" minimum-date="2024-02-23" maximum-date="2024-03-10"
                    disabled-dates="2024-03-02|2024-03-04"
                    first-weekday="1" calendar-font-size="14" on-date-changed="picker"/>
        <Button id="next" position="absolute" left="175" top="330" width="95" height="36"/>
      </Flex>)",
        options,
        error));
    Require(static_cast<bool>(root), error);
    const auto calendar = std::dynamic_pointer_cast<CalendarView>(root->FindViewById("month"));
    const auto picker   = std::dynamic_pointer_cast<DatePicker>(root->FindViewById("date"));
    const auto next     = std::dynamic_pointer_cast<Button>(root->FindViewById("next"));
    Require(
        calendar && picker && next && calendar->GetDate() == leap && picker->GetDate() == leap &&
            picker->GetText() == "2024年2月29日" && calendar->GetChildren().empty() &&
            updates.empty(),
        "initialize XML dates and localized captions before creating the month grid");
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(360, 380));
    Require(host && surface, "attach the calendar fixtures to a host");
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {360, 380, 1, 0}); };
    const auto key  = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };
    const auto click = [&](SkPoint point) {
        window->SendPointer({PointerEvent::Type::DOWN, point.x(), point.y()});
        window->SendPointer({PointerEvent::Type::UP, point.x(), point.y()});
    };
    draw();
    const auto rows = calendar->GetChildren();
    Require(rows.size() == 8, "materialize all six weeks plus the two heading rows");
    const auto header   = std::dynamic_pointer_cast<ElementGroup>(rows[0]);
    const auto weekdays = std::dynamic_pointer_cast<ElementGroup>(rows[1]);
    const auto title    = std::dynamic_pointer_cast<Label>(header->GetChildren()[1]);
    const auto monday   = std::dynamic_pointer_cast<Label>(weekdays->GetChildren()[0]);
    Require(
        title->GetText() == "2024年2月" && monday->GetText() == "一",
        "shape translated month and weekday captions in the grid");
    const auto nextMonth = header->GetChildren()[2]->GetBounds().makeOffset(
        header->GetBounds().left(), header->GetBounds().top());
    const auto arrowBackground = [&] {
        SkPixmap bitmap;
        draw();
        Require(surface->peekPixels(&bitmap), "read calendar header");
        return bitmap.getColor(static_cast<int>(nextMonth.centerX()) - 7,
                               static_cast<int>(nextMonth.centerY()));
    };
    const auto idleArrow = arrowBackground();
    window->SendPointer({PointerEvent::Type::MOVE, nextMonth.centerX(), nextMonth.centerY()});
    const auto hoverArrow = arrowBackground();
    window->SendPointer({PointerEvent::Type::DOWN, nextMonth.centerX(), nextMonth.centerY()});
    const auto pressedArrow = arrowBackground();
    window->SendPointer({PointerEvent::Type::CANCEL, nextMonth.centerX(), nextMonth.centerY()});
    host->OnPointerLeave();
    Require(hoverArrow != idleArrow && pressedArrow != hoverArrow && arrowBackground() == idleArrow &&
            calendar->GetDisplayedMonth() == year(2024) / 2 && calendar->GetDate() == leap,
            "calendar navigation differentiates hover and press, then clears on cancellation");
    const auto leapWeek = std::dynamic_pointer_cast<ElementGroup>(rows[6]);
    const auto leapCell = leapWeek->GetChildren()[3]->GetBounds().makeOffset(
        leapWeek->GetBounds().left(), leapWeek->GetBounds().top());
    window->SendPointer({PointerEvent::Type::MOVE, leapCell.centerX(), leapCell.centerY()});
    Require(window->GetCursor().shape_ == CursorKind::POINTER, "advertise a selectable calendar day");
    const auto weekdayRow = weekdays->GetBounds();
    window->SendPointer({PointerEvent::Type::MOVE, weekdayRow.centerX(), weekdayRow.centerY()});
    Require(window->GetCursor().shape_ == CursorKind::ARROW, "keep the arrow over weekday headers");
    SkPixmap pixels;
    Require(
        surface->peekPixels(&pixels) && pixels.getColor(
                                            static_cast<int>(leapCell.centerX()) - 9,
                                            static_cast<int>(leapCell.centerY())) == 0xff087e67,
        "paint the selected leap day using its XML theme resource");
    Require(
        !calendar->SetSize(SkSize::Make(230, -1)) && calendar->SetSize(SkSize::Make(240, 250)) &&
            picker->SetAttribute("width", "184") && picker->SetAttribute("height", "40"),
        "update both widget dimensions through the shared C++ and attribute entry points");
    draw();
    Require(
        calendar->GetBounds().width() == 240 && calendar->GetBounds().height() == 250 &&
            picker->GetBounds().width() == 184 && picker->GetBounds().height() == 40,
        "reflow the calendar and date field after runtime size edits");
    Require(
        calendar->RequestFocus() && key(TextCommand::RIGHT) && calendar->GetDate() == leap &&
            calendar->GetDisplayedMonth() == year(2024) / 3,
        "browse from February 29 into March without committing");
    Require(
        key(TextCommand::ENTER) && calendar->GetDate() == march && key(TextCommand::END) &&
            key(TextCommand::ENTER) && calendar->GetDate() == year(2024) / 3 / 10,
        "confirm keyboard selection and clamp month navigation at the maximum");
    draw();
    const auto previous = header->GetChildren()[0]->GetBounds().makeOffset(
        header->GetBounds().left(), header->GetBounds().top());
    click(SkPoint::Make(previous.centerX(), previous.centerY()));
    Require(
        calendar->GetDisplayedMonth() == year(2024) / 2 &&
            calendar->GetDate() == year(2024) / 3 / 10,
        "browse months with a pointer without changing the committed selection");

    Require(
        picker->RequestFocus() && key(TextCommand::DOWN) && picker->IsOpen(),
        "open a calendar and move focus into it using the keyboard");
    Require(
        picker->SetCalendarSize(SkSize::Make(220, 210)) &&
            picker->SetAttribute("calendar-width", "0") &&
            !picker->SetAttribute("calendar-height", "-20"),
        "resize an open date panel and allow its width to follow the trigger");
    draw();
    Require(
        key(TextCommand::RIGHT) && key(TextCommand::ESCAPE) && !picker->IsOpen() &&
            picker->GetDate() == leap && updates.empty(),
        "cancel date preview and restore the anchor with Escape");
    Require(
        key(TextCommand::DOWN) && key(TextCommand::RIGHT) && key(TextCommand::ENTER) &&
            !picker->IsOpen() && picker->GetDate() == march &&
            updates == std::vector<std::string>{"2024-03-01"} &&
            picker->GetText() == "2024年3月1日",
        "commit one ISO event from the popup while keeping the localized caption");
    Require(
        key(TextCommand::DOWN) && key(TextCommand::RIGHT) && key(TextCommand::ENTER) &&
            picker->IsOpen() && picker->GetDate() == march && updates.size() == 1 &&
            key(TextCommand::ESCAPE),
        "individually disabled days cannot commit or dismiss the picker");
    Require(
        key(TextCommand::DOWN) && key(TextCommand::TAB) && !picker->IsOpen() &&
            !key(TextCommand::DOWN),
        "dismiss on Tab and continue traversal past the date field");
    Require(picker->OpenCalendar(), "open a date chooser above the bottom anchor");
    draw();
    click(SkPoint::Make(250, 345));
    Require(
        !picker->IsOpen() && picker->GetDate() == march && updates.size() == 1,
        "dismiss on a pointer press outside the calendar without changing the date");
    Require(
        !picker->SetDate(year(2024) / 3 / 11) && !picker->SetDate(year(2024) / 3 / 2) &&
            picker->GetDate() == march &&
            picker->SetRange(year(2024) / 3 / 2, year(2024) / 3 / 10) && !picker->GetDate() &&
            updates.size() == 2 && updates.back().empty(),
        "reject invalid dates and publish a clear event after narrowing the range");
    Require(
        picker->SetDate(year(2024) / 3 / 3) &&
            picker->SetDisabledDates({year(2024) / 3 / 3, year(2024) / 3 / 3}) &&
            !picker->GetDate() &&
            updates == std::vector<std::string>{"2024-03-01", "", "2024-03-03", ""},
        "disable a selected day at runtime and notify once after clearing it");
    language.Configure({}, {});
}

/**
 * @brief Verify typed date drafts, event ordering, IME and shared calendar validation.
 */
void CheckEditableDatePicker() {
    using namespace std::chrono;
    const auto               leap  = year(2024) / 2 / 29;
    const auto               march = year(2024) / 3 / 1;
    const auto               later = year(2024) / 3 / 3;
    std::string              error;
    std::vector<std::string> changes;
    std::vector<std::string> rejected;
    int                      clearClicks = 0;
    LayoutOptions            options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        if (action == "clear") {
            ++clearClicks;
            return;
        }
        auto& output = action == "commit" ? changes : rejected;
        output.push_back(std::get<std::string>(event.GetValue()));
    };
    const auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(
      <Flex>
        <DatePicker id="date" width="180" height="34" date="2024-02-29"
                    minimum-date="2024-02-28" maximum-date="2024-03-04"
                    disabled-dates="2024-03-02" on-date-changed="commit"
                    on-date-input-invalid="reject" on-clear="clear" />
        <Button id="next" width="110" height="34" text="Next"/>
      </Flex>)",
        options,
        error));
    Require(static_cast<bool>(root), error);
    const auto picker  = std::dynamic_pointer_cast<DatePicker>(root->FindViewById("date"));
    const auto next    = root->FindViewById("next");
    const auto window  = std::make_shared<TestWindow>();
    const auto host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 360));
    Require(picker && next && host && surface, "attach a date field and a subsequent tab target");
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {320, 360, 1, 0}); };
    const auto key  = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };
    const auto replace = [&](std::u16string text) {
        return key(TextCommand::SELECT_ALL) &&
               host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = std::move(text)});
    };
    const auto state = [&] { return host->GetTextInputState(); };
    draw();
    Require(
        picker->RequestFocus() && state().enabled_ && state().text_ == u"2024-02-29",
        "delegate composite focus to its native single-line date editor");
    Require(
        replace(u"2024-03-01") && picker->GetDate() == leap && changes.empty() &&
            key(TextCommand::ENTER) && picker->GetDate() == march &&
            changes == std::vector<std::string>{"2024-03-01"},
        "commit only on Enter and publish the same ISO value as the calendar");
    Require(
        key(TextCommand::UNDO) && state().text_ == u"2024-02-29" && key(TextCommand::ENTER) &&
            picker->GetDate() == leap && key(TextCommand::REDO) && state().text_ == u"2024-03-01" &&
            key(TextCommand::ENTER) && picker->GetDate() == march,
        "preserve editor undo and redo across confirmed, canonical values");
    Require(
        replace(u"2024-03-02") && key(TextCommand::ENTER) && key(TextCommand::ENTER) &&
            rejected == std::vector<std::string>{"2024-03-02"} && state().text_ == u"2024-03-02" &&
            picker->GetDate() == march && key(TextCommand::ESCAPE) &&
            state().text_ == u"2024-03-01",
        "reject a disabled date once and let Escape restore the committed text");
    Require(
        replace(u"2024-") && key(TextCommand::TAB) && !state().enabled_ &&
            picker->GetDate() == march && rejected.back() == "2024-" && picker->RequestFocus() &&
            state().text_ == u"2024-03-01",
        "revert malformed drafts on blur without blocking focus traversal");

    Require(
        key(TextCommand::SELECT_ALL) &&
            host->OnTextInput(
                {.type_       = TextInputEvent::Type::MARK,
                 .text_       = u"2024-03-03",
                 .mark_start_ = 10,
                 .mark_end_   = 10}) &&
            state().marked_ == u"2024-03-03" && !picker->OpenCalendar() &&
            picker->GetDate() == march &&
            host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"2024-03-03"}) &&
            state().marked_.empty() && key(TextCommand::ENTER) && picker->GetDate() == later,
        "keep IME preedit intact until the IME supplies committed text");
    Require(
        window->SetClipboardText(u"2024-02-28") && key(TextCommand::SELECT_ALL) &&
            key(TextCommand::PASTE),
        "request native clipboard input through the embedded editor");
    window->DeliverClipboard();
    Require(
        state().text_ == u"2024-02-28" && picker->GetDate() == later && key(TextCommand::TAB) &&
            picker->GetDate() == year(2024) / 2 / 28,
        "confirm a clipboard draft on blur");

    Require(
        picker->RequestFocus() && key(TextCommand::SELECT_ALL) && key(TextCommand::BACKSPACE) &&
            key(TextCommand::ENTER) && !picker->GetDate() && changes.back().empty(),
        "clear the committed date through the normal editing path");
    Require(picker->SetDate(leap), "prepare a date for the clear affordance");
    const auto clickClear = [&] {
        window->SendPointer({PointerEvent::Type::DOWN, 132, 17});
        window->SendPointer({PointerEvent::Type::UP, 132, 17});
    };
    picker->SetAllowClear(false);
    draw();
    clickClear();
    Require(
        picker->GetDate() == leap && clearClicks == 0,
        "hide the clear action without altering the selected date");
    picker->SetAllowClear(true);
    draw();
    clickClear();
    Require(
        !picker->GetDate() && clearClicks == 1 && changes.back().empty() && state().enabled_,
        "clear by pointer, emit a separate clear event and keep editor focus");
    picker->SetInputReadOnly(true);
    Require(
        !state().enabled_ && !replace(u"2024-02-29") && !picker->GetDate() &&
            key(TextCommand::ENTER) && picker->IsOpen() && key(TextCommand::ESCAPE) &&
            !picker->IsOpen(),
        "retain calendar access while disabling direct text input");
    picker->SetEnabled(false);
    Require(!picker->RequestFocus() && !picker->OpenCalendar(),
            "a disabled date field rejects focus and popup requests");
}

/**
 * @brief Verify a range is visually previewed and committed only as a complete value.
 */
void CheckDateRangePicker() {
    using namespace std::chrono;
    const auto               february = year(2024) / 2;
    const auto               march    = year(2024) / 3;
    std::string              error;
    std::vector<std::string> changes;
    std::vector<std::string> rejected;
    Theme                    theme;
    theme.SetStyle(
        "Range",
        {
            {"calendar-range-color", "#EECB67"}
    });
    LayoutOptions options;
    options.theme_    = &theme;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        auto& values = action == "commitRange" ? changes : rejected;
        values.push_back(std::get<std::string>(event.GetValue()));
    };
    Require(
        !BuildLayoutXml("<DateRangePicker date-range='2024-03-01|2024-02-29'/>", options, error) &&
            !BuildLayoutXml("<DateRangePicker date-range='2024-02-29'/>", options, error) &&
            !BuildLayoutXml(
                "<DateRangePicker date-range='2024-02-29|2024-03-01' "
                "disabled-dates='2024-03-01'/>",
                options,
                error),
        "reject missing, reversed or disabled XML endpoints independent of attribute order");
    const auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(
      <Flex>
        <DateRangePicker id="range" width="248" height="36" style="Range"
            date-range="2024-02-27|2024-02-29" minimum-date="2024-02-25" maximum-date="2024-03-10"
            disabled-dates="2024-03-02" first-weekday="1" on-date-range-changed="commitRange"
            on-date-range-input-invalid="rejectRange"/>
        <Button id="other" width="88" height="36" />
      </Flex>)",
        options,
        error));
    Require(static_cast<bool>(root), error);
    const auto picker  = std::dynamic_pointer_cast<DatePicker>(root->FindViewById("range"));
    const auto window  = std::make_shared<TestWindow>();
    const auto host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(360, 400));
    const DatePicker::DateRange initial{february / 27, february / 29};
    Require(
        picker && host && surface && picker->GetDates() == initial && changes.empty(),
        "construct both endpoints through XML before enabling change notifications");
    const auto draw = [&] {
        surface->getCanvas()->clear(SK_ColorTRANSPARENT);
        host->Draw(*surface->getCanvas(), {360, 400, 1, 0});
    };
    const auto key = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };
    const auto replace = [&](std::u16string text) {
        return key(TextCommand::SELECT_ALL) &&
               host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = std::move(text)});
    };
    draw();
    Require(
        picker->RequestFocus() && key(TextCommand::DOWN) && key(TextCommand::RIGHT) &&
            key(TextCommand::ENTER) && picker->IsOpen() && picker->GetDates() == initial &&
            changes.empty() && picker->SetSize("75%", "38") &&
            picker->SetCalendarSize(SkSize::Make(250, 220)),
        "stage the first endpoint and resize both the trigger and the open popup");
    Require(
        key(TextCommand::RIGHT) && key(TextCommand::RIGHT),
        "extend the preview from February into March using the keyboard");
    draw();
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "read the rendered calendar interval");
    bool foundRangeFill = false;
    for (int y = 39; y < 258 && !foundRangeFill; ++y) {
        for (int x = 8; x < 240 && !foundRangeFill; ++x) {
            foundRangeFill = pixels.getColor(x, y) == 0xffeecb67;
        }
    }
    Require(
        picker->GetBounds().width() == 270 && foundRangeFill && picker->GetDates() == initial,
        "render the themed interior of an uncommitted interval after dynamic resize");
    Require(
        key(TextCommand::RIGHT) && key(TextCommand::ENTER) && picker->IsOpen() &&
            picker->GetDates() == initial && changes.empty(),
        "keep previewing when the user activates a disabled second endpoint");
    Require(
        key(TextCommand::RIGHT) && key(TextCommand::ENTER) && !picker->IsOpen() &&
            picker->GetDates() == DatePicker::DateRange{february / 28, march / 3} &&
            changes == std::vector<std::string>{"2024-02-28|2024-03-03"} &&
            host->GetTextInputState().enabled_,
        "commit one cross-month event, allow disabled interior days and restore editor focus");

    Require(
        picker->OpenCalendar() && key(TextCommand::RIGHT) && key(TextCommand::ENTER) &&
            key(TextCommand::ESCAPE) && !picker->IsOpen() && changes.size() == 1 &&
            host->GetTextInputState().text_ == u"2024-02-28|2024-03-03",
        "cancel the first endpoint without rewriting the text or the committed value");
    Require(
        picker->OpenCalendar() && key(TextCommand::RIGHT) && key(TextCommand::RIGHT) &&
            key(TextCommand::ENTER) && key(TextCommand::LEFT) && key(TextCommand::ENTER) &&
            !picker->IsOpen() &&
            picker->GetDates() == DatePicker::DateRange{february / 29, march / 1},
        "order endpoints chosen by browsing backwards across the month boundary");
    Require(
        replace(u"2024-02-27|2024-03-02") && key(TextCommand::ENTER) &&
            rejected == std::vector<std::string>{"2024-02-27|2024-03-02"} && changes.size() == 2 &&
            key(TextCommand::ESCAPE) && host->GetTextInputState().text_ == u"2024-02-29|2024-03-01",
        "validate typed endpoints through the same model and restore the prior draft with Escape");
    Require(
        replace(u"2024-02-27|2024-03-04") && key(TextCommand::ENTER) &&
            picker->GetDates() == DatePicker::DateRange{february / 27, march / 4} &&
            changes.back() == "2024-02-27|2024-03-04" && key(TextCommand::UNDO) &&
            key(TextCommand::ENTER) &&
            picker->GetDates() == DatePicker::DateRange{february / 29, march / 1},
        "preserve undo for committed canonical date-range input");
    Require(
        picker->SetDisabledDates({march / 1}) && !picker->GetDates() && changes.back().empty(),
        "clear the whole range when a newly disabled endpoint invalidates it");
    Require(
        picker->SetDates(DatePicker::DateRange{february / 29, february / 29}) &&
            !picker->SetDates(DatePicker::DateRange{march / 4, february / 29}),
        "allow same-day ranges and reject reversed values assigned by code");
    const auto committed = picker->GetDates();
    const auto count     = changes.size();
    const auto click     = [&](float x, float y) {
        window->SendPointer({PointerEvent::Type::DOWN, x, y});
        window->SendPointer({PointerEvent::Type::UP, x, y});
    };
    Require(picker->OpenCalendar(), "reopen a same-day range for pointer selection");
    draw();
    // The fifth week in February contains February 28 through March 3.
    click(90, 212);
    window->SendPointer({PointerEvent::Type::MOVE, 227, 212});
    draw();
    Require(
        pixels.getColor(107, 212) == 0xffeecb67 && pixels.getColor(142, 212) == 0xffeecb67 &&
            picker->IsOpen() &&
            picker->GetDates() == committed && changes.size() == count,
        "preview one continuous band across the column gaps without committing the interval");
    click(335, 360);
    Require(
        !picker->IsOpen() && picker->GetDates() == committed && changes.size() == count,
        "discard a pointer preview when the popup closes from an outside press");
}

/**
 * @brief Verify geometry, focus restoration and clipping for arbitrary popup content.
 */
void CheckAnchoredPopup() {
    const auto screen = SkRect::MakeXYWH(-200, 50, 400, 300);
    const auto below = Detail::PlaceToolPopup(
        SkRect::MakeXYWH(-170, 80, 70, 20), SkSize::Make(100, 80), screen, true);
    const auto above = Detail::PlaceToolPopup(
        SkRect::MakeXYWH(170, 296, 24, 20), SkSize::Make(140, 100), screen, false);
    Require(
        below == SkRect::MakeXYWH(-200, 100, 100, 80) &&
            above == SkRect::MakeXYWH(60, 196, 140, 100) &&
            !Detail::PlaceToolPopup(
                SkRect::MakeXYWH(500, 80, 60, 20), SkSize::Make(100, 80), screen, false),
        "fit native menus above or below their owner inside an offset desktop work area");
    std::string error;
    auto        root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(
        <Flex>
          <ScrollView id="viewport" position="absolute" left="190" top="30"
              width="120" height="65" scrollbar="false">
            <View height="20" flex-shrink="0" />
            <Button id="anchor" height="32" flex-shrink="0" />
            <View height="160" flex-shrink="0" />
          </ScrollView>
        </Flex>)",
        {},
        error));
    Require(static_cast<bool>(root), error);
    auto viewport = std::dynamic_pointer_cast<ScrollView>(root->FindViewById("viewport"));
    auto anchor = std::dynamic_pointer_cast<Button>(root->FindViewById("anchor"));
    auto entry = std::make_shared<Button>();
    auto window   = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    auto host = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(viewport && anchor && host && surface, "attach a clipped popup anchor");
    Require(entry->SetAttribute("button-color", "#00FF00"), "style the popup content");
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {320, 240, 1, 0}); };
    int anchorClicks = 0;
    int entryClicks = 0;
    bool localPointer = false;
    anchor->SetOnClick([&] { ++anchorClicks; });
    entry->SetOnClick([&] { ++entryClicks; });
    entry->AddEventListener("pointer-down", EventPhase::TARGET, [&](ViewEvent& event) {
        const auto& pointer = std::get<PointerEvent>(event.GetValue());
        localPointer = pointer.x_ == 15 && pointer.y_ == 20;
    });

    draw();
    Require(anchor->RequestFocus() && Popup::Open(*anchor, entry, SkSize::Make(160, 65)),
            "attach a purpose-built popup to a focused anchor");
    draw();
    // This lies outside the scroll viewport in both axes, but inside the clamped popup.
    SkPixmap pixels;
    Require(
        surface->peekPixels(&pixels) && pixels.getColor(175, 102) == SK_ColorGREEN &&
            window->PickElement({175, 102}) == entry && window->PickElement({200, 53}) == anchor,
        "composite the popup above the anchor's ancestor clips");
    window->SendPointer({PointerEvent::Type::DOWN, 175, 102});
    window->SendPointer({PointerEvent::Type::UP, 175, 102});
    Require(
        localPointer && entryClicks == 1 && Popup::IsOpen(*anchor),
        "apply window-edge clamping to both pointer routing and popup-local coordinates");
    Require(
        !Popup::Resize(*entry, SkSize::Make(80, 44)) &&
            !Popup::Resize(*anchor, SkSize::Make(80, 0)) && entry->SetAttribute("width", "100%") &&
            entry->SetAttribute("height", "100%") && Popup::Resize(*anchor, SkSize::Make(80, 44)),
        "resize the attached popup only from its owner");
    draw();
    Require(
        entry->GetBounds().width() == 80 && entry->GetBounds().height() == 44,
        "apply the new popup layout while keeping the same focused view");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)) && !Popup::IsOpen(*anchor) &&
            host->OnTextInput(MakeTextCommand(TextCommand::ENTER)) && anchorClicks == 1,
        "restore keyboard focus to the anchor after dismissing a focused popup view");

    int chosen = 0;
    const auto openMenu = [&] {
        return MenuWindow::Open(*anchor, {
            {.text_ = "Unavailable", .enabled_ = false},
            {.text_ = "First", .on_select_ = [&] { chosen = 1; }}, {},
            {.text_ = "Last", .on_select_ = [&] { chosen = 2; }},
            {.text_ = "Locked", .enabled_ = false}});
    };
    const auto key = [&](TextCommand command) { return host->OnTextInput(MakeTextCommand(command)); };
    Require(openMenu(), "open a menu with inherited appearance");
    draw();
    Require(key(TextCommand::DOWN) && key(TextCommand::DOWN) && key(TextCommand::ENTER) &&
            chosen == 2 && anchorClicks == 1 && !Popup::IsOpen(*anchor),
            "skip disabled rows and separators without triggering the owner button");
    Require(openMenu() && key(TextCommand::END) && key(TextCommand::DOWN) &&
            key(TextCommand::ACTIVATE) && chosen == 1 && host->GetFocusedElement() == anchor,
            "wrap from the last available menu command and preserve focus");
    Require(openMenu() && key(TextCommand::HOME) && key(TextCommand::UP) &&
            key(TextCommand::ESCAPE) && !Popup::IsOpen(*anchor) && chosen == 1,
            "Escape dismisses a keyboard menu without committing");
    Require(!MenuWindow::Open(*anchor, {{.text_ = "Bad gap"}}, {}, {.gap_ = -1}),
            "reject invalid menu geometry at the public boundary");

    Require(Popup::Open(*anchor, entry, SkSize::Make(160, 65)), "reuse the detached popup root");
    viewport->ScrollTo(55);
    draw();
    Require(!Popup::IsOpen(*anchor) && window->PickElement({200, 53}) != anchor,
            "apply ancestor scroll offsets when picking and dismiss an out-of-view popup");
    viewport->ScrollTo(0);
    draw();
    Require(Popup::Open(*anchor, entry, SkSize::Make(160, 65)), "reopen before native focus loss");
    window->SendKeyboardFocus(false);
    draw();
    Require(!Popup::IsOpen(*anchor), "dismiss after losing native keyboard focus");

    const auto flingAt = [&](float x, float y, std::uint32_t time) {
        auto event = PointerEvent{
            .type_           = PointerEvent::Type::SCROLL,
            .x_              = x,
            .y_              = y,
            .scroll_y_       = 2,
            .scroll_source_  = PointerEvent::ScrollSource::FINGER,
            .scroll_time_ms_ = time,
            .scroll_begin_   = true};
        window->SendPointer(event);
        event.scroll_time_ms_ += 16;
        event.scroll_begin_ = false;
        window->SendPointer(event);
        event.scroll_time_ms_ += 4;
        event.scroll_y_      = 0;
        event.scroll_source_ = PointerEvent::ScrollSource::FINGER_END;
        window->SendPointer(event);
    };
    const auto list = std::make_shared<ListView>();
    Require(
        list->SetItems(
            100, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {}),
        "prepare a scrollable menu");
    flingAt(200, 53, 1000);
    Require(
        viewport->GetScrollOffset() == 4 && Popup::Open(*anchor, list, SkSize::Make(160, 65)),
        "open a popup over a scroll viewport with pending motion");
    draw();
    Require(viewport->GetScrollOffset() == 4, "stop the background scroll when the popup opens");
    flingAt(200, 110, 1100);
    Require(list->IsScrollAnimating(), "start scrolling the popup content");
    Popup::Close(*anchor);
    Require(!list->IsScrollAnimating(), "retire scrolling from a detached popup root");
}

/**
 * @brief Validate XML selection, page identity, focus and active-page notifications.
 */
void CheckStackedView() {
    std::string              error;
    std::vector<std::string> updates;
    LayoutOptions            options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        Require(action == "switchPage", "dispatch the XML event action");
        updates.push_back(std::get<std::string>(event.GetValue()));
    };
    auto stack = std::dynamic_pointer_cast<StackedView>(BuildLayoutXml(
        R"(
        <StackedView current-index="1" on-current-changed="switchPage">
          <Button id="first" text="First" height="32"/>
          <Button id="second" text="Second" height="32"/>
          <View id="hidden" visible="false" height="32"/>
        </StackedView>)",
        options,
        error));
    Require(
        stack && stack->GetCurrentIndex() == 1 && updates.empty(), "apply initial XML selection");
    auto       first   = stack->FindViewById("first");
    auto       second  = stack->FindViewById("second");
    auto       hidden  = stack->FindViewById("hidden");
    auto       window  = std::make_shared<TestWindow>();
    auto       host    = ElementHost::Attach(window, stack);
    const auto metrics = window->GetMetrics();
    auto       surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && surface && first && second && hidden, "attach stacked pages");
    host->Draw(*surface->getCanvas(), metrics);
    Require(
        first->GetBounds().isEmpty() && !first->RequestFocus() && second->RequestFocus(),
        "only the active page participates in layout and input");
    Require(stack->MoveChild(1, 0) && stack->GetCurrentView() == second, "preserve page identity");
    Require(stack->SetCurrentView(*hidden), "select a page hidden by the application");
    host->Draw(*surface->getCanvas(), metrics);
    Require(hidden->GetBounds().isEmpty(), "selection preserves the page's visible attribute");
    Require(
        stack->RemoveChild(*hidden) == hidden && stack->GetCurrentView() == first,
        "select a neighboring page after removal");
    Require(
        stack->RemoveChild(*second) == second && stack->GetCurrentIndex() == 0,
        "keep selection when an earlier page is deleted");
    ElementGroup other;
    Require(other.AddChild(second), "move an inactive child to another container");
    other.Layout(SkSize::Make(320, 240));
    Require(second->GetBounds().height() == 32, "a detached page recovers container visibility");
    Require(
        stack->RemoveChild(*first) == first && !stack->GetCurrentIndex(), "empty the page stack");
    Require(
        updates == std::vector<std::string>{"0", "2", "1", "0", "-1"},
        "publish current indices after structural changes");
    Require(
        !BuildLayoutXml("<StackedView current-index='2'><View/></StackedView>", {}, error),
        "reject an out-of-range XML page index");
}

/**
 * @brief Check XML routing, visible-page layout and native input for the carousel.
 */
void CheckCarousel() {
    std::string error;
    std::vector<std::string> events;
    LayoutOptions options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        Require(action == "changed", "route the carousel's XML event binding");
        events.push_back(std::get<std::string>(event.GetValue()));
    };
    const auto carousel = std::dynamic_pointer_cast<Carousel>(BuildLayoutXml(
        R"xml(<Carousel width="320" height="180" default-index="1" show-arrow="true"
                       draggable="true" transition-duration="0ms" on-current-changed="changed">
            <Flex id="first" width="100%" height="100%" background="#556B65" />
            <Flex id="second" width="100%" height="100%" background="#475B74">
                <Button id="link" width="70" height="30" text="Open" />
            </Flex>
            <Flex id="third" width="100%" height="100%" background="#A66D52" />
        </Carousel>)xml", options, error));
    Require(carousel && carousel->GetSlideCount() == 3 && carousel->GetCurrentIndex() == 1 &&
                events.empty(), "initialize carousel pages and the XML index before binding events");
    const auto first = carousel->GetSlide(0);
    const auto second = carousel->GetSlide(1);
    const auto third = carousel->GetSlide(2);
    const auto button = std::static_pointer_cast<Button>(carousel->FindViewById("link"));
    const auto window = std::make_shared<TestWindow>();
    window->SendKeyboardFocus(true);
    const auto host = ElementHost::Attach(window, carousel);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(640, 480));
    const auto draw = [&] {
        host->Draw(*surface->getCanvas(), {.pixel_width_ = 640, .pixel_height_ = 480, .scale_ = 2});
    };
    draw();
    Require(first->GetBounds().isEmpty() && third->GetBounds().isEmpty() &&
                second->GetBounds().width() == 320,
            "give only the visible page its full logical extent at 2x scale");
    const auto send = [&](PointerEvent::Type action, float x, float y) {
        window->SendPointer({action, x, y});
    };
    int clicks = 0;
    button->SetOnClick([&] { ++clicks; });
    send(PointerEvent::Type::DOWN, 32, 15);
    send(PointerEvent::Type::UP, 32, 15);
    Require(clicks == 1 && carousel->GetCurrentIndex() == 1, "preserve interactive slide content");

    send(PointerEvent::Type::DOWN, 303, 90);
    send(PointerEvent::Type::UP, 303, 90);
    Require(carousel->GetCurrentIndex() == 2 && events == std::vector<std::string>{"2"},
            "select the next page using the visible arrow once");
    draw();
    send(PointerEvent::Type::DOWN, 230, 70);
    send(PointerEvent::Type::MOVE, 95, 70);
    send(PointerEvent::Type::UP, 95, 70);
    Require(carousel->GetCurrentIndex() == 0, "wrap a primary drag across the last-to-first boundary");
    draw();
    send(PointerEvent::Type::DOWN, 230, 70);
    send(PointerEvent::Type::MOVE, 155, 70);
    send(PointerEvent::Type::CANCEL, 155, 70);
    draw();
    Require(carousel->GetCurrentIndex() == 0 && first->GetBounds().width() == 320 &&
                second->GetBounds().isEmpty(), "cancel a drag and restore the selected page");
    Require(carousel->RequestFocus() && host->OnTextInput(MakeTextCommand(TextCommand::RIGHT)) &&
                carousel->GetCurrentIndex() == 1, "navigate with the directional key on the focused carousel");
    // The second selection has been committed, but the displayed track is still on the first.
    Require(carousel->To(0, false) && carousel->SetAttribute("transition-duration", "180") &&
                carousel->Next(), "queue a transition before taking over its track");
    send(PointerEvent::Type::DOWN, 230, 70);
    send(PointerEvent::Type::MOVE, 95, 70);
    send(PointerEvent::Type::UP, 95, 70);
    Require(carousel->GetCurrentIndex() == 1, "interrupt a transition without skipping a page");
    Require(carousel->SetAttribute("transition-duration", "0") && carousel->To(1, false),
            "settle the pointer fixture");
    Require(carousel->SetSize(SkSize::Make(78, 56)), "resize to a compact carousel");
    draw();
    send(PointerEvent::Type::DOWN, 60, 28);
    send(PointerEvent::Type::UP, 60, 28);
    Require(carousel->GetCurrentIndex() == 2, "keep the arrow usable when the compact rail would overlap");
    Require(carousel->SetSize(SkSize::Make(320, 180)) && carousel->To(1, false),
            "restore the main viewport after the compact check");
    draw();

    std::optional<std::size_t> typedBefore;
    std::optional<std::size_t> typedAfter;
    carousel->SetOnCurrentChanged([&](auto after, auto before) {
        typedAfter = after;
        typedBefore = before;
    });
    Require(carousel->MoveChild(1, 0) && carousel->GetSlide(*carousel->GetCurrentIndex()) == second &&
                typedBefore == 1 && typedAfter == 0, "retain the selected view through a reorder");
    Require(carousel->RemoveChild(*second) == second && carousel->GetSlideCount() == 2 &&
                carousel->GetCurrentIndex() == 0, "detach reusable slide content and select a neighbor");
    ElementGroup external;
    Require(external.AddChild(second), "allow the original slide to be reused in another layout");

    auto settings = carousel->GetOptions();
    settings.loop_ = false;
    settings.slides_per_view_ = 2;
    settings.space_between_ = 12;
    Require(carousel->SetOptions(settings), "configure a finite two-page viewport");
    draw();
    Require(first->GetBounds().width() == 154 && third->GetBounds().width() == 154 &&
                !carousel->Next() && !carousel->Prev(),
            "fill a multi-slide viewport exactly while holding finite ends");
    settings.effect_ = CarouselEffect::CARD;
    Require(carousel->SetOptions(settings) && carousel->To(1), "support the card presentation");
    draw();
    Require(first->GetBounds().width() > 200 && third->GetBounds().width() > 200,
            "lay out the center card and its visible neighbor");

    const auto timed = std::make_shared<Carousel>();
    Require(timed->SetSize(SkSize::Make(320, 180)) &&
                timed->AddChild(std::make_shared<Element>()) &&
                timed->AddChild(std::make_shared<Element>()), "build the playback fixture");
    const auto playbackWindow = std::make_shared<TestWindow>();
    const auto playback = ElementHost::Attach(playbackWindow, timed);
    auto autoOptions = timed->GetOptions();
    autoOptions.autoplay_ = true;
    autoOptions.interval_ = std::chrono::milliseconds(1);
    autoOptions.duration_ = std::chrono::milliseconds(0);
    Require(timed->SetOptions(autoOptions), "enable scheduled playback");
    playbackWindow->SendKeyboardFocus(true);
    const auto paint = [&] { playback->Draw(*surface->getCanvas(), playbackWindow->GetMetrics()); };
    paint();
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
    paint();
    Require(timed->GetCurrentIndex() == 1, "advance once at the due paint");
    playbackWindow->SendPointer({PointerEvent::Type::MOVE, 60, 65});
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
    paint();
    Require(timed->GetCurrentIndex() == 1, "pause playback while hovered");
    playbackWindow->SetTestReducedMotion(true);
    playbackWindow->SendPointer({PointerEvent::Type::MOVE, 60, 199});
    paint();
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
    paint();
    Require(timed->GetCurrentIndex() == 1, "honor reduced motion during autoplay");
}

/**
 * @brief Verify that a large retained carousel keeps Yoga and live traversal on a bounded subset.
 */
void CheckLargeCarousel() {
    constexpr std::size_t kCount = 10'000;
    const auto carousel = std::make_shared<Carousel>();
    Require(carousel->SetSize(SkSize::Make(320, 180)), "size a large carousel viewport");
    auto options = carousel->GetOptions();
    options.duration_ = std::chrono::milliseconds(0);
    options.show_dots_ = false;
    Require(carousel->SetOptions(options), "configure a large retained carousel");
    for (std::size_t index = 0; index < kCount; ++index) {
        auto slide = std::make_shared<ElementGroup>();
        slide->SetBackground(index % 2 == 0 ? 0xFF273B47 : 0xFF3C4C45);
        Require(slide->SetSize("100%", "100%") && carousel->AddChild(slide),
                "attach a retained gallery page");
    }
    const auto original = carousel->GetSlide(0);
    original->SetAttribute("id", "first-large-slide");
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, carousel);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    const auto draw = [&] { host->Draw(*surface->getCanvas(), window->GetMetrics()); };
    const auto layoutCount = [&] {
        std::size_t count = 0;
        carousel->EditLayout([&](YGNodeRef node) { count = YGNodeGetChildCount(node); });
        return count;
    };
    draw();
    Require(layoutCount() == 4 && carousel->GetChildren().size() == kCount + 3,
            "retain all slides with only one page and the three structural controls in Yoga");
    for (const auto index : {kCount - 1, std::size_t{1}, kCount / 2}) {
        Require(carousel->To(index, false), "jump across the retained collection");
        draw();
        Require(layoutCount() == 4 && window->PickElement(SkPoint::Make(32, 32)) == carousel->GetSlide(index),
                "bound layout and hit testing to the currently mounted page");
    }
    Require(original->GetBounds().isEmpty() && carousel->FindViewById("first-large-slide") == original,
            "preserve DOM lookup for an inactive slide while retiring its geometry");
    const auto selected = carousel->GetSlide(*carousel->GetCurrentIndex());
    Require(carousel->RemoveChild(*selected) == selected,
            "remove the mounted wrapper without affecting the remaining logical pages");
    draw();
    Require(carousel->GetSlideCount() == kCount - 1 && layoutCount() == 4,
            "mount the replacement selection once after removing a visible page");

    using Duration = std::chrono::duration<double, std::milli>;
    std::array<double, 120> elapsed{};
    for (std::size_t i = 0; i < elapsed.size(); ++i) {
        const auto begin = Window::Clock::now();
        static_cast<void>(carousel->To((i * 79) % carousel->GetSlideCount(), false));
        draw();
        elapsed[i] = Duration(Window::Clock::now() - begin).count();
    }
    std::sort(elapsed.begin(), elapsed.end());
    std::cout << "Carousel: " << carousel->GetSlideCount() << " retained pages, jump + raster p95 "
              << elapsed[113] << " ms\n";
}

/**
 * @brief Check multi-pane dragging, keyboard controls and preferred minimum sizes.
 */
void CheckSplitView() {
    std::string   moved;
    std::string   error;
    int           notifications = 0;
    LayoutOptions options;
    options.on_event_ = [&](std::string_view name, ViewEvent& event) {
        Require(name == "resize", "route the split's configured action");
        moved = std::get<std::string>(event.GetValue());
        ++notifications;
    };
    auto split = std::dynamic_pointer_cast<SplitView>(BuildLayoutXml(
        R"(<SplitView divider-size="8" on-divider-moved="resize">
             <SplitPane minimum-size="40"/>
             <SplitPane minimum-size="40"/>
             <SplitPane minimum-size="40"/>
           </SplitView>)",
        options,
        error));
    Require(split != nullptr, error);
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, split);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && surface, "host the split view");
    auto draw = [&] { host->Draw(*surface->getCanvas(), window->GetMetrics()); };
    draw();
    const auto children = split->GetChildren();
    const auto before   = children[0]->GetBounds().width();
    const auto trailing = children[2]->GetBounds().width();
    const auto divider  = split->GetDividerBounds(0);
    Require(
        divider.width() == 8 && split->GetDividerBounds(1).width() == 8, "lay out both dividers");
    window->SendPointer({PointerEvent::Type::MOVE, divider.centerX(), divider.centerY()});
    Require(window->GetCursor().shape_ == CursorKind::COL_RESIZE, "show the column resize cursor");
    window->SendPointer({PointerEvent::Type::DOWN, divider.centerX(), divider.centerY()});
    window->SendPointer({PointerEvent::Type::MOVE, divider.centerX() + 24.5f, divider.centerY()});
    Require(window->GetCursor().shape_ == CursorKind::COL_RESIZE, "retain resize during capture");
    draw();
    window->SendPointer({PointerEvent::Type::UP, divider.centerX() + 24.5f, divider.centerY()});
    draw();
    Require(
        moved == "0" && notifications == 1 &&
            std::abs(children[0]->GetBounds().width() - before - 24.5f) <= 1 &&
            std::abs(children[2]->GetBounds().width() - trailing) <= 1,
        "drag redistributes only the adjacent panes");

    Require(host->OnTextInput(MakeTextCommand(TextCommand::END)), "keyboard moves to a limit");
    draw();
    Require(children[1]->GetBounds().width() == 40, "honor the adjacent pane's preferred minimum");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::ACTIVATE)) &&
            host->OnTextInput(MakeTextCommand(TextCommand::LEFT)),
        "select the next divider and accept a horizontal keyboard adjustment");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::END)) && moved == "1",
        "space selects the subsequent divider");
    Require(split->SetAttribute("orientation", "vertical"), "change orientation");
    draw();
    Require(
        split->GetDividerBounds(0).height() == 8 && split->GetDividerBounds(1).height() == 8,
        "use Yoga's vertical gaps after changing orientation");
    const auto vertical = split->GetDividerBounds(0);
    window->SendPointer({PointerEvent::Type::MOVE, vertical.centerX(), vertical.centerY()});
    Require(window->GetCursor().shape_ == CursorKind::ROW_RESIZE, "show the row resize cursor");
    children[1]->SetVisible(false);
    draw();
    Require(
        split->GetDividerBounds(0).height() == 8 && split->GetDividerBounds(1).isEmpty(),
        "skip a hidden pane without leaving an orphaned divider");
    Require(
        !BuildLayoutXml("<SplitView><Label/></SplitView>", {}, error),
        "require valid pane children");
}

/**
 * @brief Exercise exact step accumulation, input commands, rounding and range validation.
 */
void CheckSpinBox() {
    std::string         error;
    std::vector<double> values;
    Theme               theme;
    InstallDesktopTheme(theme, {.dark_ = true}, DesktopThemePreset::WORKBENCH);
    LayoutOptions options;
    options.theme_    = &theme;
    options.on_event_ = [&](std::string_view, ViewEvent& event) {
        values.push_back(std::get<double>(event.GetValue()));
    };
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex><DoubleSpinBox id="number" range="-0.30 0.30" step="0.10"
            on-value-changed="change"/><SpinBox id="count" range="-5 5"/></Flex>)",
        options,
        error));
    Require(root != nullptr, error);
    auto spin    = std::dynamic_pointer_cast<DoubleSpinBox>(root->FindViewById("number"));
    auto integer = std::dynamic_pointer_cast<SpinBox>(root->FindViewById("count"));
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(spin && integer && host && surface, "attach integer and decimal fields");
    host->Draw(*surface->getCanvas(), window->GetMetrics());
    SkPixmap   pixels;
    const auto decimalBounds = spin->GetBounds();
    const auto integerBounds = integer->GetBounds();
    Require(
        surface->peekPixels(&pixels) &&
            pixels.getColor(80, static_cast<int>(decimalBounds.centerY())) == 0xff292929 &&
            pixels.getColor(80, static_cast<int>(integerBounds.centerY())) == 0xff292929 &&
            pixels.getColor(
                static_cast<int>(integerBounds.right()) - 1,
                static_cast<int>(integerBounds.top())) != 0xff303030,
        "paint the themed integer and decimal editors and clip the rail inside the outer shape");
    auto editor = std::dynamic_pointer_cast<TextField>(spin->GetChildren().front());
    Require(
        editor && editor->RequestFocus() && editor->GetText() == "0.00", "focus a decimal editor");
    for (int count = 0; count < 4; ++count) {
        Require(host->OnTextInput(MakeTextCommand(TextCommand::UP)), "step with the keyboard");
    }
    Require(
        spin->GetValue() == 0.30 && values == std::vector<double>{0.1, 0.2, 0.3},
        "step at fixed precision and avoid a duplicate endpoint event");
    spin->SetWrapping(true);
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::UP)) && spin->GetValue() == -0.30,
        "wrap the upper endpoint");

    const auto input = [&](std::u16string text) {
        Require(host->OnTextInput(MakeTextCommand(TextCommand::SELECT_ALL)), "select draft text");
        TextInputEvent edit;
        edit.type_ = TextInputEvent::Type::COMMIT;
        edit.text_ = std::move(text);
        Require(host->OnTextInput(edit), "deliver numeric text through the normal input path");
    };
    input(u"-0.125");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::ENTER)) && spin->GetValue() == -0.13,
        "round a decimal tie away from zero");
    input(u"-");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::TAB)) && editor->GetText() == "-0.13",
        "revert incomplete input on focus loss");
    auto integerEditor = std::dynamic_pointer_cast<TextField>(integer->GetChildren().front());
    Require(integerEditor && integerEditor->RequestFocus(), "focus the integer editor");
    input(u"1.5");
    Require(integerEditor->GetText() == "0", "reject fractional edits in the integer editor");
    Require(integer->SetValue(2), "configure the integer value");
    const auto rail = integer->GetChildren()[1]->GetBounds();
    const auto y    = integer->GetBounds().top() + rail.top() + rail.height() / 4;
    const auto x    = integer->GetBounds().left() + rail.centerX();
    window->SendPointer({PointerEvent::Type::MOVE, integer->GetBounds().left() + 8, y});
    Require(window->GetCursor().shape_ == CursorKind::TEXT, "show the I-beam in the numeric editor");
    window->SendPointer({PointerEvent::Type::MOVE, x, y});
    Require(window->GetCursor().shape_ == CursorKind::POINTER, "show the hand over an enabled stepper");
    window->SendPointer({PointerEvent::Type::DOWN, x, y});
    window->SendPointer({PointerEvent::Type::UP, x, y});
    Require(integer->GetValue() == 3, "step using the Skia arrow hit area");
    integer->SetEnabled(false);
    Require(window->GetCursor().shape_ == CursorKind::ARROW, "refresh the disabled stepper cursor");
    Require(
        !spin->SetRange(1, -1) && !spin->SetStep(0.001) && !spin->SetDecimals(10),
        "reject invalid range, step and precision without changing state");
    Require(
        spin->GetValue() == -0.13 && spin->SetDecimals(3) && editor->GetText() == "-0.130",
        "preserve the committed value when increasing precision");
    Require(
        spin->SetDecimals(2) && spin->SetValue(0.145) && spin->GetValue() == 0.15,
        "apply the same decimal tie rule to programmatic values");

    Require(editor->RequestFocus(), "restore decimal editor focus before testing a draft step");
    input(u"-0.20");
    const auto count       = values.size();
    const auto decimalRail = spin->GetChildren()[1]->GetBounds();
    window->SendPointer({PointerEvent::Type::DOWN, decimalRail.centerX(), decimalRail.top() + 4});
    window->SendPointer({PointerEvent::Type::UP, decimalRail.centerX(), decimalRail.top() + 4});
    Require(
        spin->GetValue() == -0.10 && values.size() == count + 1 &&
            host->GetTextInputState().numeric_,
        "step a draft once while keeping the editor focused");
}

/**
 * @brief Jump through a large virtual dataset and verify bounded row allocations.
 */
void CheckList() {
    auto list = std::make_shared<ListView>();
    Require(list->SetAttribute("row-height", "24"), "set list row height");
    std::size_t created = 0;
    std::size_t last    = 0;
    Require(
        list->SetItems(
            10000000,
            [&] {
                ++created;
                return std::make_shared<Label>();
            },
            [&](Element& row, std::size_t index) {
                last = index;
                static_cast<Label&>(row).SetText(std::to_string(index));
            }),
        "install ten million logical rows");
    list->Layout(SkSize::Make(320, 240));
    Require(
        list->GetRealizedCount() >= 10 && list->GetRealizedCount() <= 14,
        "realized range stays viewport-sized");
    list->ScrollToIndex(9999999);
    list->Layout(SkSize::Make(320, 240));
    Require(
        last == 9999999 && created <= 16 && list->GetRealizedCount() <= 14,
        "jump to final rows and keep reusing views");
}

/**
 * @brief Keep a surviving row and its input focus when the list evicts older entries.
 */
void CheckUniformListPrefixRemoval() {
    auto        list       = std::make_shared<ListView>();
    const auto  window     = std::make_shared<TestWindow>();
    const auto  host       = ElementHost::Attach(window, list);
    const auto  surface    = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(240, 100));
    std::size_t first      = 0;
    std::size_t boundIndex = 0;
    const auto  draw       = [&] { host->Draw(*surface->getCanvas(), {240, 100, 1}); };
    const auto  findRow    = [&](std::string_view text) -> std::shared_ptr<TextField> {
        for (const auto& child : list->GetChildren()) {
            if (auto row = std::dynamic_pointer_cast<TextField>(child);
                row && row->GetText() == text) {
                return row;
            }
        }
        return {};
    };
    Require(
        host && surface && list->SetRowHeight(20) &&
            list->SetItems(
                50000,
                [] { return std::make_shared<TextField>(); },
                [&](Element& view, std::size_t index) {
                    auto&      row  = static_cast<TextField&>(view);
                    const auto text = std::to_string(first + index);
                    if (text == "12") {
                        boundIndex = index;
                    }
                    if (row.GetText() != text) {
                        Require(row.SetText(text), "bind the row's current logical record");
                    }
                }),
        "install the rolling virtual list");
    draw();
    list->ScrollTo(243);
    draw();
    const auto editor = findRow("12");
    Require(
        editor && editor->RequestFocus() && boundIndex == 12,
        "focus a surviving editor below the removed prefix");
    editor->SetSelection(1, 1);
    first = 3;
    Require(
        list->SetUniformItemCount(50000, 3), "evict a prefix and append the same number of rows");
    draw();
    const auto focused = host->GetTextInputState();
    Require(
        list->GetScrollOffset() == 183 && findRow("12") == editor && boundIndex == 9 &&
            focused.text_ == u"12" && focused.caret_ == 1,
        "preserve the record's view, fractional viewport offset, and active caret after eviction");
    first += 2;
    Require(
        list->SetUniformItemCount(50000, 2, ListView::RetainedRowBinding::KEEP),
        "shift unchanged rows without rebinding their views");
    draw();
    Require(
        list->GetScrollOffset() == 143 && findRow("12") == editor && boundIndex == 9 &&
            host->GetTextInputState().caret_ == 1 && list->RefreshItem(7) && boundIndex == 7,
        "preserve the focused editor and expose its shifted index on explicit refresh");
    first += 10;
    Require(list->SetUniformItemCount(49990, 10), "evict the record that owns keyboard focus");
    draw();
    Require(
        std::ranges::none_of(list->GetChildren(), [&](const auto& row) { return row == editor; }),
        "retire a focused row whose logical record was evicted");
}

/**
 * @brief Verify heterogeneous list boundaries and incremental appends at the scroll limit.
 */
void CheckSizedList() {
    ListView    list;
    const float heights[]{40, 64, 40, 80, 32};
    std::size_t indexBound = 0;
    const auto  bind       = [&](Element&, std::size_t index) { indexBound = index; };
    Require(
        list.SetSizedItems(
            heights, [] { return std::make_shared<Element>(); }, bind),
        "install virtual rows with known heights");
    list.Layout(SkSize::Make(240, 80));
    list.ScrollToIndex(2);
    Require(list.GetScrollOffset() == 104, "seek to a cumulative row boundary");
    Require(list.AppendSizedItem(56) && !list.AppendSizedItem(0), "validate and append a row");
    list.ScrollToIndex(6);
    list.Layout(SkSize::Make(240, 80));
    Require(
        indexBound == 5 && list.GetScrollOffset() == 232 && list.RefreshItem(5) &&
            !list.RefreshItem(6),
        "clamp to the appended row and rebind it in place");
}

/**
 * @brief Verify bounded updates and scroll anchor stability in a large variable-height list.
 */
void CheckSizedListUpdates() {
    constexpr std::size_t    kRows   = 200000;
    constexpr std::size_t    kAnchor = kRows / 2;
    const std::vector<float> heights(kRows, 20);
    std::vector<std::size_t> bound;
    std::vector<std::size_t> painted;
    ListView                 list;
    const auto               surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 100));
    Require(
        surface && list.SetSizedItems(
                       heights,
                       [] { return std::make_shared<CanvasView>(); },
                       [&](Element& row, std::size_t index) {
                           bound.push_back(index);
                           static_cast<CanvasView&>(row).SetDrawHandler(
                               [&, index](SkCanvas&, const SkRect&) { painted.push_back(index); });
                       }),
        "install 200000 indexed rows");
    const auto viewport = SkSize::Make(120, 100);
    list.Layout(viewport);
    list.ScrollToIndex(kAnchor);
    list.Layout(viewport);
    bound.clear();
    Require(list.RefreshItems(0, kAnchor - 10) && bound.empty(), "skip a large offscreen update");
    Require(
        list.RefreshItems(kAnchor, 3) &&
            bound == std::vector<std::size_t>{kAnchor, kAnchor + 1, kAnchor + 2} &&
            !list.RefreshItems(kRows - 1, 2),
        "rebind only the realized intersection and reject an invalid update range");
    bound.clear();
    Require(
        list.SetItemHeight(4, 60) && list.GetScrollOffset() == kAnchor * 20 + 40 && bound.empty(),
        "an offscreen height change preserves the current viewport without rebinding");
    Require(
        list.SetItemHeight(kAnchor, 40) && !list.SetItemHeight(kAnchor, 0), "resize a visible row");
    list.Layout(viewport);
    list.Paint(*surface->getCanvas());
    std::sort(painted.begin(), painted.end());
    Require(
        painted == std::vector<std::size_t>{kAnchor, kAnchor + 1, kAnchor + 2, kAnchor + 3} &&
            list.GetRealizedCount() <= 9,
        "paint only the four visible rows after an indexed height change");
    Require(list.AppendSizedItem(75), "append to edited cumulative geometry");
    list.ScrollToIndex(kRows + 1);
    Require(list.GetScrollOffset() == kRows * 20 + 40 + 20 + 75 - 100, "seek to the updated end");

    list.ScrollTo(kAnchor * 20 + 45.25);
    list.Layout(viewport);
    const auto anchor = list.GetScrollOffset();
    const std::array invalid{37.f, 0.f};
    Require(
        !list.SetItemHeights(kAnchor - 1, invalid) &&
            !list.SetItemHeights(kRows, invalid) && list.SetItemHeights(kRows + 1, {}) &&
            list.GetScrollOffset() == anchor && !list.NeedsLayout(viewport),
        "reject an entire invalid batch without changing layout or the viewport");

    constexpr std::array batch{35.f, 15.f, 50.f, 25.f};
    bound.clear();
    Require(
        list.SetItemHeights(kAnchor - 2, batch) && list.GetScrollOffset() == anchor + 10 &&
            std::ranges::all_of(bound, [](std::size_t index) { return index >= kAnchor - 4; }),
        "preserve the fractional anchor and keep a mixed height batch near the viewport");
    list.Layout(viewport);
    painted.clear();
    list.Paint(*surface->getCanvas());
    std::sort(painted.begin(), painted.end());
    Require(
        painted == std::vector<std::size_t>{kAnchor, kAnchor + 1, kAnchor + 2, kAnchor + 3} &&
            list.SetItemHeights(kAnchor - 2, batch) && !list.NeedsLayout(viewport),
        "paint only intersecting rows after the batch and skip layout for a repeated batch");
    list.ScrollToIndex(kRows + 1);
    Require(
        list.GetScrollOffset() == kRows * 20 + 40 + 20 + 25 + 75 - 100,
        "include all batch deltas in the scroll range");

    list.ScrollToIndex(kAnchor);
    list.ScrollTo(list.GetScrollOffset() + 5.25);
    list.Layout(viewport);
    const auto beforeStream = list.GetScrollOffset();
    const auto oldLimit     = list.GetScrollLimit();
    bound.clear();
    Require(
        !list.UpdateSizedItems(invalid, 3) && !list.UpdateSizedItems({}, kRows + 2) &&
            !list.UpdateMeasuredItems(3, 0) && list.GetScrollOffset() == beforeStream &&
            list.GetScrollLimit() == oldLimit && bound.empty(),
        "validate a full append and eviction batch before updating the model");
    const std::array suffix{33.f, 45.f, 52.f};
    Require(
        list.UpdateSizedItems(suffix, 3) && list.GetScrollOffset() == beforeStream - 60 &&
            list.GetScrollLimit() == oldLimit + 70 && list.GetRealizedCount() <= 9 &&
            bound.size() <= 9,
        "append and evict in one batch while retaining a fractional reading anchor");
    const auto afterStream = list.GetScrollOffset();
    bound.clear();
    Require(
        list.UpdateSizedItems(std::span(suffix).first(1), 1, ListView::RetainedRowBinding::KEEP) &&
            list.GetScrollOffset() == afterStream - 20 && bound.empty(),
        "reuse unchanged bindings when shifted indexed rows stay in the viewport");
    Require(
        list.UpdateSizedItems({}, kRows + 1) && list.GetScrollOffset() == 0 &&
            list.GetRealizedCount() == 0 && list.UpdateSizedItems(suffix) &&
            list.GetScrollLimit() == 30,
        "preserve the indexed source across an empty interval and append fresh rows");
}

/**
 * @brief Check default shaped truncation and the shared hyperlink activation paths.
 */
void CheckLabelLinks() {
    std::string              error;
    std::vector<std::string> activated;
    LayoutOptions            options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        Require(action == "open-label", "bind XML link activation to the named action");
        activated.push_back(std::get<std::string>(event.GetValue()));
        event.PreventDefault();
    };
    auto root = BuildLayoutXml(
        R"(<Flex>
            <Label id="plain" width="64" height="24" text="Default shaped text overflow"/>
            <Label id="web" width="64" height="24" mode="url"
                   text="https://example.com/a/long/path" on-link-activated="open-label"/>
            <Label id="mail" width="64" height="24" link-target="dev+ui@example.com"
                   mode="email" text="Support" on-link-activated="open-label"/>
        </Flex>)",
        options,
        error);
    Require(root != nullptr, error);
    const auto window  = std::make_shared<TestWindow>();
    const auto host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 100));
    Require(host && surface, "mount XML labels");
    const auto plain = host->Find<Label>("plain");
    const auto web   = host->Find<Label>("web");
    const auto mail  = host->Find<Label>("mail");
    Require(plain && web && mail, "find the plain, browser and email labels");
    const auto paintPlain = [&] {
        surface->getCanvas()->clear(SK_ColorWHITE);
        host->Draw(*surface->getCanvas(), {120, 100, 1});
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "read the rasterized label fixture");
        std::vector<SkColor> row;
        for (int y = 0; y < 24; ++y) {
            for (int x = 0; x < 64; ++x) {
                row.push_back(pixels.getColor(x, y));
            }
        }
        return row;
    };
    const auto ellipsized = paintPlain();
    Require(
        plain->SetAttribute("text-overflow", "clip") && paintPlain() != ellipsized &&
            plain->SetAttribute("text-overflow", "ellipsis") && paintPlain() == ellipsized &&
            plain->GetText() == "Default shaped text overflow",
        "default one-line overflow paints the ellipsis and preserves the complete caption");
    plain->SetText("A long filename.jpg");
    const auto clippedName = paintPlain();
    plain->SetTextOverflow(Label::TextOverflow::FILENAME);
    const auto jpeg = paintPlain();
    plain->SetText("A long filename.pdf");
    Require(jpeg != clippedName && jpeg != paintPlain() && plain->GetText() == "A long filename.pdf" &&
                plain->SetAttribute("text-overflow", "ellipsis") && paintPlain() == clippedName &&
                plain->SetAttribute("text-overflow", "filename") && paintPlain() != clippedName,
            "preserve distinguishing filename suffixes with the C++ and XML overflow policy");
    plain->SetText("Default shaped text overflow");
    plain->SetTextEllipsis(true);
    const auto node = host->QueryAccessibilityNode(*web, AccessibilityQuery::METADATA);
    Require(
        node && node->role_ == AccessibilityRole::LINK && node->name_ == web->GetText(),
        "expose the hyperlink and its complete caption to accessibility clients");
    host->OnPointer({PointerEvent::Type::MOVE, 12, 36});
    Require(window->GetCursor().shape_ == CursorKind::POINTER, "show a pointing hand over a link");
    host->OnPointer({PointerEvent::Type::DOWN, 12, 36});
    host->OnPointer({PointerEvent::Type::UP, 100, 36});
    Require(activated.empty(), "release outside a link without opening it");
    host->OnPointer({PointerEvent::Type::DOWN, 12, 36});
    host->OnPointer({PointerEvent::Type::UP, 12, 36});
    Require(
        web->RequestFocus() && host->OnTextInput(MakeTextCommand(TextCommand::ENTER)) &&
            host->PerformAccessibilityAction(*mail, AccessibilityAction::PRESS, {}) &&
            activated ==
                std::vector<std::string>{
                    "https://example.com/a/long/path",
                    "https://example.com/a/long/path",
                    "mailto:dev+ui@example.com"},
        "use the complete normalized destination for pointer, keyboard and native press");
    web->SetEnabled(false);
    host->OnPointer({PointerEvent::Type::MOVE, 12, 36});
    Require(
        !web->OpenLink() && window->GetCursor().shape_ == CursorKind::ARROW,
        "disabled links cannot open and inherit the normal cursor");
    web->SetEnabled(true);
    web->SetText("file:///tmp/example");
    Require(web->GetLinkTarget().empty() && !web->RequestFocus(), "an unsupported URI is passive");
    web->SetText("WWW.example.com/guide");
    Require(
        web->GetLinkTarget() == "https://WWW.example.com/guide", "default www addresses to HTTPS");
    web->SetText("example.com:8443/guide");
    Require(
        web->GetLinkTarget() == "https://example.com:8443/guide",
        "allow bare browser destinations with a port");
    web->SetText("https://example.com:invalid");
    Require(web->GetLinkTarget().empty(), "reject a malformed web authority");
    mail->SetLinkTarget("mailto:dev?ui#test@example.com");
    Require(
        mail->GetLinkTarget() == "mailto:dev%3Fui%23test@example.com",
        "escape email delimiters so the address remains a single recipient");
    mail->SetLinkTarget("mailto:dev@example.com?bcc=other@example.com");
    Require(
        mail->GetLinkTarget().empty() && !mail->OpenLink() && activated.size() == 3,
        "reject mail headers supplied as part of the address");
}

/**
 * @brief Verify that semantic changes are coalesced after a successful submission.
 */
void CheckAccessibilityUpdates() {
    const auto window = std::make_shared<TestWindow>();
    const auto root   = std::make_shared<ElementGroup>();
    const auto label  = std::make_shared<Label>("Status");
    const auto list   = std::make_shared<ListView>();
    const auto create = [] { return std::make_shared<Label>(); };
    const auto bind   = [](Element& row, std::size_t index) {
        static_cast<Label&>(row).SetText(std::to_string(index));
    };
    list->SetAccessibleRows([](std::size_t index) { return std::to_string(index); });
    Require(
        label->SetSize({120, 24}) && list->SetSize({160, 120}) && list->SetRowHeight(20) &&
            list->SetItems(200000, create, bind) && root->AddChild(label) && root->AddChild(list),
        "build a model-backed accessibility tree");
    const auto host = ElementHost::Attach(window, root);
    Require(
        host && !window->GetAccessibilityUpdateCount(), "defer the initial accessibility update");
    window->PaintForTest();
    Require(window->GetAccessibilityUpdateCount() == 1, "publish the initial accessible scene");

    label->SetText("Updated status");
    Require(
        label->SetAttribute("accessibility-label", "Status heading") && list->RefreshItem(160000),
        "invalidate text and offscreen logical row data");
    window->PaintForTest(false);
    Require(
        window->GetAccessibilityUpdateCount() == 1,
        "retain the pending update after failed submit");
    window->PaintForTest();
    Require(
        window->GetAccessibilityUpdateCount() == 2, "coalesce changes on the next accepted frame");

    window->SetFrameSubmissionCallback([&](const FrameSubmission&) {
        window->SetFrameSubmissionCallback({});
        label->SetText("After submission");
    });
    window->PaintForTest();
    Require(
        window->GetAccessibilityUpdateCount() == 2,
        "defer changes made by the submission callback");
    window->PaintForTest();
    Require(
        window->GetAccessibilityUpdateCount() == 3,
        "publish callback changes with their own frame");

    list->ScrollToIndex(150000);
    window->PaintForTest();
    const auto before = window->GetAccessibilityNode(*list);
    Require(
        window->GetAccessibilityUpdateCount() == 3 && before && before->list_ &&
            before->list_->visible_begin_ == 150000,
        "recycle viewport rows without invalidating the logical accessibility tree");
    Require(
        list->SetItems(1, create, bind) && root->RemoveChild(*label),
        "replace the logical list and remove an accessible control");
    window->PaintForTest();
    const auto after = window->GetAccessibilityNode(*list);
    Require(
        window->GetAccessibilityUpdateCount() == 4 && after && after->list_ &&
            after->list_->count_ == 1 && after->list_->generation_ != before->list_->generation_,
        "announce the replacement after the accessible row identities change");
}

/** Exercise the same window and retained root through density-only and mixed monitor changes. */
void CheckRuntimeDisplayScale() {
    using Detail::Win32ClientMetrics;
    constexpr WindowMetrics initial{320, 240, 1, 60};
    const auto              proposal = Win32ClientMetrics(initial, 400, 300, 96, 120);
    const auto              settled  = Win32ClientMetrics(initial, 400, 300, 120);
    const auto              denser   = Win32ClientMetrics(settled, 400, 300, 144);
    Require(
        proposal.MatchesFrame(settled) && proposal.scale_ == 1.25f && denser.scale_ == 1.5f &&
            !denser.MatchesFrame(settled) &&
            Win32ClientMetrics(denser, 400, 300, 0).MatchesFrame(denser),
        "prefer WM_DPICHANGED over an old HWND query and survive an unavailable DPI");

    class ScaleWindow final : public TestWindow {
    public:

        std::optional<WindowMetrics> proposed_;

        WindowMetrics GetFrameMetrics() const noexcept override {
            return proposed_ ? *proposed_ : TestWindow::GetFrameMetrics();
        }
    };

    const auto    window   = std::make_shared<ScaleWindow>();
    const auto    root     = std::make_shared<CanvasView>();
    const auto    host     = ElementHost::Attach(window, root);
    WindowMetrics expected = initial;
    int           draws = 0, submitted = 0;
    root->SetDrawHandler([&](SkCanvas&, const SkRect& bounds) {
        ++draws;
        Require(
            expected.MatchesFrame(window->GetMetrics()) &&
                std::abs(bounds.width() - expected.GetLogicalWidth()) < .01f &&
                std::abs(bounds.height() - expected.GetLogicalHeight()) < .01f,
            "custom draw and retained layout see the same frame during a DPI transition");
    });
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ++submitted;
        Require(frame.metrics_.MatchesFrame(expected), "no previous-density frame submitted");
    });
    window->SetTestGeometry(initial);
    window->PaintForTest();
    const int baseline = window->GetAccessibilityUpdateCount();
    expected           = proposal;
    window->proposed_  = proposal;
    window->SetTestGeometry(initial);
    window->PaintForTest(false);
    Require(
        host && draws == 2 && submitted == 1 && window->GetAccessibilityUpdateCount() == baseline &&
            initial.MatchesFrame(window->GetMetrics()),
        "a rejected speculative DPI frame cannot publish native bounds");
    window->proposed_.reset();
    for (auto next : {
             settled,
             denser,
             WindowMetrics{480, 360, 1.5f, 120},
             WindowMetrics{640, 480, 2, 144},
             WindowMetrics{402, 302, 1.25f, 60, 321, 241},
             initial
    }) {
        const auto before  = draws;
        const bool changed = !expected.MatchesFrame(next);
        expected           = next;
        window->SetTestGeometry(next);
        window->PaintForTest();
        // The canvas prepared for the rejected frame is reusable at exactly the same
        // density and dimensions. Every other transition needs new pixels.
        Require(
            draws == before + int(changed), "redraw the cached canvas only at changed geometry");
    }
    Require(
        submitted == 7 && window->GetAccessibilityUpdateCount() == baseline + 5,
        "refresh native screen bounds on accepted changes, including identical logical sizes");
    const int beforeRace = draws;
    // A change can race surface allocation even when width and height do not change.
    window->SetTestGeometry({328, 248, 1, 60});
    window->OnNextSurfaceAllocation([&] {
        expected = Win32ClientMetrics(initial, 328, 248, 168);
        window->SetTestGeometry(expected, false);
    });
    window->PaintForTest();
    Require(
        draws == beforeRace && submitted == 7,
        "skip old density before painting a same-size backing");
    window->PaintForTest();
    Require(draws == beforeRace + 1 && submitted == 8, "retry the latest runtime density");

    // Minimize, change scale while hidden, then restore directly at the new density.
    window->SetTestGeometry({0, 0, 2, 60});
    window->PaintForTest();
    Require(submitted == 8, "an empty drawable has no frame");
    expected = {640, 480, 2, 60};
    window->SetTestGeometry(expected);
    window->PaintForTest();
    Require(submitted == 9, "restore at the current scale without replaying the old frame");

    class InputWindow final : public TestWindow {
    public:

        InputWindow() {
            SetNativeKeyboardFocus(true);
        }

        TextInputState last_;
        float          density_ = 0;

        void UpdateNativeTextInput(const TextInputState& state) override {
            last_    = state;
            density_ = GetMetrics().scale_;
        }
    };

    const auto inputWindow = std::make_shared<InputWindow>();
    const auto field       = std::make_shared<TextField>();
    const auto inputHost   = ElementHost::Attach(inputWindow, field);
    inputWindow->SetTestGeometry(initial);
    inputWindow->PaintForTest();
    Require(
        inputHost && field->SetText("A界BC") && field->RequestFocus(), "focus scaled text input");
    field->SetSelection(1, 2);
    inputWindow->PaintForTest();
    const auto session = inputWindow->last_.focus_session_;
    for (auto next : {proposal, denser, initial}) {
        inputWindow->SetTestGeometry(next);
        inputWindow->PaintForTest();
        const auto& ime = inputWindow->last_;
        Require(
            ime.enabled_ && ime.focus_session_ == session && ime.text_ == u"A界BC" &&
                ime.anchor_ == 1 && ime.caret_ == 2 && ime.height_ > 0 &&
                inputWindow->density_ == next.scale_ && ime.x_ >= 0 &&
                ime.x_ * next.scale_ < next.pixel_width_ &&
                ime.y_ * next.scale_ < next.pixel_height_,
            "keep live editor selection and candidate geometry across display changes");
    }
}

/**
 * @brief Reject a backing overtaken by a native resize, scale change or close during allocation.
 */
void CheckGeometryDuringSurfaceAllocation() {
    constexpr WindowMetrics size{700, 400, 2, 60, 350, 200};
    Require(size.IsDrawable() && size.MatchesFrame({700, 400, 2, 144, 350, 200}) &&
                !size.MatchesFrame({700, 400, 2, 60, 351, 200}) &&
                !size.MatchesFrame({700, 400, 1.5f, 60, 350, 200}) &&
                !WindowMetrics{700, 400, 0}.IsDrawable() &&
                !WindowMetrics{700, 400, NAN}.IsDrawable() &&
                !WindowMetrics{700, 400, 1, 60, -1, 200}.IsDrawable(),
            "match both pixel dimensions and logical layout, ignoring changes in refresh rate");

    class ChangedDuringSwap final : public TestWindow {
        bool PresentFrameSurface(SkSurface& surface) override {
            if (std::exchange(change_, false)) SetTestGeometry({510, 306, 1.5f, 60}, false);
            return true;
        }
        bool change_ = true;
    };
    const auto swapped = std::make_shared<ChangedDuringSwap>();
    const auto swappedRoot = std::make_shared<CanvasView>();
    const auto swappedHost = ElementHost::Attach(swapped, swappedRoot);
    int deliveries = 0;
    swapped->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ++deliveries;
        Require(frame.metrics_.MatchesFrame(swapped->GetMetrics()), "report only matching geometry");
    });
    swapped->PaintForTest();
    Require(swappedHost && deliveries == 0, "do not confirm a frame superseded during native swap");
    swapped->PaintForTest();
    Require(deliveries == 1, "submit the current viewport after a nested configure");

    class DelayedBacking final : public TestWindow {
        sk_sp<SkSurface> AcquireFrameSurface(WindowMetrics metrics) override {
            if (std::exchange(stale_, false)) {
                return Window::CreateSurface(metrics.pixel_width_ - 1, metrics.pixel_height_);
            }
            return Window::AcquireFrameSurface(metrics);
        }
        bool stale_ = true;
    };
    const auto delayed = std::make_shared<DelayedBacking>();
    const auto canvas  = std::make_shared<CanvasView>();
    const auto scene   = ElementHost::Attach(delayed, canvas);
    int        submittedFrames = 0;
    delayed->SetFrameSubmissionCallback([&](const FrameSubmission&) { ++submittedFrames; });
    delayed->PaintForTest();
    Require(scene && canvas->GetBounds().isEmpty() && submittedFrames == 0,
            "never paint or submit a stale swap-chain backing");
    delayed->PaintForTest();
    Require(submittedFrames == 1, "accept the next matching backing");

    const auto window = std::make_shared<TestWindow>();
    const auto root   = std::make_shared<CanvasView>();
    Require(
        root->SetAttribute("width", "100%") && root->SetAttribute("height", "100%"),
        "build a view that fills the logical viewport");
    const auto host = ElementHost::Attach(window, root);
    Require(static_cast<bool>(host), "attach a view to the geometry fixture");

    int           draws        = 0;
    int           submissions  = 0;
    float         drawingScale = 0;
    SkRect        drawnBounds  = SkRect::MakeEmpty();
    WindowMetrics submitted;
    root->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
        ++draws;
        drawingScale = canvas.getTotalMatrix().getScaleX();
        drawnBounds  = bounds;
    });
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ++submissions;
        submitted = frame.metrics_;
    });

    constexpr WindowMetrics kResized{624, 408, 1.5f, 60};
    window->OnNextSurfaceAllocation([&] { window->SetTestGeometry(kResized); });
    window->PaintForTest();
    Require(
        root->GetBounds().isEmpty() && draws == 0 && submissions == 0,
        "skip layout and painting for a superseded backing");
    window->PaintForTest();
    Require(
        draws == 1 && submissions == 1 && submitted.pixel_width_ == kResized.pixel_width_ &&
            submitted.pixel_height_ == kResized.pixel_height_ &&
            drawnBounds == SkRect::MakeWH(416, 272) && drawingScale == kResized.scale_,
        "draw and submit once with the new physical dimensions and logical viewport");

    // The drawable can keep its pixel dimensions while the logical layout changes.
    root->SetDrawHandler([&](SkCanvas&, const SkRect&) {
        ++draws;
        window->SetTestGeometry({624, 408, 2, 60}, false);
    });
    window->PaintForTest();
    Require(submissions == 1, "discard stale pixels before the scale notification arrives");
    window->PaintForTest();
    Require(submissions == 2 && submitted.scale_ == 2, "submit the corrected logical viewport");

    // Fractional scaling can change the logical viewport without changing the physical buffer.
    window->SetTestGeometry(size);
    window->OnNextSurfaceAllocation([&] {
        window->SetTestGeometry({700, 400, 2, 60, 351, 200}, false);
    });
    window->PaintForTest();
    Require(draws == 3 && submissions == 2, "reject an obsolete viewport before drawing");
    root->SetDrawHandler([&](SkCanvas&, const SkRect&) { ++draws; });
    window->PaintForTest();
    Require(draws == 4 && submissions == 3 && submitted.logical_width_ == 351,
            "paint the corrected logical width on the same physical buffer");

    window->SetTestGeometry({800, 600, 2, 60});
    window->OnNextSurfaceAllocation([&] { window->Close(); });
    window->PaintForTest();
    Require(
        window->IsClosed() && draws == 4 && submissions == 3,
        "skip painting after a close during backing allocation");
}

/**
 * @brief Verify a 200000-row scroll draws only intersecting rows and reuses its viewport pool.
 */
void CheckListViewportPainting() {
    constexpr std::size_t    kRows = 200000;
    ListView                 list;
    std::size_t              created = 0;
    std::vector<std::size_t> painted;
    const auto               surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 100));
    Require(surface && list.SetAttribute("row-height", "20"), "prepare viewport paint test");
    Require(
        list.SetItems(
            kRows,
            [&] {
                ++created;
                return std::make_shared<CanvasView>();
            },
            [&](Element& row, std::size_t index) {
                static_cast<CanvasView&>(row).SetDrawHandler(
                    [&, index](SkCanvas&, const SkRect&) { painted.push_back(index); });
            }),
        "publish 200000 logical rows");
    for (const auto first : {std::size_t{0}, kRows / 2, kRows - 5}) {
        list.ScrollToIndex(first);
        list.Layout(SkSize::Make(120, 100));
        painted.clear();
        list.Paint(*surface->getCanvas());
        std::sort(painted.begin(), painted.end());
        Require(
            painted ==
                    std::vector<std::size_t>{first, first + 1, first + 2, first + 3, first + 4} &&
                list.GetRealizedCount() <= 9 && created <= 9,
            "draw five intersecting rows and recycle the remaining viewport pool");
    }
}

/**
 * @brief Verify that chart clicks and cursor regions use the same geometry as picking.
 */
void CheckChartsInteraction() {
    const auto chart = std::make_shared<Charts>();
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, chart);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && surface && chart->SetAttribute("legend", "false") &&
            chart->SetSeries({{ChartType::DONUT, "Series", {{0, 2, "First"}, {0, 2, "Second"}}}}),
            "mount a chart in the event host");
    std::string activated;
    std::optional<ChartItem> typed;
    bool cancel = false;
    chart->SetOnItemActivated([&](ChartItem item) { typed = item; });
    chart->AddEventListener("item-activated", EventPhase::TARGET, [&](ViewEvent& event) {
        activated = std::get<std::string>(event.GetValue());
        if (cancel) {
            event.PreventDefault();
        }
    });
    host->Draw(*surface->getCanvas(), {320, 240, 1});
    host->OnPointer({PointerEvent::Type::MOVE, 226, 120});
    Require(window->GetCursor().shape_ == CursorKind::POINTER, "show a hand over a slice");
    host->OnPointer({PointerEvent::Type::DOWN, 226, 120});
    host->OnPointer({PointerEvent::Type::UP, 226, 120});
    Require(activated == "0:0" && typed == ChartItem{0, 0},
            "emit the same clicked slice through XML and the typed callback");
    cancel = true;
    typed.reset();
    host->OnPointer({PointerEvent::Type::DOWN, 94, 120});
    host->OnPointer({PointerEvent::Type::UP, 94, 120});
    Require(activated == "0:1" && !typed, "a canceled chart event skips the typed callback");
    host->OnPointer({PointerEvent::Type::MOVE, 160, 120});
    Require(window->GetCursor().shape_ == CursorKind::ARROW, "keep the arrow over the donut hole");
}

/**
 * @brief Drive tree pointer capture, keyboard focus and guarded subtree drops through the host.
 */
void CheckTreeInteraction() {
    const auto tree = std::make_shared<TreeView>();
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, tree);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(300, 200));
    constexpr std::array nodes{
        TreeNode{1, 0, true}, TreeNode{2, 1}, TreeNode{3, 0, true},
        TreeNode{4, 1}, TreeNode{5, 0}};
    Require(host && surface && tree->SetNodes(nodes), "mount a keyboard and pointer tree fixture");
    const auto paint = [&] { host->Draw(*surface->getCanvas(), {300, 200, 1}); };
    const auto point = [&](PointerEvent::Type type, float x, float y) {
        host->OnPointer({type, x, y});
    };
    const auto key = [&](TextCommand command) { return host->OnTextInput(MakeTextCommand(command)); };
    paint();
    window->SendKeyboardFocus(true);
    Require(tree->RequestFocus() && key(TextCommand::HOME) && tree->GetSelection() == 1 &&
                key(TextCommand::RIGHT) && tree->GetSelection() == 2 &&
                key(TextCommand::LEFT) && tree->GetSelection() == 1,
            "focus the tree and navigate from parent to child and back");
    point(PointerEvent::Type::DOWN, 12, 11);
    point(PointerEvent::Type::UP, 12, 11);
    Require(!tree->IsExpanded(1) && tree->GetVisibleCount() == 4 &&
                key(TextCommand::RIGHT) && tree->IsExpanded(1),
            "click the disclosure and reopen with the keyboard");
    const auto drag = [&] {
        point(PointerEvent::Type::DOWN, 70, 33);
        point(PointerEvent::Type::MOVE, 70, 55);
        point(PointerEvent::Type::UP, 70, 55);
    };
    paint();
    drag();
    Require(tree->GetVisibleIndex(2) == 1, "keep pointer moves disabled by default");
    tree->SetDragEnabled(true);
    tree->SetDropFilter([](std::uint64_t, std::uint64_t, TreePlacement) { return false; });
    drag();
    Require(tree->GetVisibleIndex(2) == 1, "reject drag moves through the application policy");
    tree->SetDropFilter({});
    std::string moved;
    tree->AddEventListener("node-moved", EventPhase::TARGET, [&](ViewEvent& event) {
        moved = std::get<std::string>(event.GetValue());
    });
    drag();
    Require(tree->GetVisibleIndex(2) == 3 && moved == "2 3 inside" &&
                key(TextCommand::END) && tree->GetSelection() == 5,
            "drop a subtree into the target and keep keyboard focus on the tree");
    Require(tree->SetNodeEnabled(5, false) && !tree->GetSelection() &&
                !tree->Select(5) && key(TextCommand::END) && tree->GetSelection() == 2 &&
                tree->SetNodeEnabled(3, false) && tree->IsNodeEnabled(2) &&
                key(TextCommand::HOME) && key(TextCommand::DOWN) && tree->GetSelection() == 4,
            "skip disabled rows in the indexed keyboard projection and leave descendants enabled");
    paint();
    point(PointerEvent::Type::DOWN, 70, 99);
    point(PointerEvent::Type::UP, 70, 99);
    Require(tree->PickNode({70, 99}) == 5 && tree->GetSelection() == 4 &&
                tree->SetNodeEnabled(5, true) && key(TextCommand::END) &&
                tree->GetSelection() == 5,
            "keep disabled rows pickable without activating them and allow reenabling");
}

/**
 * @brief Exercise file-tree modifiers, range focus and atomic group drops through the host.
 */
void CheckTreeMultiInteraction() {
    const auto tree = std::make_shared<TreeView>();
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, tree);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(300, 220));
    constexpr std::array nodes{
        TreeNode{1, 0}, TreeNode{2, 0}, TreeNode{3, 0, false, false}, TreeNode{4, 0},
        TreeNode{5, 0}, TreeNode{6, 0}, TreeNode{7, 0}, TreeNode{8, 0, true},
        TreeNode{9, 1}};
    tree->SetMultiSelect(true);
    Require(host && surface && tree->SetNodes(nodes), "mount a tree with multiple selection");
    const auto paint = [&] { host->Draw(*surface->getCanvas(), {300, 220, 1}); };
    const auto click = [&](float y, bool extend = false, bool toggle = false) {
        host->OnPointer({.type_ = PointerEvent::Type::DOWN, .x_ = 70, .y_ = y,
                         .extend_selection_ = extend, .toggle_selection_ = toggle});
        host->OnPointer({PointerEvent::Type::UP, 70, y});
    };
    const auto selected = [&] {
        std::vector<std::uint64_t> ids;
        Require(tree->VisitSelection([&](auto id) {
            ids.push_back(id);
            return true;
        }), "read ordered selection without modifying it");
        return ids;
    };
    const auto key = [&](TextCommand command, bool extend = false) {
        auto event = MakeTextCommand(command);
        event.extend_ = extend;
        return host->OnTextInput(event);
    };
    paint();
    window->SendKeyboardFocus(true);
    click(11);
    click(77, true);
    Require(selected() == std::vector<std::uint64_t>{1, 2, 4}, "Shift-click an enabled range");
    Require(key(TextCommand::UP, true) && selected() == std::vector<std::uint64_t>{1, 2} &&
                key(TextCommand::DOWN, true) && selected() == std::vector<std::uint64_t>{1, 2, 4},
            "keyboard range shrinks and grows from the original anchor");
    click(11, false, true);
    Require(selected() == std::vector<std::uint64_t>{2, 4}, "toggle one row using press modifiers");

    std::string menu;
    tree->AddEventListener("node-context-menu", EventPhase::TARGET, [&](ViewEvent& event) {
        menu = std::get<std::string>(event.GetValue());
    });
    host->OnPointer({PointerEvent::Type::CONTEXT_MENU, 70, 77});
    Require(menu == "4" && selected() == std::vector<std::uint64_t>{2, 4} &&
                key(TextCommand::ENTER) && selected() == std::vector<std::uint64_t>{2, 4},
            "right-click and activation preserve a selection already containing that row");

    const auto drag = [&] {
        host->OnPointer({PointerEvent::Type::DOWN, 70, 33});
        host->OnPointer({PointerEvent::Type::MOVE, 70, 165});
        host->OnPointer({PointerEvent::Type::UP, 70, 165});
    };
    tree->SetDragEnabled(true);
    tree->SetDropFilter([](auto source, auto, auto) { return source != 4; });
    drag();
    Require(tree->GetVisibleIndex(2) == 1 && tree->GetVisibleIndex(4) == 3,
            "rejection of one selected subtree prevents the entire group drop");
    tree->SetDropFilter({});
    drag();
    Require(tree->GetVisibleIndex(2) == 7 && tree->GetVisibleIndex(4) == 8 &&
                selected() == std::vector<std::uint64_t>{2, 4},
            "drop the selected subtrees in display order and keep stable selection");
    Require(key(TextCommand::SELECT_ALL) && tree->GetSelectedCount() == 8 &&
                !tree->IsNodeSelected(3), "Select All covers only enabled rows");
}

/**
 * @brief Verify intrinsic row resizing and estimated scrollbar geometry in a large list.
 */
void CheckMeasuredList() {
    constexpr std::size_t kRows    = 200000;
    constexpr std::size_t kAnchor  = 3000;
    const auto            anchorId = std::to_string(kAnchor);
    auto                  list     = std::make_shared<ListView>();
    auto                  window   = std::make_shared<TestWindow>();
    auto                  host     = ElementHost::Attach(window, list);
    auto                  surface  = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 120));
    int                   above    = 44;
    int                   leading  = 20;
    int                   trailing = 44;
    std::size_t           firstRecord = 0;
    std::size_t           created  = 0;
    std::size_t           anchoredBinds = 0;
    Require(
        host && surface &&
            list->SetMeasuredItems(
                kRows,
                28,
                [&] {
                    auto row = std::make_shared<ElementGroup>();
                    Require(
                        row->AddChild(std::make_shared<Element>()),
                        "install intrinsic row content");
                    ++created;
                    return row;
                },
                [&](Element& element, std::size_t index) {
                    index += firstRecord;
                    anchoredBinds += index == kAnchor;
                    auto& row     = static_cast<ElementGroup&>(element);
                    auto  natural = 20 + static_cast<int>(index % 3) * 12;
                    if (index >= kAnchor - 1 && index <= kAnchor + 2) {
                        const std::array edited{above, leading, 32, trailing};
                        natural = edited[index - (kAnchor - 1)];
                    }
                    Require(
                        row.SetAttribute("id", "row-" + std::to_string(index)) &&
                            row.GetChildren().front()->SetAttribute("id", std::to_string(index)) &&
                            row.GetChildren().front()->SetAttribute(
                                "height", std::to_string(natural)),
                        "bind content with a natural height");
                }),
        "bind a list backed by estimates and measured rows");

    const auto draw = [&] { host->Draw(*surface->getCanvas(), {120, 120, 1, 0}); };
    draw();
    list->ScrollToIndex(kAnchor);
    draw();
    const auto anchored = list->FindViewById("row-" + anchorId);
    Require(
        anchored && anchored->GetBounds().height() == 20 &&
            list->FindViewById("row-" + std::to_string(kAnchor - 1)),
        "realize adjacent rows at different intrinsic heights");

    std::string hit;
    list->AddEventListener("pointer-move", EventPhase::CAPTURE, [&](ViewEvent& event) {
        hit = event.GetTarget().GetId();
    });
    const auto leadingHit = [&] {
        hit.clear();
        window->SendPointer({PointerEvent::Type::MOVE, 5, 5});
        return hit == anchorId;
    };
    Require(leadingHit(), "hit the index selected before height corrections");
    const auto before = list->GetScrollOffset();
    above             = 75;
    leading           = 12;
    trailing          = 60;
    Require(
        list->RefreshItems(kAnchor - 1, 4),
        "change adjacent and separated rows above and within the viewport");
    draw();
    const auto later = list->FindViewById("row-" + std::to_string(kAnchor + 2));
    Require(
        anchored->GetBounds().height() == 12 && later && later->GetBounds().height() == 60 &&
            leadingHit() && list->GetScrollOffset() > before && list->GetRealizedCount() <= 16 &&
            created <= 16,
        "recalculate the intrinsic row and keep the viewport anchored with bounded allocation");

    const auto             beforeBatch = list->GetScrollOffset();
    std::array<float, 512> measured{};
    measured.fill(80);
    Require(list->SetItemHeights(1000, measured), "submit known heights for an offscreen batch");
    draw();
    Require(
        leadingHit() && list->GetScrollOffset() > beforeBatch &&
            list->FindViewById("row-" + anchorId) == anchored && list->GetRealizedCount() <= 16 &&
            created <= 16,
        "batch estimates preserve the visible row without allocating the updated rows");

    firstRecord += 512;
    Require(
        list->UpdateMeasuredItems(512, 512), "append unmeasured records and expire the old prefix");
    draw();
    Require(
        leadingHit() && list->FindViewById("row-" + anchorId) == anchored &&
            anchored->GetBounds().height() == 12 && list->GetRealizedCount() <= 16 && created <= 16,
        "preserve the measured row and its hit position when recycled indices shift");
    const auto oldBindingCount = anchoredBinds;
    firstRecord += 512;
    Require(
        list->UpdateMeasuredItems(512, 512, ListView::RetainedRowBinding::KEEP),
        "append unmeasured records while preserving unchanged measured bindings");
    draw();
    Require(
        leadingHit() && list->FindViewById("row-" + anchorId) == anchored &&
            anchoredBinds == oldBindingCount && list->GetRealizedCount() <= 16 && created <= 16,
        "keep the anchor and its measured content while the estimated extent changes");
}

/**
 * @brief Check that paint changes skip layout and geometry changes reach Yoga before painting.
 */
void CheckLayoutDirtiness() {
    const auto   viewport = SkSize::Make(200, 100);
    ElementGroup root;
    auto         child = std::make_shared<Element>();
    Require(root.AddChild(child) && child->SetAttribute("height", "20"), "attach a measured child");
    Require(root.NeedsLayout(viewport), "a new element tree needs layout");
    root.Layout(viewport);
    child->SetBackground(SK_ColorBLUE);
    Require(
        !root.NeedsLayout(viewport) && root.NeedsLayout(SkSize::Make(201, 100)) &&
            root.NeedsLayout(viewport, YGDirectionRTL),
        "paint-only changes preserve layout and new constraints trigger layout");
    Require(
        child->SetAttribute("height", "35") && root.NeedsLayout(viewport),
        "propagate Yoga dirtiness");
    root.Layout(viewport);
    Require(
        !root.NeedsLayout(viewport) && child->GetBounds().height() == 35, "apply geometry once");
    Require(
        child->SetSize("50%", "40px") && child->SetAttribute("max-width", "80"),
        "accept a mix of percentages and logical pixels with an independent maximum");
    const auto size = [&] {
        const auto bounds = child->GetBounds();
        return SkSize::Make(bounds.width(), bounds.height());
    };
    root.Layout(viewport);
    Require(size() == SkSize::Make(80, 40), "respect the maximum width");
    Require(
        !child->SetSize("10", "-1") && !root.NeedsLayout(viewport) &&
            child->SetAttribute("height", "40px") && !root.NeedsLayout(viewport),
        "reject the complete invalid size and skip layout on an identical axis value");
    Require(child->SetAttribute("max-width", "none"), "remove an existing layout constraint");
    root.Layout(viewport);
    Require(size() == SkSize::Make(100, 40), "restore the requested width");
    root.Layout(SkSize::Make(240, 120));
    Require(
        size() == SkSize::Make(120, 40),
        "resolve the same percentage again when the parent changes size");
    Require(child->SetSize("auto", "35"), "restore automatic width");
    root.Layout(viewport);
    Require(size() == SkSize::Make(200, 35), "restore the container's stretch");
}

/**
 * @brief Exercise line reuse with flexible, flattened, hidden and auto-margin children.
 */
void CheckYogaFlexLines() {
    std::unique_ptr<YGNode, decltype(&YGNodeFreeRecursive)> root(YGNodeNew(), YGNodeFreeRecursive);
    YGNodeStyleSetFlexDirection(root.get(), YGFlexDirectionRow);
    YGNodeStyleSetFlexWrap(root.get(), YGWrapWrap);
    YGNodeStyleSetAlignItems(root.get(), YGAlignFlexStart);
    const auto add = [](YGNodeRef owner, float height) {
        auto* node = YGNodeNew();
        YGNodeStyleSetWidth(node, 40);
        YGNodeStyleSetHeight(node, height);
        YGNodeInsertChild(owner, node, YGNodeGetChildCount(owner));
        return node;
    };
    auto* contents = add(root.get(), 0);
    YGNodeStyleSetDisplay(contents, YGDisplayContents);
    auto* constrained = add(contents, 10);
    auto* flexible = add(contents, 10);
    YGNodeStyleSetFlexGrow(constrained, 1);
    YGNodeStyleSetFlexGrow(flexible, 1);
    YGNodeStyleSetMaxWidth(constrained, 42);
    auto* hidden = add(root.get(), 30);
    YGNodeStyleSetDisplay(hidden, YGDisplayNone);
    auto* secondLine = add(root.get(), 20);
    auto* margin = add(root.get(), 15);
    YGNodeStyleSetMarginAuto(margin, YGEdgeStart);
    YGNodeCalculateLayout(root.get(), 100, 60, YGDirectionLTR);
    Require(YGNodeLayoutGetWidth(constrained) == 42 && YGNodeLayoutGetWidth(flexible) == 58 &&
                YGNodeLayoutGetLeft(flexible) == 42 && YGNodeLayoutGetWidth(hidden) == 0 &&
                YGNodeLayoutGetTop(secondLine) == 10 && YGNodeLayoutGetLeft(margin) == 60,
            "keep min/max redistribution, flattened children and auto margins across flex lines");

    YGNodeStyleSetFlexWrap(root.get(), YGWrapNoWrap);
    YGNodeCalculateLayout(root.get(), 100, 60, YGDirectionLTR);
    Require(YGNodeLayoutGetTop(secondLine) == 0 && YGNodeLayoutGetLeft(secondLine) == 80,
            "reuse the line buffer for an overflowing unwrapped layout");

    YGNodeStyleSetFlexWrap(root.get(), YGWrapWrap);
    YGNodeCalculateLayout(root.get(), 100, 60, YGDirectionRTL);
    Require(YGNodeLayoutGetLeft(constrained) == 58 && YGNodeLayoutGetLeft(flexible) == 0 &&
                YGNodeLayoutGetTop(secondLine) == 10,
            "keep right-to-left line placement after a constraint change");

    std::unique_ptr<YGNode, decltype(&YGNodeFreeRecursive)> wide(YGNodeNew(), YGNodeFreeRecursive);
    YGNodeStyleSetFlexDirection(wide.get(), YGFlexDirectionRow);
    YGNodeStyleSetFlexWrap(wide.get(), YGWrapWrap);
    std::array<YGNodeRef, 19> items{};
    for (auto& item : items) {
        item = add(wide.get(), 10);
    }
    for (const int columns : {8, 9, 19, 10, 7}) {
        YGNodeCalculateLayout(wide.get(), columns * 40.f, YGUndefined, YGDirectionLTR);
        for (int index = 0; index < static_cast<int>(items.size()); ++index) {
            Require(YGNodeLayoutGetLeft(items[index]) == index % columns * 40 &&
                        YGNodeLayoutGetTop(items[index]) == index / columns * 10,
                    "preserve every item when consecutive lines cross the inline storage limit");
        }
    }
}

/**
 * @brief Check that copied and cleared Yoga edges participate in the next reflow.
 */
void CheckYogaStyleEdges() {
    std::unique_ptr<YGNode, decltype(&YGNodeFreeRecursive)> root(YGNodeNew(), YGNodeFreeRecursive);
    YGNodeStyleSetFlexDirection(root.get(), YGFlexDirectionRow);
    YGNodeStyleSetAlignItems(root.get(), YGAlignFlexStart);
    auto* first  = YGNodeNew();
    auto* second = YGNodeNew();
    YGNodeInsertChild(root.get(), first, 0);
    YGNodeInsertChild(root.get(), second, 1);
    YGNodeStyleSetBoxSizing(first, YGBoxSizingContentBox);
    YGNodeStyleSetWidth(first, 30);
    YGNodeStyleSetHeight(first, 20);
    YGNodeStyleSetMarginPercent(first, YGEdgeStart, 5);
    YGNodeStyleSetPosition(first, YGEdgeTop, 3);
    YGNodeStyleSetPaddingPercent(first, YGEdgeHorizontal, 2.5f);
    YGNodeStyleSetPadding(first, YGEdgeLeft, 7);
    YGNodeStyleSetBorder(first, YGEdgeHorizontal, 2);
    YGNodeCopyStyle(second, first);

    YGNodeCalculateLayout(root.get(), 200, 100, YGDirectionLTR);
    Require(
        YGNodeLayoutGetLeft(first) == 10 && YGNodeLayoutGetTop(first) == 3 &&
            YGNodeLayoutGetWidth(first) == 46 && YGNodeLayoutGetWidth(second) == 46,
        "apply physical overrides, percentage edges and copied content-box sizes");

    YGNodeStyleSetPadding(first, YGEdgeLeft, YGUndefined);
    YGNodeCalculateLayout(root.get(), 200, 100, YGDirectionRTL);
    Require(
        YGNodeLayoutGetPadding(first, YGEdgeLeft) == 5 &&
            YGNodeLayoutGetPadding(second, YGEdgeLeft) == 7 &&
            YGNodeLayoutGetMargin(first, YGEdgeStart) == 10 && YGNodeLayoutGetWidth(first) == 44,
        "restore shorthand padding after clearing a physical edge and changing direction");

    YGNodeStyleSetMargin(first, YGEdgeStart, YGUndefined);
    YGNodeStyleSetPosition(first, YGEdgeTop, YGUndefined);
    YGNodeStyleSetPadding(first, YGEdgeHorizontal, YGUndefined);
    YGNodeStyleSetBorder(first, YGEdgeHorizontal, YGUndefined);
    YGNodeCalculateLayout(root.get(), 200, 100, YGDirectionLTR);
    Require(
        YGNodeLayoutGetLeft(first) == 0 && YGNodeLayoutGetTop(first) == 0 &&
            YGNodeLayoutGetWidth(first) == 30 && YGNodeLayoutGetTop(second) == 3 &&
            YGNodeLayoutGetWidth(second) == 46,
        "clear the last edge in each group without retaining previous geometry");
}

/**
 * @brief Check pixel rounding across negative coordinates and fractional output scales.
 */
void CheckYogaPixelRounding() {
    Require(
        YGRoundValueToPixelGrid(-1.25, 2, false, false) == -1.0f &&
            YGRoundValueToPixelGrid(1.25, 2, false, false) == 1.5f,
        "round half-pixel positions toward the next pixel on either side of zero");
    Require(
        YGRoundValueToPixelGrid(-0.81, 1.25, true, false) == -0.8f &&
            YGRoundValueToPixelGrid(-0.81, 1.25, false, true) == -1.6f &&
            YGRoundValueToPixelGrid(0.79999, 1.25, false, true) == 0.8f,
        "apply directed rounding and preserve the tolerance near a pixel boundary");
    Require(
        !std::signbit(YGRoundValueToPixelGrid(-0.0, 1.5, false, false)) &&
            std::isnan(YGRoundValueToPixelGrid(
                std::numeric_limits<double>::infinity(), 2, false, false)),
        "keep the rounding results for signed zero and nonfinite positions");
}

/**
 * @brief Verify accumulated wheel steps, damped motion and reversal without sleeping.
 */
void CheckScrollMotion() {
    using namespace std::chrono_literals;
    Detail::ScrollMotion motion;
    const auto start = Window::Clock::time_point{};
    Require(motion.IsEnabled() && motion.Queue(0, 48, 200, start), "queue a damped wheel step");
    const auto middle = motion.Advance(start + 40ms, 200);
    Require(middle && *middle > 0 && *middle < 48 && motion.IsActive(), "approach the wheel target");
    Require(motion.Queue(*middle, 48, 200, start + 40ms), "accumulate a second wheel step");
    Require(motion.Advance(start + 200ms, 200) == 96 && !motion.IsActive(), "settle both steps");
    Require(motion.Queue(96, 48, 200, start + 200ms), "begin advancing again");
    const auto turning = motion.Advance(start + 240ms, 200);
    Require(turning && motion.Queue(*turning, -48, 200, start + 240ms), "retarget on reversal");
    Require(motion.Advance(start + 400ms, 200) == *turning - 48, "discard reversed travel");
    Require(
        motion.Queue(70, 30, 200, start + 410ms),
        "start a wheel motion before a height correction");
    const auto before = motion.Advance(start + 440ms, 200);
    motion.Translate(22);
    const auto rebased = motion.Advance(start + 440ms, 250);
    Require(
        before && rebased && std::abs(*rebased - *before - 22) < 1e-8 &&
            motion.Advance(start + 570ms, 250) == 122,
        "retain the wheel position and destination after a scroll anchor shift");
    Require(motion.Queue(10, 12, 200, start + 600ms), "start a motion before disabling it");
    motion.SetEnabled(false);
    Require(!motion.IsActive() && !motion.Queue(10, 12, 200, start + 610ms), "stop damped motion");
    Detail::ScrollMotion burst;
    Require(burst.Queue(0, 120, 500, start), "queue the first step of a wheel burst");
    const auto previous = burst.Advance(start + 55ms, 500);
    const auto atStep   = burst.Advance(start + 56ms, 500);
    Require(
        previous && atStep && burst.Queue(*previous, 120, 500, start + 56ms),
        "extend a moving wheel segment from the current input time");
    const auto continued = burst.Advance(start + 56ms, 500);
    const auto next      = burst.Advance(start + 57ms, 500);
    Require(
        continued && next && std::abs(*continued - *atStep) < 1e-8 &&
            std::abs((*next - *continued) / (*atStep - *previous) - 1.0) < 0.08,
        "continue same-direction motion without rewinding or spiking velocity");
    Require(
        burst.Advance(start + 216ms, 500) == 240 && !burst.IsActive(),
        "settle at the full distance of the wheel burst");

    auto wheel = PointerEvent{
        .type_          = PointerEvent::Type::SCROLL,
        .scroll_y_      = 48,
        .scroll_source_ = PointerEvent::ScrollSource::WHEEL};
    auto fraction           = wheel;
    fraction.scroll_source_ = PointerEvent::ScrollSource::WHEEL_FRACTION;
    fraction.scroll_y_      = 12;
    Require(
        burst.Handle(fraction, 100, 500, true, start) == 100 && burst.IsActive(),
        "start inertia even when a high-resolution wheel sends only fractional detents");
    const auto fineFrame = burst.Advance(start + 16ms, 500);
    Require(
        fineFrame && *fineFrame > 100 && *fineFrame < 112 &&
            burst.Handle(fraction, *fineFrame, 500, true, start + 16ms) == *fineFrame &&
            burst.Advance(start + 176ms, 500) == 124 && !burst.IsActive(),
        "render intermediate positions and settle at the total fractional travel");
    Require(
        burst.Handle(wheel, 100, 500, true, start) == 100 &&
            burst.Handle(fraction, 100, 500, true, start + 1ms) == 100 &&
            burst.Advance(start + 161ms, 500) == 160,
        "keep both full and same-direction fractional wheel travel queued before drawing");
    wheel.scroll_unit_ = PointerEvent::ScrollUnit::PAGES;
    wheel.scroll_y_    = 0.5f;
    Require(
        burst.Handle(wheel, 100, 500, false, start, 80) == 140 &&
            burst.Handle(wheel, 100, 500, false, start, 160) == 180,
        "resolve the same fractional page against the receiving viewport height");
    Require(
        burst.Queue(100, 48, 500, start) &&
            burst.Handle(fraction, 100, 500, true, start + 1ms) == 100,
        "continue a wheel burst before changing direction");
    fraction.scroll_y_ = -12;
    Require(
        burst.Handle(fraction, 100, 500, true, start + 2ms) == 100 && burst.IsActive() &&
            burst.Advance(start + 162ms, 500) == 88,
        "let a reversed high-resolution report replace pending travel without a jump");
    Require(
        burst.Queue(0, 48, 500, start) &&
            burst.Handle(fraction, 0, 500, true, start + 1ms) == 0 && !burst.IsActive(),
        "cancel pending motion when reversing into the edge before the first frame");
    fraction.scroll_y_ = 12;
    Require(
        burst.Handle(fraction, 490, 500, true, start) == 490 &&
            burst.Handle(fraction, 490, 500, true, start + 1ms) == 490 &&
            burst.Advance(start + 24ms, 491) == 491 && !burst.IsActive() &&
            !burst.Handle(fraction, 491, 491, true, start + 25ms),
        "keep motion local until reaching a changed edge and release subsequent wheel input");
    fraction.scroll_source_ = PointerEvent::ScrollSource::PRECISE;
    fraction.scroll_y_      = 12;
    Require(
        burst.Queue(100, 48, 500, start) &&
            burst.Handle(fraction, 100, 500, true, start + 1ms) == 112 && !burst.IsActive(),
        "keep native precise movement direct when switching away from a wheel burst");

    ListView   list;
    ScrollView scrolling;
    Require(
        list.SetAttribute("smooth-scrolling", "false") &&
            scrolling.SetAttribute("smooth-scrolling", "true") &&
            !list.SetAttribute("smooth-scrolling", "invalid"),
        "configure smooth scrolling on either container");
}

/**
 * @brief Verify direct contact, velocity-based release and interruption of client inertia.
 */
void CheckFingerScrollInertia() {
    using namespace std::chrono_literals;
    using Source               = PointerEvent::ScrollSource;
    const auto           start = Window::Clock::time_point{};
    Detail::ScrollMotion motion;
    const auto           finger = [](float delta, std::uint32_t time) {
        return PointerEvent{
                      .type_           = PointerEvent::Type::SCROLL,
                      .scroll_y_       = delta,
                      .scroll_source_  = Source::FINGER,
                      .scroll_time_ms_ = time};
    };
    const auto stop = [](std::uint32_t time) {
        return PointerEvent{
            .type_           = PointerEvent::Type::SCROLL,
            .scroll_source_  = Source::FINGER_END,
            .scroll_time_ms_ = time};
    };
    Require(
        motion.Handle(
            finger(16, std::numeric_limits<std::uint32_t>::max() - 15), 0, 500, true, start) ==
                16 &&
            motion.Handle(finger(16, 0), 16, 500, true, start) == 32 && !motion.IsActive(),
        "track device deltas immediately across timestamp wraparound");
    Require(
        motion.Handle(stop(16), 32, 500, true, start) == 32 && motion.IsActive(),
        "start a fling at the last displayed position");
    const auto early = motion.Advance(start + 16ms, 500);
    const auto later = motion.Advance(start + 32ms, 500);
    const auto settled = motion.Advance(start + 600ms, 500);
    Require(
        early && later && *early > 32 && *later > *early && *later - *early < *early - 32 &&
            settled && std::abs(*settled - (32 - 180 * std::expm1(-600.0 / 180))) < .001 &&
            !motion.IsActive(),
        "decelerate the release exponentially to a finite destination");

    Require(
        motion.Handle(finger(-10, 100), 192, 500, true, start) == 182 &&
            motion.Handle(finger(-10, 110), 182, 500, true, start + 10ms) == 172 &&
            !motion.Advance(start + 60ms, 500) && !motion.IsActive(),
        "keep a paused gesture stationary even when display frames continue to arrive");
    Require(
        !motion.Handle(stop(210), 172, 500, true, start + 110ms) && !motion.IsActive(),
        "discard stale velocity when the fingers lift after pausing");
    Require(
        motion.Handle(finger(10, 210), 100, 500, true, start) == 110 &&
            motion.Handle(finger(10, 220), 110, 500, true, start + 10ms) == 120 &&
            motion.Handle(stop(286), 120, 500, true, start + 76ms) == 120 &&
            motion.Advance(start + 676ms, 500).value_or(500) < 170,
        "reduce momentum when the fingers pause briefly before release");
    Require(
        motion.Handle(finger(16, 220), 465, 500, true, start) == 481 &&
            motion.Handle(finger(16, 236), 481, 500, true, start) == 497 &&
            motion.Handle(stop(240), 497, 500, true, start) == 497 &&
            motion.Advance(start + 16ms, 500) == 500 && !motion.IsActive(),
        "stop at the edge without starting an overscroll segment");
    Require(
        motion.Handle(finger(-10, 300), 200, 500, true, start) == 190 &&
            motion.Handle(finger(-10, 310), 190, 500, true, start) == 180 &&
            motion.Handle(stop(312), 180, 500, true, start) == 180 &&
            motion.Handle(finger(8, 320), 180, 500, true, start + 8ms) == 188 && !motion.IsActive(),
        "give new contact immediate control over ongoing inertia");

    motion.SetEnabled(false);
    Require(
        motion.Handle(finger(15, 400), 0, 500, true, start) == 15 &&
            motion.Handle(finger(15, 415), 15, 500, true, start) == 30 &&
            !motion.Handle(stop(420), 30, 500, true, start) &&
            motion.Handle(
                {.type_          = PointerEvent::Type::SCROLL,
                 .scroll_y_      = 8,
                 .scroll_source_ = Source::MOMENTUM},
                30,
                500,
                true,
                start) == 30,
        "keep direct movement and disable both client and system momentum on request");

    const auto list    = std::make_shared<ListView>();
    const auto window  = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    const auto host    = ElementHost::Attach(window, list);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(
        host && surface && list->SetRowHeight(24) &&
            list->SetItems(
                200000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {}),
        "host a virtual list on a display clock");
    host->Draw(*surface->getCanvas(), {320, 240, 1});
    auto drag = finger(16, 500);
    drag.x_ = drag.y_ = 40;
    window->SendPointer(drag);
    drag.scroll_time_ms_ = 516;
    window->SendPointer(drag);
    Require(
        list->GetScrollOffset() == 32 && !list->IsScrollAnimating() &&
            list->GetRealizedCount() < 32,
        "track the fingers directly while realizing only nearby rows");
    auto release = stop(520);
    release.x_ = release.y_ = 400;
    window->SendPointer(release);
    Require(list->IsScrollAnimating(), "route the release back to the scrolling list");
    window->SendPointer({PointerEvent::Type::DOWN, 40, 40});
    Require(
        !list->IsScrollAnimating() && list->GetScrollOffset() == 32,
        "stop the fling on a new press without changing the displayed offset");

    const auto contact = [&](float x, std::uint32_t time) {
        drag.x_              = x;
        drag.scroll_time_ms_ = time;
        drag.scroll_begin_   = true;
        window->SendPointer(drag);
        drag.scroll_time_ms_ += 16;
        drag.scroll_begin_ = false;
        window->SendPointer(drag);
        release.scroll_time_ms_ = time + 20;
    };
    contact(40, 600);
    window->SendPointer(release);
    const auto pair  = std::make_shared<ElementGroup>();
    const auto right = std::make_shared<ListView>();
    Require(
        list->IsScrollAnimating() && host->SetRoot(pair) && !list->IsScrollAnimating(),
        "retire inertia held by a detached root even while it is retained by the application");
    Require(
        pair->SetAttribute("flex-direction", "row") && list->SetAttribute("width", "50%") &&
            right->SetAttribute("width", "50%") &&
            right->SetItems(
                50000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {}) &&
            pair->AddChild(list) && pair->AddChild(right),
        "host sibling scroll targets for gesture transfer");
    host->Draw(*surface->getCanvas(), {320, 240, 1});
    contact(40, 700);
    window->SendPointer(release);
    Require(list->IsScrollAnimating(), "start inertia on the first list");
    const auto stopped = list->GetScrollOffset();
    contact(200, 740);
    window->SendPointer(release);
    Require(
        !list->IsScrollAnimating() && list->GetScrollOffset() == stopped &&
            right->GetScrollOffset() == 32 && right->IsScrollAnimating(),
        "let new contact on another list stop the old motion immediately");
    right->SetEnabled(false);
    Require(!right->IsScrollAnimating(), "retire motion when its view is disabled");
    right->SetEnabled(true);

    contact(40, 800);
    Require(
        pair->RemoveChild(*list) == list && pair->InsertChild(0, list), "reattach the same list");
    host->Draw(*surface->getCanvas(), {320, 240, 1});
    window->SendPointer(release);
    Require(!list->IsScrollAnimating(), "discard a release from before the subtree was detached");
    contact(40, 880);
    window->SendPointer(release);
    Require(list->IsScrollAnimating(), "start fresh motion in the reattached list");
    list->SetVisible(false);
    Require(!list->IsScrollAnimating(), "stop motion immediately when its branch is hidden");
}

/**
 * @brief Keep system-managed momentum in the accepting viewport across pointer and tree changes.
 */
void CheckNativeScrollRouting() {
    using Phase       = PointerEvent::ScrollPhase;
    using Source      = PointerEvent::ScrollSource;
    const auto root   = std::make_shared<ElementGroup>();
    const auto left   = std::make_shared<ListView>();
    const auto right  = std::make_shared<ListView>();
    const auto window = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    const auto host   = ElementHost::Attach(window, root);
    const auto raster = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && raster && root->SetAttribute("flex-direction", "row"), "create two viewports");
    for (const auto& list : {left, right}) {
        Require(
            list->SetAttribute("width", "50%") && root->AddChild(list) &&
                list->SetItems(
                    50000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {}),
            "attach a virtualized scroll target");
    }
    const auto draw = [&] { host->Draw(*raster->getCanvas(), {320, 240, 1}); };
    draw();
    const auto send = [&](Source source, Phase phase, float x, float dy) {
        window->SendPointer(
            {.type_          = PointerEvent::Type::SCROLL,
             .x_             = x,
             .y_             = 40,
             .scroll_y_      = dy,
             .scroll_source_ = source,
             .scroll_phase_  = phase});
    };
    send(Source::WHEEL_FRACTION, Phase::NONE, 40, 24);
    Require(left->IsScrollAnimating(), "start a high-resolution wheel segment");
    send(Source::PRECISE, Phase::BEGAN, 40, 0);
    Require(!left->IsScrollAnimating(), "new contact interrupts the old wheel before any travel");
    send(Source::PRECISE, Phase::CHANGED, 40, 18);
    window->SendPointerLeave();
    send(Source::PRECISE, Phase::ENDED, 40, 0);
    Require(!window->IsPointerInside(), "contact end cannot undo a native leave");

    int  routed          = 0;
    int  scrollChanges   = 0;
    bool prevent         = true;
    bool replaceReceiver = false;
    left->AddEventListener("scroll-changed", EventPhase::TARGET, [&](ViewEvent&) {
        ++scrollChanges;
    });
    root->AddEventListener("scroll", EventPhase::CAPTURE, [&](ViewEvent& event) {
        const auto& pointer = std::get<PointerEvent>(event.GetValue());
        if (pointer.scroll_source_ == Source::MOMENTUM) {
            Require(&event.GetTarget() == left.get(), "keep the original momentum receiver");
            ++routed;
            if (prevent) {
                event.PreventDefault();
            }
            if (replaceReceiver) {
                Require(
                    root->RemoveChild(*left) == left && root->InsertChild(0, left),
                    "detach and reattach the receiver during event capture");
            }
        }
    });
    send(Source::MOMENTUM, Phase::BEGAN, 200, 8);
    Require(routed == 1 && left->GetScrollOffset() == 18, "honor DOM cancellation during momentum");
    prevent = false;
    send(Source::MOMENTUM, Phase::CHANGED, 200, 8);
    send(Source::MOMENTUM, Phase::ENDED, 200, 2);
    send(Source::MOMENTUM, Phase::CHANGED, 200, 8);
    Require(!window->IsPointerInside(), "delayed momentum does not synthesize pointer entry");
    Require(routed == 3 && left->GetScrollOffset() == 18 && left->IsScrollAnimating() &&
                scrollChanges == 0,
            "queue accepted momentum packets without moving or rebinding rows before the frame");
    draw();
    Require(
        left->GetScrollOffset() == 28 && right->GetScrollOffset() == 0 && scrollChanges == 1 &&
            !left->IsScrollAnimating(),
        "apply the full momentum distance once and ignore a late packet");

    send(Source::PRECISE, Phase::BEGAN, 40, 4);
    replaceReceiver = true;
    send(Source::MOMENTUM, Phase::BEGAN, 200, 8);
    replaceReceiver = false;
    draw();
    send(Source::MOMENTUM, Phase::CHANGED, 200, 8);
    Require(
        routed == 4 && left->GetScrollOffset() == 32 && right->GetScrollOffset() == 0,
        "discard default motion and late input after replacing the event path");
    send(Source::WHEEL_FRACTION, Phase::NONE, 40, 24);
    window->SendPointer({PointerEvent::Type::DOWN, 200, 40});
    Require(
        !left->IsScrollAnimating() && left->GetScrollOffset() == 32,
        "a press in another viewport cancels the pending wheel travel");

    send(Source::PRECISE, Phase::BEGAN, 40, 4);
    send(Source::MOMENTUM, Phase::BEGAN, 200, 8);
    send(Source::MOMENTUM, Phase::ENDED, 200, 0);
    window->SendPointer({PointerEvent::Type::DOWN, 200, 40});
    draw();
    Require(!left->IsScrollAnimating() && left->GetScrollOffset() == 36,
            "a new press interrupts a final system delta queued for the next frame");
}

/**
 * @brief Verify visible Skia tiles reuse recording and update after descendant invalidation.
 */
void CheckTileCache() {
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(520, 128));
    Require(static_cast<bool>(surface), "allocate tile test surface");
    ElementGroup root;
    auto         child = std::make_shared<CanvasView>();
    int          draws = 0;
    child->SetDrawHandler([&](SkCanvas& canvas, const SkRect&) {
        ++draws;
        canvas.drawColor(SK_ColorRED);
    });
    Require(
        root.SetAttribute("tile-cache", "true") && child->SetAttribute("height", "100%") &&
            root.AddChild(child),
        "opt into tiled drawing for a view subtree");
    root.Layout(SkSize::Make(520, 128));
    auto& canvas = *surface->getCanvas();
    {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipRect(SkRect::MakeWH(32, 128));
        root.Paint(canvas);
    }
    root.Paint(canvas);
    SkPixmap pixels;
    Require(
        draws == 1 && surface->peekPixels(&pixels) && pixels.getColor(510, 20) == SK_ColorRED,
        "rasterize newly visible tiles from the retained recording");
    child->SetDrawHandler([&](SkCanvas& canvas, const SkRect&) {
        ++draws;
        canvas.drawColor(SK_ColorBLUE);
    });
    root.Paint(canvas);
    Require(
        draws == 2 && pixels.getColor(510, 20) == SK_ColorBLUE,
        "invalidate ancestor tiles after a child drawing change");
    Require(
        CheckTileDamageAndScale(canvas),
        "raster tile damage and fractional scale match direct pixels");
    root.SetVisible(false);
    Require(!root.ReleaseTileCaches(), "hide retires the cached subtree");
    root.SetVisible(true);
    root.Layout({520, 128});
    root.Paint(canvas);
    Require(root.ReleaseTileCaches() == 520 * 128 * 4 && pixels.getColor(510, 20) == SK_ColorBLUE,
            "show reconstructs the backing without disabling caching");
    Detail::TileCache large;
    canvas.scale(2, 2);
    Require(
        large.Draw(
            canvas,
            SkRect::MakeWH(1920, 1080),
            1,
            [](SkCanvas& recording, std::span<const SkRect>) {
                recording.drawColor(SK_ColorGREEN);
            }) &&
            pixels.getColor(510, 20) == SK_ColorGREEN,
        "rasterize the visible portion of a 3840 by 2160 physical tile grid");
}

/**
 * @brief Check retained CanvasView content, localized invalidation and physical allocation.
 * @param destination Canvas providing the CPU or GPU backend under test.
 */
void CheckCanvasLayer(SkCanvas& destination) {
    const auto target = destination.makeSurface(SkImageInfo::MakeN32Premul(64, 48));
    auto child = std::make_shared<CanvasView>();
    ElementGroup root;
    Require(target && root.SetAttribute("tile-cache", "true") &&
                child->SetAttribute("width", "24") && child->SetAttribute("height", "16") &&
                root.AddChild(child),
            "create the offscreen CanvasView under a tile cache");
    root.Layout(SkSize::Make(32, 24));

    int draws = 0;
    auto fill = SK_ColorRED;
    SkISize buffer{};
    float density = 0;
    child->SetPaintCallback([&](SkCanvas* paint) {
        ++draws;
        Require(paint && paint != target->getCanvas() &&
                    paint->recordingContext() == destination.recordingContext(),
                "expose the independent layer on the same rendering backend");
        buffer  = paint->getBaseLayerSize();
        density = paint->getLocalToDeviceAs3x3().getScaleX();
        const auto metrics = child->GetCanvasMetrics();
        Require(metrics.logical_size_ == SkSize::Make(24, 16) &&
                    metrics.physical_size_ == buffer &&
                    metrics.pixel_ratio_ == SkSize::Make(density, density),
                "report the same CanvasView metrics used to allocate the active surface");
        paint->drawColor(fill, SkBlendMode::kSrc);
    });
    const auto draw = [&](float scale) {
        auto& canvas = *target->getCanvas();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clear(SK_ColorTRANSPARENT);
        canvas.scale(scale, scale);
        root.Paint(canvas);
    };
    const auto pixel = [&](int x, int y) {
        std::uint32_t color = 0;
        const SkPixmap point(SkImageInfo::MakeN32Premul(1, 1), &color, sizeof(color));
        Require(target->readPixels(point, x, y), "inspect a test pixel on the composited layer");
        return point.getColor(0, 0);
    };
    draw(1);
    draw(1);
    Require(draws == 1 && density == 1 && buffer == SkISize::Make(24, 16) &&
                pixel(20, 12) == SK_ColorRED,
            "reuse the cached canvas on unchanged frames");
    fill = SK_ColorGREEN;
    child->RequestDraw(SkRect::MakeXYWH(4, 4, 6, 5));
    draw(1);
    Require(draws == 2 && pixel(6, 6) == SK_ColorGREEN && pixel(20, 12) == SK_ColorRED,
            "retain pixels outside the offscreen layer's logical damage");
    draw(2);
    Require(draws == 3 && density == 2 && buffer == SkISize::Make(48, 32) &&
                pixel(40, 24) == SK_ColorGREEN && pixel(49, 24) == SK_ColorTRANSPARENT,
            "recreate the layer at 2x and composite it at the same logical size");
    draw(1.25f);
    Require(draws == 4 && density == 1.25f && buffer == SkISize::Make(30, 20) &&
                pixel(28, 18) == SK_ColorGREEN && pixel(31, 18) == SK_ColorTRANSPARENT,
            "allocate and composite the canvas at a fractional device scale");
    Require(child->IsLayerCachingEnabled() && !child->SetAttribute("layer-cache", "unknown") &&
                child->SetAttribute("layer-cache", "false") && !child->IsLayerCachingEnabled(),
            "opt into shared parent tiles through the canvas attribute");
    int directDraws = 0;
    child->SetPaintCallback([&](SkCanvas* paint) {
        ++directDraws;
        paint->scale(2, 2);
        const auto metrics = child->GetCanvasMetrics();
        Require(metrics.physical_size_ == SkISize::Make(30, 20) &&
                    metrics.pixel_ratio_ == SkSize::Make(1.25f, 1.25f),
                "preserve device metrics while painting into the parent tile recorder");
        paint->drawColor(SK_ColorBLUE);
    });
    draw(1.25f);
    draw(1.25f);
    Require(directDraws == 1 && pixel(28, 18) == SK_ColorBLUE &&
                pixel(31, 18) == SK_ColorTRANSPARENT,
            "reuse a direct canvas through the enclosing tile and preserve its clip");
    child->SetLayerCachingEnabled(true);
    draw(1.25f);
    Require(directDraws == 2 && pixel(28, 18) == SK_ColorBLUE,
            "restore independent backing after a direct canvas was recorded");
}

/**
 * @brief Validate immediate recording, explicit invalidation and board cache modes.
 * @param destination CPU or GPU surface provider.
 */
void CheckCanvasBoard(SkCanvas& destination) {
    constexpr auto kWidth  = 24.f;
    constexpr auto kHeight = 16.f;
    const auto area = SkRect::MakeWH(kWidth, kHeight);
    const auto mark = SkRect::MakeXYWH(4, 4, 6, 5);
    auto board = std::make_shared<CanvasBoard>();
    int recordings = 0;
    Require(board->Draw(area, [&](SkCanvas* canvas) {
                ++recordings;
                canvas->drawColor(SK_ColorRED);
            }) && recordings == 1,
            "record board content immediately before layout or attachment");
    ElementGroup root;
    Require(root.SetAttribute("tile-cache", "true") &&
                board->SetSize(SkSize::Make(kWidth, kHeight)) && root.AddChild(board),
            "put the active board into the tiled scene");
    root.Layout(SkSize::Make(32, 24));
    const auto surface = destination.makeSurface(SkImageInfo::MakeN32Premul(64, 48));
    Require(static_cast<bool>(surface), "create the board verification target");
    const auto present = [&](float scale) {
        auto& canvas = *surface->getCanvas();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clear(SK_ColorTRANSPARENT);
        canvas.scale(scale, scale);
        root.Paint(canvas);
    };
    const auto pixel = [&](int x, int y) {
        std::uint32_t color = 0;
        const SkPixmap point(SkImageInfo::MakeN32Premul(1, 1), &color, sizeof(color));
        Require(surface->readPixels(point, x, y), "check the presented CanvasBoard pixels");
        return point.getColor(0, 0);
    };
    present(1);
    present(1);
    Require(board->IsLayerCachingEnabled() && pixel(6, 6) == SK_ColorRED && recordings == 1,
            "retain the initial picture across unchanged frames");
    root.SetTileCaching(false);
    Require(board->Draw(mark, [&](SkCanvas* canvas) {
                ++recordings;
                present(1);
                Require(pixel(6, 6) == SK_ColorRED,
                        "a nested paint uses the last committed content during recording");
                canvas->drawColor(SK_ColorGREEN);
            }) && recordings == 2,
            "append and register damage without waiting for a paint callback");
    root.SetTileCaching(true);
    present(1);
    Require(pixel(6, 6) == SK_ColorGREEN && pixel(20, 12) == SK_ColorRED,
            "preserve previous batches outside the appended damage");
    present(2);
    Require(pixel(12, 12) == SK_ColorGREEN && pixel(40, 24) == SK_ColorRED && recordings == 2,
            "rebuild the DPI-dependent layer from the same pictures");
    Require(board->SetAttribute("layer-cache", "false") && !board->IsLayerCachingEnabled(),
            "disable the board's layer using an XML-compatible attribute");
    present(2);
    Require(pixel(12, 12) == SK_ColorGREEN && pixel(40, 24) == SK_ColorRED,
            "replay the same commands directly when the intermediate cache is disabled");
    Require(board->Replace(mark, [](SkCanvas* canvas) { canvas->drawColor(SK_ColorBLUE); }),
            "replace the complete content even with a smaller recording clip");
    present(1);
    Require(pixel(6, 6) == SK_ColorBLUE && pixel(20, 12) == SK_ColorTRANSPARENT,
            "invalidate the old viewport when replacing the command stream");
    board->SetLayerCachingEnabled(true);
    present(1.25f);
    Require(pixel(7, 7) == SK_ColorBLUE && pixel(25, 15) == SK_ColorTRANSPARENT,
            "rebuild the cache without restoring discarded batches");
    Require(board->Clear(), "clear the retained drawing");
    present(1);
    Require(pixel(6, 6) == SK_ColorTRANSPARENT, "remove cached pixels on the next paint");
}

/**
 * @brief Query both view types before paint and after a native DPI update.
 */
void CheckCanvasMetrics() {
    const auto window = std::make_shared<TestWindow>();
    const auto root = std::make_shared<ElementGroup>();
    const auto canvas = std::make_shared<CanvasView>();
    const auto board = std::make_shared<CanvasBoard>();
    Require(canvas->SetSize(SkSize::Make(20, 12)) && board->SetSize(SkSize::Make(20, 12)) &&
                root->AddChild(canvas) && root->AddChild(board),
            "arrange both canvases without drawing");
    const auto host = ElementHost::Attach(window, root);
    Require(static_cast<bool>(host), "provide the canvases with window DPI metrics");
    root->Layout(SkSize::Make(64, 48));
    window->SetTestGeometry({.pixel_width_ = 96, .pixel_height_ = 72, .scale_ = 1.5f});
    for (const auto metrics : {canvas->GetCanvasMetrics(), board->GetCanvasMetrics()}) {
        Require(metrics.logical_size_ == SkSize::Make(20, 12) &&
                    metrics.physical_size_ == SkISize::Make(30, 18) &&
                    metrics.pixel_ratio_ == SkSize::Make(1.5f, 1.5f),
                "read actual window density before issuing the next draw");
    }
    Require(board->SetAttribute("transform", "scale(2, 1)"), "apply an anisotropic board transform");
    const auto metrics = board->GetCanvasMetrics();
    Require(metrics.physical_size_ == SkISize::Make(60, 18) &&
                metrics.pixel_ratio_ == SkSize::Make(3, 1.5f),
            "account for different physical pixel ratios along each view axis");
    Require(root->SetAttribute("transform", "scale(2)"), "scale the parent view");
    board->SetVisible(false);
    const auto hidden = board->GetCanvasMetrics();
    Require(hidden.physical_size_ == SkISize::Make(120, 36) &&
                hidden.pixel_ratio_ == SkSize::Make(6, 3),
            "prepare physical render parameters while the transformed board is hidden");
}

/**
 * @brief Verify hover uses the configured button fill and press remains immediate.
 */
void CheckButtonHoverFromBaseFill() {
    std::string error;
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex>
             <Button id="button" width="72" height="32" button-color="#274A68"
                     hover-background="#658CB0" pressed-color="#203747" transition="100ms ease-out" />
           </Flex>)",
        {},
        error));
    const auto button = root ? std::dynamic_pointer_cast<Button>(root->FindViewById("button"))
                             : nullptr;
    const auto window = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    const auto host = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 80));
    Require(button && host && surface, "attach a button with an implicit normal fill");
    auto& canvas = *surface->getCanvas();
    host->Draw(canvas, {120, 80, 1, 0});
    const auto pixel = [&] {
        canvas.clear(SK_ColorWHITE);
        root->Paint(canvas);
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "sample the current button paint");
        return pixels.getColor(35, 16);
    };
    int clicks = 0;
    button->SetOnClick([&] { ++clicks; });
    window->SendPointer({PointerEvent::Type::MOVE, 35, 16});
    Require(button->GetState() == ElementState::HOVER && pixel() == 0xff274a68,
            "start easing from the button's custom solid fill");
    window->SendPointer({PointerEvent::Type::DOWN, 35, 16});
    Require(pixel() == 0xff203747, "display the pressed fill without waiting for the hover animation");
    window->SendPointer({PointerEvent::Type::UP, 35, 16});
    Require(clicks == 1, "activate a button while hover feedback is still in flight");
    window->SetTestReducedMotion(true);
    Require(button->SetAttribute("focus-border-color", "#123456") &&
                button->SetAttribute("error-border-color", "#ED1133") &&
                button->SetAttribute("state-error", "true") &&
                button->SetAttribute("state-selected", "true") &&
                button->SetAttribute("loading-opacity", "0.65") &&
                button->SetAttribute("state-loading", "true") &&
                button->GetStates().Has(ElementState::HOVER) &&
                button->GetStates().Has(ElementState::FOCUS) &&
                button->GetStates().Has(ElementState::ERROR_STATE) &&
                button->GetStates().Has(ElementState::SELECTED) && button->GetOpacity() == .65f,
            "combine visual flags while keeping hover and keyboard focus");
    Require(button->SetAttribute("state-loading", "false") &&
                button->SetAttribute("state-error", "false") && pixel() == 0xff658cb0,
            "retain hover fill while the focus style overrides only the border");
    window->SendPointer({PointerEvent::Type::DOWN, 90, 55});
    window->SendPointer({PointerEvent::Type::UP, 90, 55});
    window->SendPointer({PointerEvent::Type::MOVE, 35, 16});
    Require(pixel() == 0xff658cb0, "show the exact hover target when reduced motion is enabled");
}

/**
 * @brief Check native focus colors retire from cached tiles without discarding the editing target.
 */
void CheckTiledFocusAppearance() {
    std::string error;
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex tile-cache="true" background="#FFFFFF">
             <TextField id="input" position="absolute" left="8" top="8" width="88" height="26"
                        text="Draft" background="#FFFFFF" border-color="#334455" border-width="1"
                        accent-color="#B41032" outline-width="1" />
             <Button id="button" position="absolute" left="8" top="44" width="72" height="26"
                     button-color="#253044" border-color="#334455" border-width="1"
                     focus-border-color="#B41032" />
           </Flex>)",
        {},
        error));
    const auto input = root ? root->FindViewById("input") : nullptr;
    const auto button = root ? root->FindViewById("button") : nullptr;
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 80));
    Require(input && button && host && surface, "attach the cached focus fixture");
    const auto pixel = [&](int y) {
        surface->getCanvas()->clear(SK_ColorWHITE);
        host->Draw(*surface->getCanvas(), {120, 80, 1, 0});
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "sample the retained control outline");
        return pixels.getColor(45, y);
    };
    Require(pixel(8) == 0xff334455 && input->RequestFocus() && pixel(8) == 0xffb41032,
            "show the active field outline in a retained tile");
    window->SendKeyboardFocus(false);
    Require(input->GetState() == ElementState::FOCUS && pixel(8) == 0xff334455,
            "retire the active field outline while preserving logical focus");
    window->SendKeyboardFocus(true);
    Require(pixel(8) == 0xffb41032 && host->OnTextInput(MakeTextCommand(TextCommand::TAB)) &&
                button->GetState() == ElementState::FOCUS && pixel(44) == 0xffb41032,
            "restore the field outline and continue keyboard navigation");
    Require(button->SetAttribute("pressed-border-color", "#178844"), "configure pressed outline");
    host->OnPointer({PointerEvent::Type::DOWN, 45, 50});
    Require(button->GetState() == ElementState::PRESSED && pixel(44) == 0xff178844,
            "paint a pressed outline above the active focus style");
    host->OnPointer({PointerEvent::Type::MOVE, 119, 79});
    Require(button->GetState() != ElementState::PRESSED, "disarm outside capture");
    host->OnPointer({PointerEvent::Type::MOVE, 45, 50});
    Require(button->GetState() == ElementState::PRESSED, "rearm on pointer return");
    host->OnPointer({PointerEvent::Type::CANCEL});
    Require(button->GetState() == ElementState::FOCUS, "restore focus after cancellation");
    window->SendKeyboardFocus(false);
    Require(button->GetState() == ElementState::FOCUS && pixel(44) == 0xff334455,
            "retire a themed focus border on the same cached path");
}

/**
 * @brief Check live backdrop sampling, rounded coverage and isolation from tile recordings.
 * @param canvas CPU or GPU destination at least 120 by 84 physical pixels.
 */
void CheckBackdropBlur(SkCanvas& canvas) {
    std::string error;
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex tile-cache="true" background="#000000">
             <View id="source" position="absolute" left="60" top="0"
                   width="60" height="84" background="#FFFFFF" />
             <Flex id="panel" position="absolute" left="24" top="12" width="72" height="60"
                   corner-radius="12" backdrop-blur="8">
               <View position="absolute" left="17" top="17"
                     width="10" height="10" background="#00FF00" />
             </Flex>
           </Flex>)",
        {},
        error));
    Require(static_cast<bool>(root), error);
    const auto source = root->FindViewById("source");
    const auto panel  = root->FindViewById("panel");
    Require(source && panel && panel->GetBackdropBlur() == 8 &&
                !panel->SetAttribute("backdrop-blur", "-1") && !panel->SetBackdropBlur(65) &&
                panel->GetBackdropBlur() == 8,
            "validate the backdrop blur standard deviation");
    root->Layout(SkSize::Make(120, 84));
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.resetMatrix();
    const auto draw = [&] {
        canvas.clear(SK_ColorTRANSPARENT);
        root->Paint(canvas);
    };
    const auto pixel = [&](int x, int y) {
        std::uint32_t color = 0;
        const SkPixmap reading(SkImageInfo::MakeN32Premul(1, 1), &color, sizeof(color));
        Require(canvas.readPixels(reading, x, y), "sample the test surface");
        return reading.getColor(0, 0);
    };
    draw();
    const auto blurred = pixel(59, 46);
    Require(SkColorGetR(blurred) > 40 && SkColorGetR(blurred) < 210 &&
                SkColorGetR(blurred) == SkColorGetB(blurred) &&
                pixel(25, 13) == SK_ColorBLACK && pixel(45, 34) == SK_ColorGREEN,
            "blur the sibling across a rounded backdrop without blurring foreground children");
    source->SetBackground(SK_ColorBLUE);
    draw();
    const auto updated = pixel(59, 46);
    Require(SkColorGetR(updated) == 0 && SkColorGetB(updated) > 40,
            "sample newly painted pixels beneath an otherwise unchanged backdrop");
    panel->SetVisible(false);
    root->Layout(SkSize::Make(120, 84));
    draw();
    Require(pixel(59, 46) == SK_ColorBLACK, "hide the filtered pixels with their panel");
    panel->SetVisible(true);
    root->Layout(SkSize::Make(120, 84));
    draw();
    Require(pixel(59, 46) == updated, "restore live backdrop sampling when the panel is shown");
    Require(panel->SetAttribute("backdrop-blur", "none"), "clear an existing backdrop filter");
    draw();
    Require(pixel(59, 46) == SK_ColorBLACK, "return to direct color when the filter is cleared");
    Require(panel->SetBackdropBlur(8) && root->RemoveChild(*panel) == panel,
            "detach a subtree carrying a backdrop");
    draw();
    Require(pixel(59, 46) == SK_ColorBLACK, "resume tile caching after detaching the backdrop");
}

/**
 * @brief Verify asymmetric corners clip foreground pixels and picking in the same places.
 */
void CheckIndependentCorners() {
    std::string error;
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex background="#FFFFFF">
             <Flex id="panel" width="72" height="48" corner-radii="16 0 12 0" clip-to-outline="true">
               <View id="media" width="100%" height="100%" background="#FF0000" />
             </Flex>
           </Flex>)",
        {},
        error));
    Require(static_cast<bool>(root), error);
    const auto panel = root->FindViewById("panel");
    const auto media = root->FindViewById("media");
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(100, 80));
    Require(panel && media && host && surface, "attach the asymmetric rounded fixture");
    host->Draw(*surface->getCanvas(), {100, 80, 1, 0});
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels) && pixels.getColor(1, 1) == SK_ColorWHITE &&
                pixels.getColor(70, 1) == SK_ColorRED && pixels.getColor(70, 46) == SK_ColorWHITE &&
                pixels.getColor(1, 46) == SK_ColorRED,
            "paint two square corners alongside two independently rounded corners");
    Require(window->PickElement({1, 1}) == root && window->PickElement({70, 1}) == media &&
                window->PickElement({70, 46}) == root && window->PickElement({1, 46}) == media,
            "use the same outline for clip and pointer geometry");
    Require(!panel->SetAttribute("corner-radii", "16 0 -1 0") &&
                window->PickElement({1, 1}) == root && panel->SetCornerRadius(0) &&
                window->PickElement({1, 1}) == media,
            "reject invalid corners and clear asymmetric behavior when restoring a uniform radius");
}

/**
 * @brief Verify CSS cursor inheritance, control defaults and image fallback on hit targets.
 */
void CheckCursorStyles() {
    auto        window = std::make_shared<TestWindow>();
    std::string error;
    auto        root = BuildLayoutXml(
        R"(<Flex cursor="pointer">
             <Label text="Inherited" height="30"/>
             <TextField height="40"/>
             <View cursor="url('missing.png') 4 4, crosshair" height="30"/>
           </Flex>)",
        {},
        error);
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && surface, "attach pointer style fixture");
    host->Draw(*surface->getCanvas(), {320, 240, 1, 0});
    window->SendPointer({PointerEvent::Type::MOVE, 20, 15});
    Require(
        window->GetCursor().shape_ == CursorKind::POINTER, "inherit cursor across passive labels");
    window->SendPointer({PointerEvent::Type::MOVE, 20, 40});
    Require(
        window->GetCursor().shape_ == CursorKind::TEXT, "choose native text cursor over editor");
    auto group = std::dynamic_pointer_cast<ElementGroup>(root);
    Require(
        group && group->GetChildren()[1]->SetAttribute("cursor", "inherit") &&
            window->GetCursor().shape_ == CursorKind::POINTER,
        "recompute an explicit inherited style without moving the pointer");
    window->SendPointer({PointerEvent::Type::MOVE, 20, 80});
    Require(
        window->GetCursor().shape_ == CursorKind::CROSSHAIR &&
            !ParseCursorStyle("url(x.png) 1, pointer"),
        "use the keyword for a missing image and reject malformed hotspots");
}

/**
 * @brief Exercise localized XML properties, fallback, interpolation and right-to-left layout.
 */
void CheckLocalizedLayout() {
    std::string error;
    const auto  strings = StringCatalog::Parse(
        R"(<Strings fallback="zh-CN">
             <Locale id="zh-CN" direction="ltr"><String id="send" value="发送"/></Locale>
             <Locale id="en" direction="ltr">
               <String id="total" value="{count} items for ${price:.2f} {{tax included}}"/>
             </Locale>
             <Locale id="ar" direction="rtl"><String id="send" value="إرسال"/></Locale>
           </Strings>)",
        error);
    Require(strings.has_value(), "load a three-language resource catalog");
    const LocalizationManager::Arguments values{
        {"count", std::int64_t{3}},
        {"price",            19.9}
    };
    auto& localization = LocalizationManager::GetInstance();
    localization.Configure(*strings, "en-GB");
    Require(
        localization.Format("total", values) == "3 items for $19.90 {tax included}" &&
            localization.Format("send") == "发送" && !localization.Format("total"),
        "resolve locale fallbacks and substitute named values without losing formatting");
    LayoutOptions options;
    localization.Configure(*strings, "ar-EG");
    const auto layout = BuildLayoutXml(
        R"(<Flex flex-direction="row"><Label text="@string/send" width="50"/><Element width="50"/></Flex>)",
        options,
        error);
    Require(static_cast<bool>(layout), "build the language-selected layout");
    layout->Layout(SkSize::Make(200, 100));
    const auto group = std::dynamic_pointer_cast<ElementGroup>(layout);
    Require(static_cast<bool>(group), "localized layout root is a view group");
    const auto label = std::dynamic_pointer_cast<Label>(group->GetChildren().front());
    Require(
        label && label->GetText() == "إرسال" && label->GetBounds().left() == 150,
        "apply Arabic text and mirror the Yoga row");
    localization.Configure(*strings, "en-AU");
    options.string_arguments_ = &values;
    const auto templated      = BuildLayoutXml(R"(<Label text="@string/total"/>)", options, error);
    Require(
        templated && std::dynamic_pointer_cast<Label>(templated)->GetText() ==
                         "3 items for $19.90 {tax included}",
        "fill XML templates at startup");
    TextField editor;
    Require(
        editor.SetLocalizedAttribute("text", "send") && editor.GetText() == "发送" &&
            !editor.SetLocalizedAttribute("text", "missing") && editor.GetText() == "发送",
        "resolve C++ view attributes through the same singleton and keep the previous text on "
        "error");
    Require(
        editor.SetAttribute("text", "@string/send") && editor.GetText() == "@string/send",
        "preserve literal editor content");
    const std::array missingFiles{std::filesystem::path{}};
    Require(
        !localization.LoadFiles(missingFiles, "ar", "zh-CN", error) &&
            localization.Format("send") == "发送",
        "keep the active language after a resource reload fails");
    localization.Configure({}, {});
}

/**
 * @brief Verify playback against deterministic timestamps, including skipped display frames.
 */
void CheckAnimationTimeline() {
    using namespace std::chrono_literals;
    const auto             origin = Window::Clock::time_point{};
    const AnimationOptions options{
        .duration_   = 200ms,
        .delay_      = 100ms,
        .easing_     = Easing{},
        .iterations_ = 2,
        .alternate_  = true};
    Detail::AnimationTimeline track(options, origin);
    const auto equal = [&](std::chrono::milliseconds time, double expected, bool final = false) {
        const auto sample = track.Sample(origin + time, true);
        return sample && std::abs(sample->progress_ - expected) < 1e-12 && sample->final_ == final;
    };
    Require(
        !track.Sample(origin + 99ms, true) && equal(100ms, 0) && equal(150ms, .25) &&
            equal(300ms, 1) && equal(350ms, .75) && equal(800ms, 0, true),
        "sample delay, forward and reverse traversal without replaying missed frames");
    Require(
        track.Pause(origin + 40ms) && !track.Pause(origin + 500ms) &&
            !track.Sample(origin + 900ms, true) && !track.Sample(origin + 900ms, false) &&
            track.Resume(origin + 1040ms) && !track.Resume(origin + 1050ms) &&
            !track.Sample(origin + 1099ms, true) && equal(1150ms, .25),
        "keep the unexpired delay when pausing before the first frame");
    Require(
        track.Pause(origin + 1180ms) && track.Resume(origin + 2180ms) && equal(2200ms, .5) &&
            equal(2500ms, 0, true),
        "exclude paused time from traversal progress");
    Require(
        track.Pause(origin + 2250ms) && track.Seek(350ms, origin + 2300ms) == .25 &&
            !track.Sample(origin + 2500ms, true) && track.Resume(origin + 2600ms) &&
            equal(2625ms, .125) && equal(2650ms, 0, true),
        "seek into the reverse traversal and keep its position while paused");
    Require(
        track.Restart(origin + 3000ms) == 0 && !track.Sample(origin + 3099ms, true) &&
            equal(3100ms, 0) && equal(3150ms, .25),
        "restore the original delay and first traversal when restarting");

    auto indefinite        = options;
    indefinite.iterations_ = 0;
    indefinite.reversed_   = true;
    Detail::AnimationTimeline loop(indefinite, origin);
    const auto                fallback = loop.Sample(origin, false);
    const auto                skipped  = loop.Sample(origin + 1050ms, true);
    Require(
        fallback && fallback->final_ && fallback->progress_ == 0 && skipped && !skipped->final_ &&
            std::abs(skipped->progress_ - .25) < 1e-12 && loop.Finish(origin + 350ms) == 1,
        "finish an indefinite track at the current direction and settle without a display clock");
    Require(
        !loop.Seek(std::chrono::milliseconds::max(), origin) && loop.Seek(-1ms, origin) == 1 &&
            loop.Restart(origin) == 1,
        "bound the clock range of indefinite tracks and preserve their initial direction");
    Require(
        !Detail::AnimationTimeline::IsValid({.duration_ = 0ms}) &&
            !Detail::AnimationTimeline::IsValid({.duration_ = 25h}) &&
            !Detail::AnimationTimeline::IsValid({.delay_ = -1ms}),
        "reject invalid durations and delays before scheduling");
}

/**
 * @brief Verify easing, cancellation and opacity compositing without a native display clock.
 */
void CheckViewAnimations() {
    using namespace std::chrono_literals;
    Require(
        Easing{}.Evaluate(0.4) == 0.4 && Easing::EaseOut().Evaluate(0.5) > 0.5 &&
            !Easing::CubicBezier(1.1, 0, 0.8, 1),
        "evaluate named easing and reject an invalid time axis");
    const auto spring   = Easing::Spring(.55, 2);
    const auto critical = Easing::Spring(1, 2);
    Require(
        spring && critical && !Easing::Spring(1.1, 2) && !Easing::Spring(.5, 0) &&
            spring->Evaluate(0) == 0 && spring->Evaluate(1) == 1 && spring->Evaluate(.30) > 1 &&
            critical->Evaluate(.30) < 1 && std::abs(spring->Evaluate(.00001)) < 1e-7 &&
            std::abs(spring->Evaluate(.99999) - 1) < 1e-7,
        "offer controllable spring overshoot with zero endpoint velocity");
    double weight = 0;
    const auto responsive = Easing::InteractiveSpring();
    const auto initial = responsive.Evaluate(.00001, &weight);
    Require(responsive.IsSpring() && initial < 1e-7 && std::abs(weight / .00001 - 1) < .001,
            "add the original velocity at the start of an interrupted spring");
    const auto final = responsive.Evaluate(.99999, &weight);
    Require(std::abs(final - 1) < 1e-7 && std::abs(weight) < 1e-8,
            "settle position and velocity at the exact end of a spring");
    const SkMatrix                    start = SkMatrix::RotateDeg(170);
    const SkMatrix                    end   = SkMatrix::RotateDeg(-170);
    const Detail::AffineInterpolation turn(start, end);
    const auto                        halfway = turn.Sample(.5).mapPoint({1, 0});
    Require(
        std::abs(halfway.x() + 1) < .001f && std::abs(halfway.y()) < .001f &&
            turn.Sample(0) == start && turn.Sample(1) == end,
        "rotate through the shortest arc across 180 degrees with accurate endpoints");
    const auto crossing = SkMatrix::RotateDeg(180);
    Detail::AffineInterpolation retarget(crossing, crossing);
    const auto angularVelocity = retarget.MeasureVelocity(
        SkMatrix::RotateDeg(179), SkMatrix::RotateDeg(-179), .02);
    const auto continued = retarget.Sample(0, &angularVelocity, .02).mapPoint({1, 0});
    Require(std::abs(continued.y() + .0349f) < .001f &&
                retarget.Sample(0, &angularVelocity, 0) == crossing &&
                retarget.Sample(1, &angularVelocity, 0) == crossing,
            "preserve angular motion through 180 degrees even when the destination is unchanged");
    const Detail::AffineInterpolation halfTurn(SkMatrix::I(), SkMatrix::RotateDeg(180));
    const auto                        quarterTurn = halfTurn.Sample(.5).mapPoint({1, 0});
    Require(
        std::abs(quarterTurn.x()) < .001f && std::abs(std::abs(quarterTurn.y()) - 1) < .001f,
        "keep unit scale through an animated half turn");
    const Detail::AffineInterpolation collapse(SkMatrix::I(), SkMatrix::Scale(0, 1));
    Require(
        collapse.Sample(.5) == SkMatrix::Scale(.5, 1),
        "interpolate through a singular endpoint without an invalid matrix");
    auto window  = std::make_shared<TestWindow>();
    auto view    = std::make_shared<Element>();
    auto host    = ElementHost::Attach(window, view);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(80, 60));
    Require(host && surface, "host an animatable view");
    view->SetBackground(SK_ColorRED);
    const auto canceled = view->AnimateOpacity(0, 250ms);
    Require(canceled != 0 && view->CancelAnimation(canceled), "cancel pending animation");
    const auto replaced = view->AnimateOpacity(0, 250ms);
    const auto latest   = view->AnimateOpacity(0.75f, 100ms);
    Require(
        replaced != 0 && latest != 0 && !view->CancelAnimation(replaced) &&
            view->AnimateOpacity(0, 0ms) == 0,
        "replace a pending fade and keep it when a later request is invalid");
    const auto obsoleteMove = view->AnimateTransform(SkMatrix::Translate(10, 0), 250ms);
    const auto destination  = SkMatrix::Translate(40, 20);
    Require(
        obsoleteMove != 0 && view->AnimateTransform(destination, 100ms, *spring) != 0 &&
            !view->CancelAnimation(obsoleteMove),
        "replace a transform track without canceling the active opacity animation");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(
        view->GetOpacity() == 0.75f && view->GetTransform() == destination,
        "apply the two independent final property values without a display clock");
    Require(view->SetTransform(SkMatrix::I()), "reset the transform before compositing pixels");
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    int        updates     = 0;
    int        completions = 0;
    const auto started     = view->Animate(
        250ms,
        Easing::EaseInOut(),
        [&](Element& target, double progress) {
            ++updates;
            static_cast<void>(target.SetOpacity(static_cast<float>(progress) / 2));
        },
        [&](Element&) { ++completions; });
    Require(started != 0, "start property interpolation");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    SkPixmap pixels;
    Require(
        updates == 1 && completions == 1 && surface->peekPixels(&pixels) &&
            SkColorGetA(pixels.getColor(30, 20)) == 128,
        "composite the final opacity when native display ticks are unavailable");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(updates == 1 && completions == 1, "leave a completed track idle");

    Element::AnimationId repeating = 0;
    bool restarted = false;
    repeating = view->Animate(
        100ms, Easing{},
        [&](Element& target, double progress) {
            if (progress == 1 && !std::exchange(restarted, true)) {
                Require(target.RestartAnimation(repeating), "restart from the last step");
            }
        },
        [&](Element&) { ++completions; });
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(restarted && completions == 1, "a restarted animation survives its former endpoint");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(completions == 2, "complete the restarted animation exactly once");

    auto group = std::make_shared<ElementGroup>();
    auto passive = std::make_shared<CanvasView>();
    Require(host->SetRoot(group) && passive->SetAttribute("height", "20"),
            "prepare a canvas without an automatic frame hook");
    int passiveUpdates = 0;
    const auto step = [&](Element&, double) { ++passiveUpdates; };
    Require(passive->Animate(250ms, Easing{}, step) != 0 && group->AddChild(passive),
            "register a detached canvas animation on attachment");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 1, "advance the animation of an otherwise passive canvas");

    Require(passive->Animate(250ms, Easing{}, step) != 0 && group->RemoveChild(*passive),
            "detach a branch with a pending animation");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 1 && group->AddChild(passive), "skip the detached animation");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 1, "retire animation on detach even when the branch is reused");
    Require(passive->Animate(250ms, Easing{}, step) != 0, "explicitly start after reattachment");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 2, "advance the new track on a reattached branch");

    const auto retire = passive->Animate(250ms, Easing{}, step);
    Require(retire != 0 && passive->CancelAnimation(retire), "retire a canvas's last frame source");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 2, "leave the canceled canvas idle");

    const auto chained = passive->Animate(250ms, Easing{}, step, [&](Element& target) {
        Require(target.Animate(250ms, Easing{}, step) != 0, "queue a track during completion");
    });
    Require(chained != 0, "start a pair of chained animations in a passive branch");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 3, "defer the chained track to the next frame");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 4, "retain the frame source registered by a completion callback");

    Element::AnimationId removeNext = 0;
    const auto           first = passive->Animate(250ms, Easing{}, [&](Element& target, double) {
        Require(target.CancelAnimation(removeNext), "cancel a later track while sampling");
        ++passiveUpdates;
    });
    removeNext                 = passive->Animate(250ms, Easing{}, step);
    Require(
        first != 0 && removeNext != 0 && passive->Animate(250ms, Easing{}, step) != 0,
        "enqueue consecutive callbacks before their order changes");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(passiveUpdates == 6, "visit the next surviving track exactly once after cancellation");

    int                    settled = 0;
    const AnimationOptions playback{
        .duration_   = 250ms,
        .delay_      = 100ms,
        .easing_     = Easing{},
        .iterations_ = 2,
        .alternate_  = true};
    const auto pause = passive->AnimateOpacity(.5f, playback, [&](Element&) { ++settled; });
    Require(
        pause != 0 && passive->PauseAnimation(pause) && !passive->PauseAnimation(pause),
        "pause a pending property animation before its first sample");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(
        settled == 0 && passive->GetOpacity() == 1 && passive->FinishAnimation(pause) &&
            !passive->FinishAnimation(pause) && settled == 1 && passive->GetOpacity() == 1,
        "explicitly finish a paused round trip at its starting value exactly once");
    const auto resumed = passive->Animate(80ms, Easing{}, step);
    Require(
        resumed != 0 && passive->PauseAnimation(resumed) && passive->ResumeAnimation(resumed),
        "restore a paused branch's frame source");
    host->Draw(*surface->getCanvas(), {80, 60, 1, 0});
    Require(
        passiveUpdates == 7 && !passive->ResumeAnimation(resumed),
        "settle resumed playback on a host without a display clock");
}

/**
 * @brief Verify spring handoff between direct and grouped transform tracks at known playheads.
 */
void CheckDirectSpringRetargeting() {
    using namespace std::chrono_literals;
    const auto target = std::make_shared<Element>();
    const auto translate = [](float x) { return SkMatrix::Translate(x, 0); };
    const auto position = [&] { return target->GetTransform().getTranslateX(); };
    const AnimationOptions spring{.duration_ = 600ms, .easing_ = Easing::InteractiveSpring()};
    int completions = 0;
    const auto forward = Animate(
        *target, {.transform_ = translate(160)}, {.duration_ = 800ms, .easing_ = Easing{}},
        [&](Element&) { ++completions; });
    Require(forward.SeekProgress(.5) && position() == 80, "prepare an outgoing transform sample");
    const auto first = Animate(*target, {.transform_ = translate(0)}, spring);
    const auto second = Animate(
        *target, {.opacity_ = .5f, .transform_ = translate(-20)}, spring,
        [&](Element&) { ++completions; });
    Require(!forward && !first && position() == 80 && second.SeekProgress(.005) && position() > 80.2f,
            "preserve velocity over two consecutive retargets before the next sample");
    Require(second.Complete() && position() == -20 && target->GetOpacity() == .5f && completions == 1,
            "settle the new group and complete only the surviving callback");

    const auto keyframes = Animate(
        *target,
        {.transform_ = translate(180), .keyframes_ = {{.offset_ = .5, .transform_ = translate(80)}}},
        {.duration_ = 800ms, .easing_ = Easing{}});
    Require(keyframes.SeekProgress(.35) && std::abs(position() - 50) < .001,
            "preview an outgoing keyframe segment");
    const auto legacy = target->AnimateTransform(translate(0), spring);
    Require(legacy != 0 && !keyframes && std::abs(position() - 50) < .001 &&
                target->FinishAnimation(legacy) && position() == 0,
            "use one registry for keyframes and the component's direct transform API");

    const auto moved = Animate(*target, {.transform_ = translate(160)}, {.easing_ = Easing{}});
    Require(moved.SeekProgress(.5) && target->SetTransform(translate(40)),
            "override the transform after sampling an outgoing animation");
    const auto independent = Animate(*target, {.transform_ = translate(0)}, spring);
    Require(independent.SeekProgress(.02) && position() < 40 && independent.Cancel(),
            "start at rest when an application write supersedes the old sample");
}

/**
 * @brief Verify typed property groups and fluent timelines through normal element hosts.
 */
void CheckAnimationInterface() {
    using namespace std::chrono_literals;
    const auto root    = std::make_shared<ElementGroup>();
    const auto panel   = std::make_shared<Element>();
    const auto note    = std::make_shared<Element>();
    const auto host    = ElementHost::Attach(std::make_shared<TestWindow>(), root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 80));
    Require(
        host && surface && root->AddChild(panel) && root->AddChild(note) &&
            panel->SetSize({60, 30}) && note->SetSize({60, 30}),
        "mount two timeline targets and the animation clock");
    const auto draw        = [&] { host->Draw(*surface->getCanvas(), {120, 80, 1}); };
    const auto destination = SkMatrix::Translate(30, 5);
    int        completions = 0;
    const auto staged      = Animate(
        *panel,
        {.opacity_ = .5f, .transform_ = destination},
        {.duration_ = 120ms, .autoplay_ = false},
        [&](Element&) { ++completions; });
    draw();
    Require(
        staged && panel->GetOpacity() == 1 && panel->GetTransform().isIdentity() &&
            completions == 0 && staged.IsPaused() && staged.Play() && !staged.IsPaused() &&
            staged.Pause() && staged.IsPaused() && staged.Complete() && !staged &&
            !staged.IsPaused() && !staged.Complete(),
        "stage, play, pause and complete one shared property handle");
    Require(
        panel->GetOpacity() == .5f && panel->GetTransform() == destination && completions == 1,
        "apply both destinations and complete once");
    const auto scrubbed = Animate(
        *panel,
        {.opacity_ = 1, .from_opacity_ = 0},
        {.duration_ = 100ms, .delay_ = 80ms, .easing_ = Easing{}, .autoplay_ = false},
        [&](Element&) { ++completions; });
    Require(
        scrubbed.GetDuration() == 100ms && !scrubbed.SeekProgress(std::nan("")) &&
            scrubbed.SeekProgress(-1) && panel->GetOpacity() == 0 &&
            scrubbed.SeekProgress(.255) && std::abs(panel->GetOpacity() - .255f) < .00001f &&
            scrubbed.Seek(25ms) && panel->GetOpacity() == .25f &&
            scrubbed.Seek(std::chrono::milliseconds::max()) && panel->GetOpacity() == 1,
        "preview a paused animation with finite clamping and without resuming playback");
    draw();
    Require(
        scrubbed && panel->GetOpacity() == 1 && completions == 1 && scrubbed.Restart() &&
            panel->GetOpacity() == 0 && scrubbed.Pause() && scrubbed.Cancel() &&
            !scrubbed.GetDuration() && !scrubbed.SeekProgress(.5) && !scrubbed.Restart(),
        "restart a live track and leave canceled handles inert");

    const auto repeated = Animate(
        *panel,
        {.opacity_ = 1, .from_opacity_ = 0},
        {.duration_ = 100ms, .easing_ = Easing{}, .iterations_ = 2, .alternate_ = true,
         .autoplay_ = false});
    Require(repeated.GetDuration() == 200ms && repeated.SeekProgress(.875) &&
                panel->GetOpacity() == .25f && repeated.SeekProgress(2) && panel->GetOpacity() == 0 &&
                repeated.Cancel(),
            "seek across every traversal and clamp normalized progress to the terminal pose");
    const auto looping = Animate(
        *panel,
        {.opacity_ = 1, .from_opacity_ = 0},
        {.duration_ = 100ms, .easing_ = Easing{}, .iterations_ = 0, .autoplay_ = false});
    Require(!looping.GetDuration() && !looping.SeekProgress(.5) && looping.Seek(145ms) &&
                panel->GetOpacity() == .45f && looping.Cancel(),
            "leave indefinite loops seekable by elapsed time");

    const auto replaced =
        Animate(*panel, {.opacity_ = .25f, .transform_ = SkMatrix::I()}, {.autoplay_ = false});
    const auto independent = Animate(*note, {.opacity_ = .8f}, {.autoplay_ = false});
    const auto latest      = Animate(*panel, {.opacity_ = .75f}, {.autoplay_ = false});
    Require(
        !replaced && latest.Complete() && independent.Cancel() && panel->GetOpacity() == .75f &&
            panel->GetTransform() == destination,
        "replace an intersecting property group while independent elements retain their handles");

    Require(panel->SetOpacity(0), "set the baseline before compiling a timeline");
    const AnimationOptions linear{.duration_ = 100ms, .easing_ = Easing{}};
    auto                   timeline = CreateTimeline(*root);
    timeline.Add(*panel, {.opacity_ = 1}, linear)
        .Add(
            *panel,
            {.opacity_ = .25f},
            {.duration_ = 100ms, .easing_ = Easing{}, .reversed_ = true},
            50ms)
        .Add(*note, {.transform_ = destination}, linear);
    Require(
        timeline.GetDuration() == 250ms,
        "place clips at explicit overlaps or after the latest end");
    const auto firstPlayback = timeline.Play();
    const auto playback      = timeline.Play([&](Element&) { ++completions; });
    Require(
        !firstPlayback && playback.Complete(),
        "restart a timeline and complete it through one handle");
    Require(
        panel->GetOpacity() == .5f && note->GetTransform() == destination && completions == 2,
        "start an overlapping tween from the earlier tween's value at the overlap boundary");

    Element*   targets[] = {panel.get(), note.get()};
    const auto batch     = Animate(
        *root,
        targets,
        {.opacity_ = .25f},
        {.duration_ = 100ms, .autoplay_ = false},
        Stagger{40ms},
        [&](Element& owner) {
            Require(&owner == root.get(), "deliver group completion on the timing owner");
            ++completions;
        });
    draw();
    Require(
        batch && panel->GetOpacity() == .5f && note->GetOpacity() == 1 && completions == 2 &&
            batch.Complete() && !batch && panel->GetOpacity() == .25f &&
            note->GetOpacity() == .25f && completions == 3,
        "stage one staggered batch and settle every target with one completion");

    Element* centerPair[] = {panel.get(), note.get(), note.get(), panel.get()};
    auto     centered     = CreateTimeline(*root);
    centered.Add(*root, {.opacity_ = .5f}, linear)
        .Add(centerPair, {.opacity_ = 1.f}, linear, {40ms, Stagger::Origin::CENTER})
        .Add(*root, {.opacity_ = 1.f}, linear);
    Require(centered.GetDuration() == 340ms, "append after the last offset in a centered batch");
    const auto centeredPlayback = centered.Prepare();
    Require(
        centeredPlayback && centeredPlayback.GetDuration() == 340ms &&
            centeredPlayback.SeekProgress(1.0) && panel->GetOpacity() == 1 &&
            centeredPlayback.Complete() && panel->GetOpacity() == 1 &&
            note->GetOpacity() == 1 && root->GetOpacity() == 1,
        "play the centered batch as part of a longer timeline");

    auto oversized = CreateTimeline(*root);
    oversized.Add(targets, {.opacity_ = .2f}, linear, {std::chrono::milliseconds::max()});
    Require(
        oversized.GetDuration() == 0ms && !oversized.Play(),
        "reject a stagger beyond the timeline limit before scheduling any clip");
    Element* badTargets[] = {panel.get(), nullptr};
    Require(
        !Animate(*root, badTargets, {.opacity_ = .2f}) && panel->GetOpacity() == 1,
        "reject a null target without affecting another batch member");

    auto invalid = CreateTimeline(*root);
    invalid.Add(*panel, {.opacity_ = 2});
    Require(
        !invalid.Play() && panel->GetOpacity() == 1,
        "reject an invalid timeline before creating a track");
    auto       detached = std::make_shared<Element>();
    const auto expired  = Animate(*detached, {.opacity_ = .4f}, {.autoplay_ = false});
    detached.reset();
    Require(
        !expired && !expired.Play() && !expired.Seek(0ms) && !expired.Restart(),
        "retain component animations weakly through playback handles");

    const auto origin     = SkMatrix::Translate(-18, 0);
    const auto fromHandle = Animate(
        *note,
        {.opacity_ = .9f, .from_opacity_ = .2f, .from_transform_ = origin},
        {.reversed_ = true, .autoplay_ = false});
    Require(
        fromHandle.Complete() && note->GetOpacity() == .2f && note->GetTransform() == origin,
        "sample explicit starting endpoints for both managed properties");
    const auto fromOnly = Animate(*note, {.from_opacity_ = .1f}, {.autoplay_ = false});
    Require(
        fromOnly.Complete() && note->GetOpacity() == .2f && note->GetTransform() == origin &&
            !Animate(*note, {.from_opacity_ = -1}),
        "end a from-only tween at its captured value and reject invalid starting values");

    auto named = CreateTimeline(*root);
    named.Label("start-with-gap", 40ms)
        .Add(*panel, {.opacity_ = 0, .from_opacity_ = 1}, linear, "start-with-gap")
        .Add(*panel, {.from_opacity_ = .25f}, linear, "<<+=50");
    Require(
        named.GetDuration() == 190ms && named.Play().Complete() && panel->GetOpacity() == .5f,
        "resolve a start offset and take the from-only destination from the earlier clip");

    Require(
        panel->SetOpacity(.5f) && note->SetOpacity(.25f),
        "capture the baseline for a scrubbed timeline");
    auto scrubbable = CreateTimeline(*root);
    scrubbable.Label("entrance", 40ms)
        .Add(*panel, {.opacity_ = 1, .from_opacity_ = 0}, linear, "entrance")
        .Add(*note, {.opacity_ = .75f}, linear);
    const auto preview = scrubbable.Prepare();
    Require(
        preview.Seek(190ms) && panel->GetOpacity() == 1 && note->GetOpacity() == .5f &&
            preview.Seek(90ms) && panel->GetOpacity() == .5f && note->GetOpacity() == .25f &&
            preview.Seek(20ms) && panel->GetOpacity() == .5f && note->GetOpacity() == .25f,
        "scrub in absolute timeline coordinates and restore targets before their first clips");
    Require(
        preview.Seek(240ms) && note->GetOpacity() == .75f && preview.Restart() &&
            panel->GetOpacity() == .5f && note->GetOpacity() == .25f && preview.Complete() &&
            panel->GetOpacity() == 1 && note->GetOpacity() == .75f,
        "restart a timeline after previewing its end and resettle all retired targets");

    auto combined = CreateTimeline(*root);
    combined.Add(*root, {.opacity_ = .9f}, linear, 600ms)
        .Add(*root, {.opacity_ = .8f}, linear, 0ms)
        .Add(targets, {.opacity_ = .35f}, linear, Stagger{30ms}, "<-=20");
    Require(combined.GetDuration() == 700ms, "anchor a batch to the previous clip, not the whole timeline");
    combined.Label("tail")
        .Add(*note, {.opacity_ = .6f}, linear, "tail+=10")
        .Add(*note, {.opacity_ = .7f}, linear, "+=20");
    Require(
        combined.GetDuration() == 930ms && combined.Play().Complete() &&
            panel->GetOpacity() == .35f && note->GetOpacity() == .7f,
        "resolve named and timeline-end offsets, including a staggered batch");
    for (const auto position : {"missing", "-=1", "<+=-1", "+=", "+=12x", "+=999999999999999999999"}) {
        auto badPosition = CreateTimeline(*root);
        badPosition.Add(*note, {.opacity_ = 0}, linear, position);
        Require(!badPosition.Play() && note->GetOpacity() == .7f, "reject invalid relative positions");
    }
}

/**
 * @brief Verify sparse percentage keyframes through direct, staggered and overlapping playback.
 */
void CheckAnimationKeyframes() {
    using namespace std::chrono_literals;
    const auto root  = std::make_shared<ElementGroup>();
    const auto panel = std::make_shared<Element>();
    const auto note  = std::make_shared<Element>();
    Require(
        root->AddChild(panel) && root->AddChild(note) && panel->SetOpacity(.25f),
        "mount the keyframe targets with distinct initial values");
    const AnimationValues values{
        .opacity_ = .75f,
        .keyframes_ =
            {
                         {.offset_ = .25, .transform_ = SkMatrix::Translate(40, 0), .easing_ = Easing{}},
                         {.offset_ = .5, .opacity_ = 1.f, .easing_ = Easing{}},
                         {.offset_ = 1, .opacity_ = .5f, .easing_ = Easing{}},
                         },
    };
    const AnimationOptions staged{.duration_ = 200ms, .autoplay_ = false};
    const auto             playback = Animate(*panel, values, staged);
    Require(
        playback.Seek(25ms) && panel->GetOpacity() == .4375f &&
            panel->GetTransform() == SkMatrix::Translate(20, 0) && playback.Seek(100ms) &&
            panel->GetOpacity() == 1.f && panel->GetTransform() == SkMatrix::Translate(40, 0) &&
            playback.Seek(150ms) && panel->GetOpacity() == .75f && playback.Complete() &&
            panel->GetOpacity() == .5f,
        "sample sparse properties at uneased clock positions and honor explicit terminal frames");

    Require(panel->SetOpacity(.25f), "restore the baseline for a reversed traversal");
    const auto reversed = Animate(
        *panel,
        values,
        {.duration_   = 200ms,
         .iterations_ = 2,
         .reversed_   = true,
         .alternate_  = true,
         .autoplay_   = false});
    Require(
        reversed.Seek(0ms) && panel->GetOpacity() == .5f && reversed.Seek(150ms) &&
            panel->GetOpacity() == .625f && reversed.Seek(200ms) && panel->GetOpacity() == .25f &&
            reversed.Seek(250ms) && panel->GetOpacity() == .625f && reversed.Cancel(),
        "apply keyframes in both directions across an alternating repeat");

    const AnimationOptions linear{.duration_ = 200ms, .easing_ = Easing{}};
    auto                   timeline = CreateTimeline(*root);
    timeline.Add(*panel, values, linear, 50ms).Add(*panel, {.opacity_ = 0.f}, linear, "<<+=100");
    const auto sequence = timeline.Prepare();
    Require(
        sequence.Seek(250ms) && panel->GetOpacity() == .5f && sequence.Seek(150ms) &&
            panel->GetOpacity() == 1.f && sequence.Seek(0ms) && panel->GetOpacity() == .625f &&
            sequence.Cancel(),
        "capture the previous keyframe pose at a later clip's start and restore before both clips");

    Require(panel->SetOpacity(0) && note->SetOpacity(.5f), "set staggered keyframe baselines");
    Element*   targets[] = {panel.get(), note.get()};
    const auto batch     = Animate(
        *root,
        targets,
        {.keyframes_ = {{.offset_ = .5, .opacity_ = 1.f, .easing_ = Easing{}}}},
        staged,
        Stagger{20ms});
    Require(
        batch.Seek(40ms) && std::abs(panel->GetOpacity() - .4f) < .0001f &&
            std::abs(note->GetOpacity() - .6f) < .0001f && batch.Complete() &&
            panel->GetOpacity() == 1.f && note->GetOpacity() == 1.f,
        "capture implicit starts independently and hold each final keyframe through completion");

    const auto inherited = Animate(
        *note,
        {
            .opacity_      = 1.f,
            .from_opacity_ = 1.f,
            .keyframes_    = {{.offset_ = 0, .opacity_ = 0.f}, {.offset_ = .5, .opacity_ = .5f}}
    },
        staged);
    Require(
        inherited.Seek(0ms) && note->GetOpacity() == 0.f && inherited.Seek(50ms) &&
            std::abs(note->GetOpacity() - .5 * staged.easing_.Evaluate(.5)) < .0001 &&
            inherited.Seek(150ms) &&
            std::abs(note->GetOpacity() - (.5 + .5 * staged.easing_.Evaluate(.5))) < .0001 &&
            inherited.Complete() && note->GetOpacity() == 1.f,
        "override an explicit starting value and inherit easing before and after the middle frame");

    const AnimationKeyframes invalid[] = {
        {{.offset_ = .5, .opacity_ = 0.f}, {.offset_ = .5, .opacity_ = 1.f}},
        {{.offset_ = .5, .opacity_ = 0.f}, {.offset_ = .25, .opacity_ = 1.f}},
        {{.offset_ = std::numeric_limits<double>::quiet_NaN(), .opacity_ = 0.f}},
        {{.offset_ = .5}},
        {{.offset_ = 1, .opacity_ = 2.f}},
    };
    for (const auto& frames : invalid) {
        Require(
            !Animate(*panel, {.opacity_ = 0.f, .keyframes_ = frames}, staged) &&
                panel->GetOpacity() == 1.f,
            "reject an entire animation when a keyframe is invalid");
    }
}

/**
 * @brief Measure sparse and simultaneous animation updates through hosted frames.
 * @param output Stream receiving per-frame p95 timings at each total target count.
 */
void CheckAnimationFrameWork(std::ostream& output) {
    using namespace std::chrono_literals;
    using Microseconds = std::chrono::duration<double, std::micro>;
    for (const std::size_t count : {256, 50000}) {
        const auto window =
            std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
        const auto root    = std::make_shared<ElementGroup>();
        const auto group   = std::make_shared<ElementGroup>();
        const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(8, 8));
        // Isolate timeline cost from painting while keeping the targets presented.
        Require(group->SetOpacity(0) && root->AddChild(group), "mount transparent timeline targets");
        std::vector<Element*> targets;
        targets.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            const auto element = std::make_shared<Element>();
            Require(group->AddChild(element), "attach a timeline benchmark target");
            targets.push_back(element.get());
        }
        const auto host = ElementHost::Attach(window, root);
        Require(host && surface && window->HasVSync(), "host a paced benchmark surface");
        const auto draw = [&] { host->Draw(*surface->getCanvas(), {8, 8, 1}); };
        draw();
        for (const auto mode :
             {std::string_view("Staggered"),
              std::string_view("Simultaneous"),
              std::string_view("Keyframe")}) {
            const bool staggered = mode == "Staggered";
            const bool keyframes = mode == "Keyframe";
            for (auto* target : targets) {
                static_cast<void>(target->SetOpacity(1));
            }
            const AnimationValues values{
                .opacity_ = .5f,
                .keyframes_ =
                    keyframes
                        ? AnimationKeyframes{{.offset_ = .25, .opacity_ = .8f}, {.offset_ = .5, .opacity_ = .7f}, {.offset_ = .75, .opacity_ = .6f}}
                        : AnimationKeyframes{},
            };
            const auto handle = Animate(
                *root,
                targets,
                values,
                {.duration_ = 60s, .easing_ = Easing{}},
                Stagger{staggered ? 1500ms : 0ms});
            Require(static_cast<bool>(handle), "start the benchmark timeline");
            // Sample the first window of playback after warming the draw path.
            for (int frame = 0; frame < 16; ++frame) {
                window->SignalTestFrame();
                draw();
            }
            std::array<double, 240> samples;
            for (auto& elapsed : samples) {
                window->SignalTestFrame();
                const auto start = Window::Clock::now();
                draw();
                elapsed = Microseconds(Window::Clock::now() - start).count();
            }
            Require(
                targets.front()->GetOpacity() < 1 &&
                    (targets.back()->GetOpacity() == 1) == staggered,
                "sample the leading target and verify the last target followed its start time");
            std::ranges::sort(samples);
            output << mode << " timeline with " << count << " targets, frame p95 "
                   << samples[samples.size() * 95 / 100 - 1] << " us\n";
            Require(
                handle.Complete() && targets.front()->GetOpacity() == .5f &&
                    targets.back()->GetOpacity() == .5f,
                "apply all outstanding endpoints when completing the timeline");
        }
    }
}

/**
 * @brief Measure native-paced animation dispatch in a large, cached sibling list.
 * @param output Stream receiving warmed frame latencies.
 */
void CheckSparseFrameDispatch(std::ostream& output) {
    using namespace std::chrono_literals;
    constexpr std::size_t kChildren = 50000;
    const auto            root      = std::make_shared<ElementGroup>();
    const auto window  = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    const auto host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(32, 32));
    Require(host && surface, "attach a cached animation dispatch fixture");
    root->SetTileCaching(true);
    const auto active = std::make_shared<CanvasView>();
    for (std::size_t index = 0; index < kChildren; ++index) {
        const auto child = index == kChildren / 2 ? active : std::make_shared<CanvasView>();
        Require(child->SetSize({1, 1}) && root->AddChild(child), "attach a frame dispatch sibling");
    }
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {32, 32, 1}); };
    draw();
    std::size_t samplesApplied = 0;
    Require(
        active->Animate(60s, Easing{}, [&](Element&, double) { ++samplesApplied; }) != 0,
        "schedule one actual component animation");
    for (int frame = 0; frame < 16; ++frame) {
        window->SignalTestFrame();
        draw();
    }
    std::array<double, 360> samples;
    for (auto& latency : samples) {
        window->SignalTestFrame();
        const auto start = Window::Clock::now();
        draw();
        latency = std::chrono::duration<double, std::micro>(Window::Clock::now() - start).count();
    }
    Require(
        samplesApplied == samples.size() + 16, "advance the active child exactly once per frame");
    std::ranges::sort(samples);
    output << kChildren << " siblings with one scheduled animation, frame p50 "
           << samples[samples.size() / 2] << " us, p95 " << samples[samples.size() * 95 / 100 - 1]
           << " us\n";
}

/**
 * @brief Preserve tree-order frame delivery while callbacks alter sparse sibling membership.
 */
void CheckSparseFrameMutation() {
    using namespace std::chrono_literals;
    const auto root         = std::make_shared<ElementGroup>();
    const auto middleBranch = std::make_shared<ElementGroup>();
    const auto middle       = std::make_shared<CanvasView>();
    const auto first        = std::make_shared<CanvasView>();
    const auto removed      = std::make_shared<CanvasView>();
    const auto added        = std::make_shared<CanvasView>();
    Require(middleBranch->SetSize({2, 2}), "build an initially inactive nested branch");
    for (int index = 0; index < 96; ++index) {
        std::shared_ptr<Element> child;
        if (index == 2) {
            child = first;
        } else if (index == 50) {
            child = middleBranch;
        } else if (index == 90) {
            child = removed;
        } else {
            child = std::make_shared<CanvasView>();
        }
        Require(child->SetSize({2, 2}) && root->AddChild(child), "attach a sparse sibling");
    }
    Require(middle->SetSize({2, 2}) && added->SetSize({2, 2}), "give the callback content bounds");
    middle->Layout({2, 2});
    added->Layout({2, 2});
    const auto window  = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    const auto host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(32, 32));
    Require(host && surface, "host a real sparse frame traversal");
    const auto draw = [&] {
        window->SignalTestFrame();
        host->Draw(*surface->getCanvas(), {32, 32, 1});
    };
    draw();

    std::vector<int> order;
    const auto       record = [&](Element& target, int key) {
        return target.Animate(60s, Easing{}, [&, key](Element&, double) { order.push_back(key); });
    };
    const auto removedTrack = record(*removed, 4);
    const auto middleTrack  = record(*middle, 2);
    const auto addedTrack   = record(*added, 3);
    int        mutation     = 0;
    const auto firstTrack   = first->Animate(60s, Easing{}, [&](Element&, double) {
        order.push_back(1);
        if (mutation == 0) {
            Require(middleBranch->AddChild(middle), "activate a nested branch later in tree order");
        } else if (mutation == 1) {
            Require(
                root->RemoveChild(*removed) == removed && root->AddChild(added),
                "replace a later sibling inside a frame");
        }
        ++mutation;
    });
    Require(firstTrack && removedTrack && middleTrack && addedTrack, "register the frame sources");
    draw();
    Require(order == std::vector{1, 2, 4}, "visit the newly active branch in the same frame");
    order.clear();
    draw();
    Require(
        order == std::vector{1, 2}, "skip removed and newly attached siblings in the old snapshot");
    order.clear();
    Require(root->MoveChild(50, 1), "establish a new order for the next frame");
    draw();
    Require(
        order == std::vector{2, 1, 3},
        "sample the rebuilt order including the newly attached child");
    order.clear();
    Require(
        first->CancelAnimation(firstTrack) && middle->CancelAnimation(middleTrack) &&
            added->CancelAnimation(addedTrack),
        "retire the indexed child sources");
    draw();
    Require(order.empty(), "retire the parent source after the last scheduled child stops");
}

/**
 * @brief Verify alignment with an adjacent tool and in-place per-window resizing.
 */
void CheckCaptionLayout() {
    std::string error;
    auto row = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex flex-direction="row" align-items="center" gap="8">
             <View id="tool" width="28" height="28"/><Flex id="frame-controls"/>
           </Flex>)", {}, error));
    Require(row != nullptr, "create a title bar with a leading tool");
    WindowControls controls;
    Require(controls.SetLayout({28, 28, 8, 11, 8}), "set a compact caption before attachment");
    controls.Attach(row);
    const auto slot = row->FindViewById("frame-controls");
    const auto tool = row->FindViewById("tool");
    const auto zoom = controls.GetButton(CaptionButton::Glyph::ZOOM);
    row->Layout({320, 48});
    Require(slot && tool && zoom && slot->GetBounds().width() == 100 &&
            slot->GetBounds().left() - tool->GetBounds().right() == 8 &&
            slot->GetBounds().centerY() == tool->GetBounds().centerY(),
            "match the gap and center line across the tool and caption groups");
    using Glyph = CaptionButton::Glyph;
    float x = 0;
    for (auto glyph : {Glyph::MINIMIZE, Glyph::ZOOM, Glyph::CLOSE}) {
        auto button = controls.GetButton(glyph);
        Require(button && button->GetBounds() == SkRect::MakeXYWH(x, 0, 28, 28) &&
                button->GetIconSize() == 11, "apply shared target and glyph geometry");
        x += 36;
    }
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 48));
    Require(surface != nullptr, "create a compact caption raster");
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    zoom->SetStatePreview(ElementState::HOVER);
    row->Paint(*surface->getCanvas());
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels) && !SkColorGetA(pixels.getColor(72, 10)) &&
            SkColorGetA(pixels.getColor(86, 10)) > 0, "round only the corners of the hover surface");
    Require(controls.SetLayout({40, 32, 4, 12, 6}) && !controls.SetLayout({40, 32, -1}) &&
            !controls.SetLayout({40, 0}) && !controls.SetLayout({28, 28, 8, 40}),
            "reject invalid dimensions without disturbing the last valid layout");
    row->Layout({320, 48});
    Require(controls.GetButton(Glyph::ZOOM) == zoom && zoom->GetIconSize() == 12 &&
            zoom->GetBounds() == SkRect::MakeXYWH(44, 0, 40, 32) &&
            slot->GetBounds().width() == 128 && slot->GetBounds().centerY() == tool->GetBounds().centerY(),
            "reflow a live strip while preserving button identity");
    WindowControls other;
    Require(other.GetLayout().StripWidth() == 138, "window layout choices stay independent");

    auto strip = std::make_shared<ElementGroup>();
    other.AttachTo(strip);
    Require(other.SetLayout({.width_ = 36, .height_ = 43, .icon_offset_y_ = 2.5f}),
            "align caption artwork independently of the top edge");
    strip->Layout({108, 43});
    for (auto glyph : {Glyph::MINIMIZE, Glyph::ZOOM, Glyph::CLOSE}) {
        const auto button = other.GetButton(glyph);
        button->SetStatePreview(ElementState::HOVER);
        surface->getCanvas()->clear(SK_ColorTRANSPARENT);
        strip->Paint(*surface->getCanvas());
        const int left = glyph == Glyph::MINIMIZE ? 0 : glyph == Glyph::ZOOM ? 36 : 72;
        const auto first = pixels.getColor(left, 0);
        Require(SkColorGetA(first) && pixels.getColor(left + 35, 0) == first &&
                pixels.getColor(left + 35, 42) == first && !SkColorGetA(pixels.getColor(left + 36, 0)),
                "fill the exact caption cell from its top edge without painting its neighbor");
        if (glyph == Glyph::CLOSE) {
            Require(first == 0xffe81123, "close hover reaches the top right corner");
        } else if (glyph == Glyph::MINIMIZE) {
            Require(SkColorGetA(pixels.getColor(18, 24)) == 255 && pixels.getColor(18, 21) == first,
                    "offset only the glyph on the shared toolbar center line");
        }
        button->SetStatePreview(ElementState::NORMAL);
    }
    auto window = std::make_shared<TestWindow>();
    auto host = ElementHost::Attach(window, strip);
    Require(host != nullptr, "host the edge-to-edge caption");
    host->Draw(*surface->getCanvas(), {108, 43, 1, 0});
    window->SendPointer({PointerEvent::Type::DOWN, 107, 0});
    window->SendPointer({PointerEvent::Type::UP, 107, 0});
    Require(window->IsClosed(), "dispatch close from the last pixel on the top row");
}

/**
 * @brief Measure caption artwork on the device grid, including fractional title bar origins.
 */
void CheckCaptionArtwork() {
    using Glyph = CaptionButton::Glyph;
    for (const auto scale : {1.f, 1.25f, 1.5f, 1.75f, 2.f, 3.f}) {
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(150, 110));
        Require(surface != nullptr, "allocate a title bar button raster");
        auto& canvas = *surface->getCanvas();
        canvas.translate(.25f, .75f);
        canvas.scale(scale, scale);
        const auto side = int(std::round(8.8f * scale));
        const auto x = int(std::round(23 * scale + .25f - side * .5f));
        const auto y = int(std::round(17 * scale + .75f - side * .5f));
        for (auto glyph : {Glyph::MINIMIZE, Glyph::ZOOM, Glyph::CLOSE}) {
            CaptionButton button(glyph, "none", "Test");
            button.Layout({46, 34});
            for (bool dark : {false, true}) {
                for (bool zoomed : {false, true}) {
                    button.Update(dark, zoomed);
                    button.SetStatePreview(ElementState::NORMAL);
                    canvas.clear(SK_ColorTRANSPARENT);
                    button.Paint(canvas);
                    SkPixmap pixels;
                    Require(surface->peekPixels(&pixels), "read caption artwork");
                    SkIRect ink = SkIRect::MakeEmpty();
                    for (int row = 0; row < pixels.height(); ++row) {
                        for (int col = 0; col < pixels.width(); ++col) {
                            if (SkColorGetA(pixels.getColor(col, row)) > 15) {
                                ink.join(SkIRect::MakeXYWH(col, row, 1, 1));
                            }
                        }
                    }
                    const auto height = glyph == Glyph::MINIMIZE ? int(std::round(scale)) : side;
                    Require(ink == SkIRect::MakeXYWH(x, y + (side - height + 1) / 2, side, height),
                            "all caption symbols share the same physical footprint and center");
                }
                button.SetStatePreview(ElementState::HOVER);
                canvas.clear(SK_ColorTRANSPARENT);
                button.Paint(canvas);
                SkPixmap pixels;
                Require(surface->peekPixels(&pixels), "read caption hover fill");
                const auto fill = pixels.getColor(4, 4);
                Require(glyph == Glyph::CLOSE ? fill == 0xffe81123 : SkColorGetA(fill) > 0,
                        "highlight the full caption target and reserve red for close");
            }
        }
    }
}

/**
 * @brief Verify self-drawn caption buttons honor click cancellation and the window close policy.
 */
void CheckFrameActions() {
    for (auto backend : {BackendKind::WINDOWS, BackendKind::APPKIT,
                         BackendKind::X11, BackendKind::WAYLAND}) {
        for (unsigned mask = 0; mask < 8; ++mask) {
            const bool close = mask & 1, minimize = mask & 2, maximize = mask & 4;
            WindowOptions options{.closable_ = close, .minimizable_ = minimize,
                                  .maximizable_ = maximize, .custom_title_bar_ = true};
            Require(options.ResolveTitleBar(backend), "resolve desktop caption policy");
            auto target = std::make_shared<TestWindow>(options);
            Require(target->HasCaptionButtons() == (mask != 0) &&
                    target->AllowsFrameAction(WindowFrameAction::MINIMIZE) == minimize &&
                    target->AllowsFrameAction(WindowFrameAction::MAXIMIZE) == maximize &&
                    target->AllowsFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE) == maximize &&
                    target->AllowsFrameAction(WindowFrameAction::CLOSE) == close,
                    "share caption permissions across all desktop backends");
            std::string message;
            auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
                R"(<Flex><Flex id="frame-controls"/><Button id="action" window-action="close"/></Flex>)",
                {}, message));
            Require(root != nullptr, "build a shared caption group");
            WindowControls group;
            group.Attach(root);
            group.Sync(*target, false);
            auto attached = ElementHost::Attach(target, root);
            auto slot = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("frame-controls"));
            Require(attached && slot && slot->IsVisible() == (backend != BackendKind::APPKIT && mask),
                    "hide empty captions and reserve AppKit buttons for the native title bar");
            const auto children = slot->GetChildren();
            Require(children.size() == 3 && children[0]->IsEnabled() == minimize &&
                    children[1]->IsEnabled() == maximize && children[2]->IsEnabled() == close,
                    "apply permissions to the individual buttons");
            const auto action = root->FindViewById("action");
            Require(action && action->IsEnabled() == close &&
                    action->SetAttribute("window-action", "toggle-maximize") &&
                    action->IsEnabled() == maximize &&
                    action->SetAttribute("window-action", "minimize") &&
                    action->IsEnabled() == minimize &&
                    action->SetAttribute("window-action", "none") && action->IsEnabled(),
                    "rebind declarative actions without retaining stale disabled state");
        }
    }
    class CaptionWindow final : public TestWindow {
    public:
        bool PerformNativeFrameAction(WindowFrameAction action) override {
            Require(action == WindowFrameAction::TOGGLE_MAXIMIZE, "route a native zoom action");
            ++toggles_;
            return true;
        }
        int toggles_ = 0;
    };
    std::string error;
    auto        view = BuildLayoutXml(R"(<Button text="Close" window-action="close"/>)", {}, error);
    auto        window  = std::make_shared<CaptionWindow>();
    auto        host    = ElementHost::Attach(window, view);
    auto        surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(100, 60));
    Require(host && surface, "host a custom caption button");
    host->Draw(*surface->getCanvas(), {100, 60, 1, 0});
    bool accept = false;
    window->SetCloseHandler([&] { return accept; });
    const auto click = [&] {
        window->SendPointer({PointerEvent::Type::DOWN, 20, 20});
        window->SendPointer({PointerEvent::Type::UP, 20, 20});
    };
    click();
    Require(!window->IsClosed(), "custom close obeys the window close handler");
    accept              = true;
    const auto listener = view->AddEventListener(
        "click", EventPhase::TARGET, [](ViewEvent& event) { event.PreventDefault(); });
    click();
    Require(!window->IsClosed(), "DOM listeners can prevent a caption action");
    Require(view->SetAttribute("window-action", "toggle-maximize"), "bind a zoom caption button");
    click();
    Require(window->toggles_ == 0, "respect prevented caption zoom");
    view->RemoveEventListener(listener);
    click();
    Require(window->toggles_ == 1 && view->SetAttribute("window-action", "close"),
            "forward exactly one native toggle");
    click();
    Require(window->IsClosed(), "unprevented custom caption closes the window");
}

/**
 * @brief Verify synchronous window messages, payloads and handler lifetime.
 */
void CheckWindowMessages() {
    auto                window = std::make_shared<TestWindow>();
    const WindowMessage message{7, std::string("window data")};
    Require(!window->SendWindowMessage(message), "report a message with no receiver as unhandled");
    window->SetWindowMessageHandler([&window](const WindowMessage& received) {
        const auto* text = std::any_cast<std::string>(&received.data_);
        window->SetWindowMessageHandler(
            [](const WindowMessage& next) { return next.id_ == 8 && !next.data_.has_value(); });
        return received.id_ == 7 && text && *text == "window data";
    });
    Require(
        window->SendWindowMessage(message), "deliver typed data while a receiver replaces itself");
    Require(
        !window->SendWindowMessage(message) && window->SendWindowMessage({8, {}}),
        "the replacement receives subsequent messages");
    window->Close();
    Require(
        !window->SendWindowMessage({8, {}}) && !window->PostWindowMessage(message),
        "reject message delivery to a closed window");
}

/**
 * @brief Verify queued messages through a native application loop, including closure during
 * dispatch.
 * @param kind Native desktop connection to exercise.
 */
void CheckNativeWindowMessages(BackendKind kind) {
    using namespace std::chrono_literals;
    auto app = Application::Create(kind);
    Require(static_cast<bool>(app), "open a native application for the window message test");
    const auto first = app->OpenWindow(
        {.title_       = "NXR message receiver one",
         .width_       = 180,
         .height_      = 100,
         .vsync_       = false,
         .render_mode_ = RenderMode::CPU});
    const auto second = app->OpenWindow(
        {.title_       = "NXR message receiver two",
         .width_       = 180,
         .height_      = 100,
         .vsync_       = false,
         .render_mode_ = RenderMode::CPU});
    Require(first && second, "open two independent message recipients");

    std::vector<std::uint64_t> delivered;
    auto                       payload       = std::make_shared<int>(9);
    const std::weak_ptr<int>   queuedPayload = payload;
    bool                       timedOut      = false;
    first->SetWindowMessageHandler([&](const WindowMessage& message) {
        delivered.push_back(message.id_);
        if (message.id_ == 1) {
            Require(std::any_cast<int>(message.data_) == 17, "preserve posted message data");
            Require(
                first->PostWindowMessage({5, {}}), "allow a receiver to schedule another message");
        } else if (message.id_ == 3) {
            second->Close();
        } else if (message.id_ == 5) {
            app->Quit();
        }
        return true;
    });
    second->SetWindowMessageHandler([&](const WindowMessage& message) {
        delivered.push_back(message.id_);
        return true;
    });
    Require(
        first->PostWindowMessage({1, 17}) && second->PostWindowMessage({2, {}}) &&
            first->PostWindowMessage({3, {}}) &&
            second->PostWindowMessage({4, std::move(payload)}) && delivered.empty(),
        "queue messages without synchronously invoking a receiver");
    Require(
        app->StartTimer(
            2s,
            false,
            [&] {
                timedOut = true;
                app->Quit();
            }) != 0,
        "bound the native window message test");
    app->Run();
    Require(
        !timedOut && delivered == std::vector<std::uint64_t>{1, 2, 3, 5},
        "deliver queued messages in order and skip a closed recipient");
    Require(
        queuedPayload.expired() && !first->PostWindowMessage({6, {}}),
        "release discarded data and reject posts after application quit");
    app.reset();
    Require(
        !first->SendWindowMessage({7, {}}), "reject retained windows after application teardown");
}

/**
 * @brief Saturate the native Common queue and verify that concurrent retries deliver once in order.
 * @param app Application responsible for pumping the native UI thread.
 * @param window Native window used to check that rendering keeps making progress.
 */
void CheckNativeTaskBurst(Application& app, Window& window) {
    using namespace std::chrono_literals;
    using Task = Common::SequencedTaskRunner::Task;
    constexpr std::size_t kProducers = 4;
    constexpr unsigned kTasksPerProducer = 2048;
    const auto ui = app.GetTaskRunner();

    unsigned delivered = 0;
    unsigned queued = 0;
    unsigned nextPrefill = 0;
    while (queued < 8192 && ui.TryPost(Task([&, ordinal = queued] {
               Require(nextPrefill == ordinal, "deliver each prefilled task in order exactly once");
               ++nextPrefill;
               ++delivered;
           }))) {
        ++queued;
    }
    Require(queued > 0 && queued < 8192, "fill the bounded queue before pumping");

    const auto deadline = Window::Clock::now() + 5s;
    std::atomic_uint blocked = 0;
    std::array<unsigned, kProducers> next{};
    std::array<std::unique_ptr<Common::TaskThread>, kProducers> workers;
    for (std::size_t producer = 0; producer < workers.size(); ++producer) {
        auto result = Common::TaskThread::Start(4);
        Require(static_cast<bool>(result), "start an independent Common producer");
        workers[producer] = std::move(result.GetValue());
        Require(workers[producer]->TryPost([&, producer] {
                    bool observedFull = false;
                    for (unsigned ordinal = 0; ordinal < kTasksPerProducer; ++ordinal) {
                        Task deliver([&, producer, ordinal] {
                            Require(ui.RunsTasksInCurrentSequence() && next[producer] == ordinal,
                                    "preserve per-producer order and deliver each task once");
                            ++next[producer];
                            ++delivered;
                        });
                        while (!ui.TryPost(std::move(deliver))) {
                            if (!observedFull) {
                                observedFull = true;
                                blocked.fetch_add(1, std::memory_order_relaxed);
                            }
                            if (Window::Clock::now() >= deadline) {
                                return;
                            }
                            std::this_thread::sleep_for(1ms);
                        }
                    }
                }), "enqueue a cross-thread producer");
    }
    while (blocked.load(std::memory_order_relaxed) < kProducers && Window::Clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    Require(blocked.load(std::memory_order_relaxed) == kProducers,
            "observe backpressure on every producer while the UI is idle");

    bool timerFired = false;
    bool frameSubmitted = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission&) { frameSubmitted = true; });
    window.RequestFrame();
    const auto timer = app.StartTimer(1ms, false, [&] { timerFired = true; });
    Require(timer != 0, "start a native UI timer while the task queue is full");
    const auto expected = queued + kProducers * kTasksPerProducer;
    while ((delivered != expected || !timerFired || !frameSubmitted) &&
           Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    app.CancelTimer(timer);
    window.SetFrameSubmissionCallback({});
    Require(delivered == expected && nextPrefill == queued &&
                std::ranges::all_of(next, [](unsigned count) { return count == kTasksPerProducer; }) &&
                timerFired && frameSubmitted,
            "drain every accepted post while keeping timers and native frames live");
    std::cout << "Native task burst " << delivered << " callbacks, " << kProducers
              << " saturated producers, timer and frame delivered\n";
}

/**
 * @brief Verify that real native Pump and Run calls dispatch Common work on the UI thread.
 * @param kind Desktop backend to exercise, including the Linux display protocol.
 */
void CheckNativeTaskLoop(BackendKind kind) {
    using namespace std::chrono_literals;
    using Common::EventLooper;
    using Task = Common::SequencedTaskRunner::Task;

    for (const bool borrowHost : {false, true}) {
        std::unique_ptr<EventLooper> host;
        if (borrowHost) {
            auto result = EventLooper::Create(EventLooper::Mode::HOST);
            Require(static_cast<bool>(result), "create an externally owned Common native loop");
            host = std::move(result.GetValue());
        }
        auto app = Application::Create(kind);
        Require(
            app && EventLooper::Current() && EventLooper::Current()->IsHost(),
            "register the Common host alongside the native UI");
        Require(
            !host || EventLooper::Current() == host.get(),
            "preserve the caller's existing native task queue");
        auto window = app->OpenWindow(
            {.title_       = "Common UI task loop",
             .width_       = 168,
             .height_      = 96,
             .vsync_       = false,
             .render_mode_ = RenderMode::CPU});
        auto worker = Common::TaskThread::Start(16);
        Require(window && worker, "open a window and start a Common worker thread");
        const auto tree = ElementHost::Attach(window, std::make_shared<ElementGroup>());
        Require(static_cast<bool>(tree), "attach a real UI tree for the native frame check");
        const auto ui         = app->GetTaskRunner();
        const auto background = worker.GetValue()->GetTaskRunner();
        const auto canceled = ui.TryPostCancelableAt(
            Task([] { Require(false, "never dispatch a canceled callback"); }),
            Common::Deadline::After(1s).GetTimePoint());
        Require(static_cast<bool>(canceled), "register a cancelable task");
        bool       pumped     = false;
        Require(
            worker.GetValue()->TryPostDelayed(Task([&, ui, canceled] {
                Require(!ui.RunsTasksInCurrentSequence(), "start off the UI thread");
                Require(canceled.Cancel(), "cancel a UI task from a producer thread");
                Require(
                    ui.TryPost(Task([&, ui] {
                        Require(ui.RunsTasksInCurrentSequence(), "wake the UI task loop");
                        pumped = true;
                    })),
                    "post across threads");
            }), 25ms),
            "submit worker request");
        const auto deadline = Window::Clock::now() + 2s;
        while (!pumped && Window::Clock::now() < deadline && app->Pump(20ms)) {
        }
        Require(pumped, "deliver worker posts through bounded native Pump");

        CheckNativeTaskBurst(*app, *window);

        int        payload = 0;
        bool       replied = false;
        const auto relay   = Common::PostTaskAndReply(
            background, EventLooper::CurrentTaskRunner(), Task([&] { payload = 17; }), Task([&] {
                replied = ui.RunsTasksInCurrentSequence() && payload == 17;
                window->Close();
            }));
        Require(
            static_cast<bool>(relay) && app->StartTimer(2s, false, [&] { app->Quit(); }),
            "schedule a worker reply and guard the native run");
        app->Run();
        Require(replied && window->IsClosed(), "deliver the reply on the UI thread and close");

        auto payloadOwner = std::make_shared<int>(42);
        const std::weak_ptr<int> pendingPayload = payloadOwner;
        const auto pending = ui.TryPostCancelableAt(
            Task([payloadOwner = std::move(payloadOwner)] {
                Require(*payloadOwner == 42, "retain the accepted task payload until dispatch");
            }), Common::Deadline::After(30s).GetTimePoint());
        Require(pending.IsPending() && !pendingPayload.expired(),
                "retain an accepted payload while the task is waiting");

        app.reset();

        Require(EventLooper::Current() == host.get(), "leave only an externally owned loop bound");
        Require(ui.TryPost(Task([] {})) == borrowHost, "honor the task queue owner's lifetime");
        if (borrowHost) {
            Require(pending.IsPending() && pending.Cancel(),
                    "leave the externally owned task queue intact when the application closes");
        }
        Require(!pending.IsPending() && pendingPayload.expired(),
                "release undispatched payloads on shutdown or explicit cancellation");
    }
}

/**
 * @brief Check scroll transforms, active input retirement and deferred model replacement.
 */
void CheckListReentrancyAndInput() {
    auto       list    = std::make_shared<ListView>();
    auto       window  = std::make_shared<TestWindow>();
    auto       host    = ElementHost::Attach(window, list);
    auto       surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    const auto metrics = window->GetMetrics();
    Require(host && surface && list->SetAttribute("row-height", "24"), "attach row input test");

    constexpr std::size_t      kFirstIndex = 9999000;
    std::optional<std::size_t> clicked;
    Require(
        list->SetItems(
            10000000,
            [] { return std::make_shared<Button>(); },
            [&](Element& row, std::size_t index) {
                auto& button = static_cast<Button&>(row);
                button.SetAttribute("id", std::to_string(index));
                button.SetOnClick([&, index] { clicked = index; });
            }),
        "install view-backed virtual rows");
    host->Draw(*surface->getCanvas(), metrics);
    auto pressed = list->FindViewById("0");
    window->SendPointer({PointerEvent::Type::DOWN, 10, 12});
    list->ScrollToIndex(kFirstIndex);
    host->Draw(*surface->getCanvas(), metrics);
    window->SendPointer({PointerEvent::Type::UP, 10, 12});
    Require(
        pressed && pressed->GetId() == "0" && !clicked, "retire an active row without rebinding");
    Require(
        !host->OnTextInput(MakeTextCommand(TextCommand::ENTER)),
        "discard keyboard focus on the retired row");

    list->ScrollTo(static_cast<double>(kFirstIndex) * 24 + 0.5);
    auto nextRow = list->FindViewById(std::to_string(kFirstIndex + 1));
    Require(nextRow != nullptr, "find row after a fractional scroll at a large offset");
    float localY = -1;
    nextRow->AddEventListener("pointer-down", EventPhase::TARGET, [&](ViewEvent& event) {
        localY = std::get<PointerEvent>(event.GetValue()).y_;
    });
    window->SendPointer({PointerEvent::Type::DOWN, 10, 23.75f});
    window->SendPointer({PointerEvent::Type::UP, 10, 23.75f});
    Require(
        clicked == kFirstIndex + 1 && localY == 0.25f,
        "use the fractional scroll translation consistently for hit testing and event coordinates");

    std::size_t previousBinds = 0;
    std::size_t newBinds      = 0;
    Require(
        list->SetItems(
            100,
            [] { return std::make_shared<Element>(); },
            [&](Element&, std::size_t) {
                ++previousBinds;
                Require(
                    list->SetItems(
                        3,
                        [] { return std::make_shared<Element>(); },
                        [&](Element&, std::size_t) { ++newBinds; }),
                    "replace the model from a row binder");
            }),
        "accept reentrant list model requests");
    host->Draw(*surface->getCanvas(), metrics);
    Require(
        previousBinds == 1 && newBinds == 3 && list->GetRealizedCount() == 3 &&
            list->GetChildren().size() == 4,
        "apply only the newest model after the previous binder returns");
}

/**
 * @brief Exercise Skia vector pixels, Skottie and the portable input context.
 */
void CheckAssetsAndEditing() {
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(static_cast<bool>(surface), "allocate Skia raster");
    SvgView svg;
    Require(
        svg.SetSvg(R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">
        <rect width="16" height="16" fill="#ff0000"/></svg>)"),
        "load SVG DOM");
    svg.Layout(SkSize::Make(320, 240));
    svg.Paint(*surface->getCanvas());
    SkPixmap pixels;
    Require(
        surface->peekPixels(&pixels) && pixels.getColor(160, 120) == SK_ColorRED,
        "rasterize SVG into the view");
    Require(pixels.getColor(10, 120) == SK_ColorTRANSPARENT, "contain preserves the vector ratio");
    Require(svg.SetAttribute("content-fit", "stretch"), "allow independent SVG axis scaling");
    svg.Paint(*surface->getCanvas());
    Require(pixels.getColor(10, 120) == SK_ColorRED, "stretch fills the assigned viewport");

    LottieView lottie;
    Require(
        lottie.SetAnimation(R"({"v":"5.7.0","fr":30,"ip":0,"op":30,
      "w":80,"h":80,"layers":[{"ty":1,"ind":1,"ip":0,"op":30,
      "sw":80,"sh":80,"sc":"#00ff00","ks":{}}]})"),
        "parse Skottie scene");
    lottie.Layout(SkSize::Make(320, 240));
    lottie.Paint(*surface->getCanvas());

    auto field   = std::make_shared<TextField>();
    auto host    = ElementHost::Attach(std::make_shared<TestWindow>(), field);
    auto noClock = std::make_shared<TestWindow>();
    Require(
        !noClock->HasVSync() && !noClock->RequestVSync([](Window::Clock::time_point) {}),
        "unsupported VSync cannot create a timer-driven callback");
    Require(static_cast<bool>(host), "attach portable editor");
    host->Draw(*surface->getCanvas(), {320, 240, 1, 0});
    Require(field->RequestFocus(), "focus editor");
    TextInputEvent event;
    event.type_     = TextInputEvent::Type::MARK;
    event.text_     = u"n😀i";
    event.mark_end_ = 2;
    Require(host->OnTextInput(event) && field->GetText().empty(), "stage native preedit");
    TextInputEvent moveMarked;
    moveMarked.type_       = TextInputEvent::Type::MARK_SELECTION;
    moveMarked.mark_start_ = 2;
    moveMarked.mark_end_   = 10;
    Require(host->OnTextInput(moveMarked), "move the native selection without replacing preedit");
    const auto marked = host->QueryTextInputState(TextInputQuery::TEXT);
    Require(
        marked.text_.empty() && marked.marked_ == event.text_ && marked.marked_start_ == 1 &&
            marked.marked_end_ == event.text_.size(),
        "preserve preedit while aligning a cursor-only update to UTF-16 boundaries");
    event.type_ = TextInputEvent::Type::COMMIT;
    event.text_ = u"你好";
    Require(host->OnTextInput(event) && field->GetText() == "你好", "commit IME candidate");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)) && field->GetText() == "你",
        "delete one grapheme");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) && field->GetText() == "你好",
        "undo committed text changes");
    Require(
        field->SetText("X👩‍💻") &&
            host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)) && field->GetText() == "X",
        "replace a joined emoji as one grapheme");
    Require(
        field->SetMultiline(true) && host->OnTextInput(MakeTextCommand(TextCommand::ENTER)) &&
            field->GetText() == "X\n",
        "insert a multiline newline");
    Require(field->SetText("X") && field->SetMultiline(false), "return to single-line input");
    Require(
        field->SetText("123") && field->SetInputType(TextField::InputType::NUMBER) &&
            !field->SetText("abc"),
        "validate numeric input");
    Require(
        field->SetInputType(TextField::InputType::PASSWORD) &&
            host->GetTextInputState().text_.empty(),
        "withhold password from native context");
}

/**
 * @brief Measure grapheme alignment while moving a selection through a large document.
 * @param output Stream receiving per-selection elapsed time in microseconds.
 */
void CheckEditorSelectionBenchmark(std::ostream& output) {
    /**
     * @brief Observe selection without timing native context or paragraph shaping.
     */
    struct SelectionProbe final : TextField {
        using TextField::GetTextInputState;
    };

    constexpr int  kRepeats = 8000;
    constexpr int  kSamples = 1024;
    SelectionProbe field;
    std::string    text;
    for (int index = 0; index < kRepeats; ++index) {
        text += "👩‍💻é漢";
    }
    Require(field.SetText(text), "load the large editor benchmark document");
    field.SetSelection(3, 5);
    std::array<double, kSamples> samples{};
    for (int sample = 0; sample < kSamples; ++sample) {
        const auto offset = static_cast<std::size_t>((sample * 7919) % kRepeats * 7);
        const auto start  = Window::Clock::now();
        field.SetSelection(offset + 3, offset + 5);
        samples[sample] =
            std::chrono::duration<double, std::micro>(Window::Clock::now() - start).count();
        const auto state = field.GetTextInputState();
        Require(state.anchor_ == offset && state.caret_ == offset + 5, "align selection to emoji");
    }
    std::ranges::sort(samples);
    output << "Editor selection, " << kRepeats * 7 << " UTF-16 units (us)  p50 "
           << samples[kSamples / 2] << "  p95 " << samples[kSamples * 95 / 100 - 1] << "  max "
           << samples.back() << '\n';
}

/**
 * @brief Measure committed appends and check the history limit on a large text document.
 * @param output Stream receiving per-append timings in microseconds.
 */
void CheckEditorHistoryBenchmark(std::ostream& output) {
    /**
     * @brief Send editor operations directly so native routing stays outside the measurement.
     */
    struct HistoryProbe final : TextField {
        using TextField::OnTextInput;
    };

    constexpr std::size_t kLength    = 950000;
    constexpr std::size_t kEdits     = 80;
    constexpr std::size_t kUndoCount = 64;
    HistoryProbe          field;
    const std::string     original(kLength, 'x');
    Require(
        field.SetAttribute("max-length", "1048576") && field.SetText(original),
        "load the large undo benchmark document");
    TextInputEvent append;
    append.type_              = TextInputEvent::Type::COMMIT;
    append.text_              = u"z";
    append.exact_replacement_ = true;
    std::array<double, kEdits> samples{};
    for (std::size_t edit = 0; edit < kEdits; ++edit) {
        append.replacement_ = std::pair{kLength + edit, kLength + edit};
        const auto begin    = Window::Clock::now();
        Require(field.OnTextInput(append), "append to the long document");
        samples[edit] =
            std::chrono::duration<double, std::micro>(Window::Clock::now() - begin).count();
    }
    const auto traverse = [&](TextCommand action) {
        for (std::size_t command = 0; command < kEdits; ++command) {
            Require(field.OnTextInput(MakeTextCommand(action)), "traverse editor history");
        }
    };
    traverse(TextCommand::UNDO);
    Require(
        field.GetText() == original + std::string(kEdits - kUndoCount, 'z'),
        "retain exactly 64 reversible edits");
    traverse(TextCommand::REDO);
    Require(field.GetText() == original + std::string(kEdits, 'z'), "restore all retained edits");
    std::ranges::sort(samples);
    output << "Editor history, " << kLength << " UTF-16 units, " << kEdits << " native appends (us)"
           << "  p50 " << samples[kEdits / 2] << "  p95 " << samples[kEdits * 95 / 100 - 1]
           << "  max " << samples.back() << '\n';
}

/**
 * @brief Compare viewport-cropped highlighting with full-paragraph highlighting.
 */
void CheckVisibleTextSelection() {
    using namespace skia::textlayout;

    constexpr int  kWidth  = 270;
    constexpr int  kHeight = 113;
    std::u16string text;
    for (int line = 0; line < 256; ++line) {
        text += u"文 123 👩🏽‍💻 שלום العربية    ";
        if (line % 7 == 0) {
            text += u"\r\n\n";
        }
    }
    const auto info     = SkImageInfo::MakeN32Premul(kWidth, kHeight);
    auto       expected = SkSurfaces::Raster(info);
    auto       visible  = SkSurfaces::Raster(info);
    Require(expected && visible, "create CPU surfaces for selection comparison");

    for (const auto direction : {TextDirection::kLtr, TextDirection::kRtl}) {
        ParagraphStyle style;
        style.setTextDirection(direction);
        TextStyle face;
        face.setFontSize(18.5f);
        style.setTextStyle(face);
        auto builder =
            ParagraphBuilder::make(style, Detail::GetTextFonts(), Detail::GetTextUnicode());
        Require(builder != nullptr, "create a mixed-script Skia paragraph");
        builder->addText(text);
        auto paragraph = builder->Build();
        paragraph->layout(kWidth);

        const auto rasterize =
            [&](SkSurface& target, std::size_t first, std::size_t last, float y) {
                auto& canvas = *target.getCanvas();
                canvas.clear(SK_ColorWHITE);
                SkPaint paint;
                paint.setAntiAlias(true);
                paint.setColor(0x80428aff);
                for (const auto& box : paragraph->getRectsForRange(
                         first, last, RectHeightStyle::kMax, RectWidthStyle::kTight)) {
                    canvas.drawRect(box.rect.makeOffset(0, -y), paint);
                }
            };
        for (const auto y :
             {0.f, 280.25f, paragraph->getHeight() * .5f, paragraph->getHeight() - kHeight}) {
            for (const auto [first, last] :
                 {std::pair<std::size_t, std::size_t>(0, text.size()),
                  std::pair<std::size_t, std::size_t>(81, text.size() - 49)}) {
                const auto [start, end] =
                    Detail::GetVisibleSelectionRange(*paragraph, first, last, y, y + kHeight);
                Require(
                    end >= start && end - start < 512, "bound selection to nearby wrapped lines");
                rasterize(*expected, first, last, y);
                rasterize(*visible, start, end, y);
                SkPixmap reference;
                SkPixmap result;
                Require(
                    expected->peekPixels(&reference) && visible->peekPixels(&result),
                    "read CPU selection verification pixels");
                for (int row = 0; row < kHeight; ++row) {
                    const auto* left  = reference.addr32(0, row);
                    const auto* right = result.addr32(0, row);
                    Require(
                        std::equal(left, left + kWidth, right),
                        "highlight the same pixels within the viewport");
                }
            }
        }
    }
}

/**
 * @brief Compare indexed replay with direct Skia rendering at clipped document positions.
 */
void CheckIndexedParagraphPainting() {
    using namespace skia::textlayout;
    std::u16string text;
    for (int index = 0; index < 900; ++index) {
        text += u"文 🇨🇳 👩🏽‍💻 A ﬁ é שלום العربية 42 ";
    }

    const auto info     = SkImageInfo::MakeN32Premul(500, 190);
    auto       expected = SkSurfaces::Raster(info);
    auto       actual   = SkSurfaces::Raster(info);
    Require(expected && actual, "create surfaces for indexed paragraph painting");
    for (const auto direction : {TextDirection::kLtr, TextDirection::kRtl}) {
        ParagraphStyle style;
        style.setTextDirection(direction);
        style.setTextAlign(direction == TextDirection::kLtr ? TextAlign::kLeft : TextAlign::kRight);
        TextStyle face;
        face.setFontSize(19);
        style.setTextStyle(face);
        auto builder =
            ParagraphBuilder::make(style, Detail::GetTextFonts(), Detail::GetTextUnicode());
        Require(builder != nullptr, "build a long mixed-script paragraph");
        builder->addText(text);
        Detail::TextParagraph paragraph(builder->Build());
        for (const auto width : {228.f, 182.f}) {
            paragraph.Layout(width);
            Require(paragraph.Get()->lineNumber() >= 512, "exercise indexed replay at both widths");
            const auto height = paragraph.Get()->getHeight();
            for (const auto position : {0.f, 39.25f, height / 2, height - 90}) {
                const auto raster = [&](SkSurface& surface, bool indexed) {
                    auto&               canvas = *surface.getCanvas();
                    SkAutoCanvasRestore restore(&canvas, true);
                    canvas.clear(SK_ColorWHITE);
                    canvas.scale(2, 2);
                    canvas.clipRect(SkRect::MakeLTRB(2, 3, 242, 92));
                    if (indexed) {
                        paragraph.Paint(canvas, 3.25f, 5.5f - position);
                    } else {
                        paragraph.Get()->paint(&canvas, 3.25f, 5.5f - position);
                    }
                };
                raster(*expected, false);
                raster(*actual, true);
                SkPixmap reference;
                SkPixmap result;
                Require(
                    expected->peekPixels(&reference) && actual->peekPixels(&result),
                    "read the clipped CPU paragraph comparison");
                for (int row = 0; row < info.height(); ++row) {
                    const auto* first = reference.addr32(0, row);
                    Require(
                        std::equal(first, first + info.width(), result.addr32(0, row)),
                        "indexed paragraph replay matches direct painting pixel for pixel");
                }
            }
        }
    }
}

/**
 * @brief Verify display offsets through local IME overlays and after restoring committed text.
 */
void CheckTextBlockPreedit() {
    constexpr std::u16string_view kLine = u"abcdef\r\n";
    std::u16string                text;
    for (int line = 0; line < 50; ++line) {
        text += kLine;
    }
    Detail::TextBlockLayout          layout;
    skia::textlayout::ParagraphStyle style;
    Require(layout.Prepare(text, 240, style), "index a document with multiple text blocks");
    const auto head = layout.GetBlockAt(0);
    const auto tail = layout.GetBlockAt(kLine.size() * 30);
    Require(head.last_ < tail.first_, "locate a downstream committed paragraph block");
    const std::u16string_view candidate = u"候補😎";
    const auto                delta     = candidate.size() - 1;
    Require(layout.SetPreedit(1, 1, candidate), "stage the candidate in the first block");
    Require(
        layout.GetBlockAt(0).last_ == head.last_ + delta &&
            layout.GetBlockAt(tail.first_ + delta).first_ == tail.first_ + delta,
        "translate both sides of the overlay to display offsets");
    Require(
        !layout.SetPreedit(5, 3, candidate) && !layout.SetPreedit(1, 1, u"候\n") &&
            layout.GetBlockAt(tail.first_ + delta).last_ == tail.last_ + delta,
        "reject edits that change hard line segmentation without losing the active overlay");
    Require(
        layout.SetPreedit(tail.first_ + 1, 4, u"候") && layout.Reflow(140) &&
            layout.GetBlockAt(0).last_ == head.last_ &&
            layout.GetBlockAt(tail.first_).last_ == tail.last_ - 3,
        "retain committed offsets after moving and rewrapping the overlay");
    layout.ClearPreedit();
    Require(
        !layout.HasPreedit() && layout.GetBlockAt(tail.first_).last_ == tail.last_,
        "restore the original index after cancelling the candidate");
}

/**
 * @brief Reuse the exact shapes for an oversized paragraph across confirmation and history.
 */
void CheckOversizedTextBlockPreedit() {
    using namespace skia::textlayout;
    const std::u16string text = u"A😎Z" + std::u16string(Detail::kLargeEditorTextLength, u'文');
    const std::u16string_view candidate = u"候補候";
    std::u16string_view       formatter = u"plain";
    unsigned                  builds    = 0;
    Detail::TextBlockLayout   layout(
        [&](ParagraphBuilder&     builder,
            const std::u16string& value,
            const TextStyle&,
            std::u16string_view,
            std::size_t) {
            ++builds;
            builder.addText(value);
        },
        [&](std::size_t, std::size_t, std::size_t) { return formatter; });
    ParagraphStyle style;
    Require(layout.Prepare(text, 240, style), "index a single oversized paragraph");
    Require(
        layout.GetBlockAt(1).last_ == text.size() && builds == 1 &&
            layout.SetPreedit(1, 2, candidate),
        "stage a local candidate in the unbroken paragraph");
    Require(
        layout.GetBlockAt(1).last_ == text.size() + 1 && builds == 2 &&
            !layout.SetPreedit(1, 2, u"候\n") && layout.HasPreedit(),
        "lay out the candidate once and keep its overlay after an incompatible update");
    Require(
        layout.UpdateSpan(1, 2, candidate) && !layout.HasPreedit() &&
            layout.GetBlockAt(1).last_ == text.size() + 1 && builds == 2,
        "confirm the candidate with its already shaped paragraph");
    Require(
        layout.UpdateSpan(1, candidate.size(), u"😎") &&
            layout.GetBlockAt(1).last_ == text.size() && layout.UpdateSpan(1, 2, candidate) &&
            layout.GetBlockAt(1).last_ == text.size() + 1 && builds == 2,
        "reuse both exact shapes across undo and redo");
    formatter = u"comment";
    Require(
        layout.GetBlockAt(1).last_ == text.size() + 1 && builds == 3,
        "rebuild the active shape after a formatter context change");
}

/**
 * @brief Keep Unicode caret boundaries when local context is insufficient in a long paragraph.
 */
void CheckLargeEditorGraphemes() {
    const auto field = std::make_shared<TextField>();
    const auto host  = ElementHost::Attach(std::make_shared<TestWindow>(), field);
    Require(
        host && field->SetMultiline(true) && field->RequestFocus(), "focus the Unicode fixture");
    const std::string padding(34000, 'a');
    Require(
        field->SetText("A👩🏽‍💻" + padding),
        "load a joined emoji at the head of a long paragraph");
    field->SetSelection(3, 3);
    Require(
        host->QueryTextInputState(TextInputQuery::SUMMARY).caret_ == 1,
        "snap a selection inside the joined emoji to its beginning");
    Require(field->SetText(padding + "🇺🇸🇨🇦" + padding), "place flags inside a long paragraph");
    field->SetSelection(padding.size() + 2, padding.size() + 6);
    const auto flags = host->QueryTextInputState(TextInputQuery::SUMMARY);
    Require(
        flags.anchor_ == padding.size() && flags.caret_ == padding.size() + 4,
        "keep regional indicators paired after a local boundary");

    constexpr std::size_t kMarks   = 9000;
    std::string           document = padding + "x";
    for (std::size_t index = 0; index < kMarks; ++index) {
        document += "\u0301";
    }
    document += padding;
    Require(field->SetText(document), "load a grapheme longer than the local search window");
    field->SetSelection(padding.size(), padding.size());
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::RIGHT)) &&
            host->QueryTextInputState(TextInputQuery::SUMMARY).caret_ ==
                padding.size() + 1 + kMarks,
        "fall back to the full grapheme when the next boundary is beyond the slice");
}

/**
 * @brief Preserve downstream block offsets through local hard-line edits and CRLF changes.
 */
void CheckTextBlockHardLineEdits() {
    constexpr std::u16string_view kLine = u"abcdef\r\n";
    std::u16string                text  = u"ab\rX\ncd\n";
    for (int line = 0; line < 50; ++line) {
        text += kLine;
    }
    Detail::TextBlockLayout          layout;
    skia::textlayout::ParagraphStyle style;
    Require(layout.Prepare(text, 240, style), "index several blocks with mixed line separators");
    const auto head = layout.GetBlockAt(0);
    const auto tail = layout.GetBlockAt(kLine.size() * 30);
    Require(
        layout.UpdateSpan(3, 1, {}) && layout.GetBlockAt(0).last_ == head.last_ - 1 &&
            layout.GetBlockAt(tail.first_ - 1).first_ == tail.first_ - 1 && layout.Reflow(1000),
        "join adjacent CR and LF while keeping the downstream partition");
    const auto joinedHeight = layout.GetHeight();
    Require(
        layout.UpdateSpan(3, 0, u"X") && layout.GetBlockAt(tail.first_).first_ == tail.first_ &&
            layout.Reflow(1001) && layout.GetHeight() > joinedHeight,
        "split CRLF and restore the hard-line count used for height estimates");

    text.clear();
    for (int line = 0; line < 14; ++line) {
        text += kLine;
    }
    text += u"ab\rX\nnext\nmore";
    Require(layout.Prepare(text, 240, style), "place a possible CRLF join at a block boundary");
    const auto boundary = kLine.size() * 14 + 3;
    Require(
        !layout.UpdateSpan(boundary, 1, {}) && layout.GetBlockAt(boundary).last_ == boundary + 1,
        "leave the existing index available for rebuilding a boundary-spanning edit");
}

/**
 * @brief Keep visual line numbering accurate across virtual blocks, edits and width changes.
 */
void CheckTextBlockVisualLines() {
    constexpr std::u16string_view kLine = u"a😎b\r\n";
    std::u16string                text;
    for (int line = 0; line < 40; ++line) {
        text += kLine;
    }
    Detail::TextBlockLayout          layout;
    skia::textlayout::ParagraphStyle style;
    constexpr auto                   kNumber = AccessibilityTextLineQuery::NUMBER;
    constexpr auto                   kOffset = AccessibilityTextLineQuery::OFFSET;
    Require(layout.Prepare(text, 300, style), "index visual lines across multiple blocks");
    const auto estimatedHeight = layout.GetHeight();
    const auto boundaryOffset  = 16 * kLine.size();
    const auto separator       = layout.GetVisualLine(kOffset, boundaryOffset - 1);
    const auto afterSeparator  = layout.GetVisualLine(kNumber, 16);
    const auto end             = layout.GetVisualLine(kOffset, text.size());
    Require(
        separator && separator->number_ == 15 && separator->last_ == boundaryOffset &&
            afterSeparator && afterSeparator->first_ == boundaryOffset &&
            afterSeparator->last_ == boundaryOffset + kLine.size() && end && end->number_ == 40 &&
            end->first_ == text.size() && end->last_ == text.size() &&
            !layout.GetVisualLine(kNumber, 41) && layout.GetHeight() == estimatedHeight,
        "include CRLF and the terminal empty line without changing scroll estimates");

    const auto oldTail = 30 * kLine.size();
    Require(layout.Reflow(19), "invalidate visual wrapping after narrowing the editor");
    const auto wrapped = layout.GetVisualLine(kOffset, oldTail);
    Require(wrapped && wrapped->number_ > 30, "count soft-wrapped lines before the requested block");
    const auto roundTrip = layout.GetVisualLine(kNumber, wrapped->number_);
    Require(
        roundTrip && roundTrip->first_ == oldTail && roundTrip->last_ == wrapped->last_,
        "round-trip an exact visual line from the new width");

    Require(layout.Reflow(300), "restore the wider editor");
    const auto rewidened = layout.GetVisualLine(kOffset, oldTail);
    Require(rewidened && rewidened->number_ == 30 && layout.UpdateSpan(1, 0, u"\n"),
            "rewiden and insert a hard break in the first block");
    const auto afterEdit = layout.GetVisualLine(kOffset, oldTail + 1);
    Require(afterEdit && afterEdit->number_ == 31, "invalidate visual counts after an earlier edit");
}

/**
 * @brief Resolve accessible text bounds with wrapping, component transforms and preedit.
 */
void CheckAccessibleTextGeometry() {
    const auto window  = std::make_shared<TestWindow>();
    const auto root    = std::make_shared<ElementGroup>();
    const auto field   = std::make_shared<TextField>();
    const auto host    = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(
        host && surface && root->AddChild(field) && field->SetSize({250, 120}) &&
            field->SetMultiline(true) && field->SetText("A😎Z\nsecond") &&
            field->SetTransform(SkMatrix::Translate(20, 15)),
        "mount a translated multiline editor");
    host->Draw(*surface->getCanvas(), {320, 240, 1});
    Require(field->RequestFocus(), "focus the editor receiving assistive selection");
    const auto first  = window->GetAccessibilityTextBounds(*field, 1, 2);
    const auto     second    = window->GetAccessibilityTextBounds(*field, 5, 6);
    const auto     both      = window->GetAccessibilityTextBounds(*field, 1, 10);
    constexpr auto kNumber   = AccessibilityTextLineQuery::NUMBER;
    constexpr auto kOffset   = AccessibilityTextLineQuery::OFFSET;
    const auto     firstLine = window->GetAccessibilityTextLine(*field, kNumber, 0);
    const auto     lastLine  = window->GetAccessibilityTextLine(*field, kOffset, 5);
    Require(
        first && second && both && first->left() >= 20 && first->top() >= 15 &&
            second->top() > first->top() && both->contains(*first) && both->contains(*second),
        "map transformed screen-visible text across two lines");
    Require(
        firstLine && firstLine->first_ == 0 && firstLine->last_ == 5 && lastLine &&
            lastLine->number_ == 1 && lastLine->first_ == 5 && lastLine->last_ == 11,
        "report committed UTF-16 visual lines after a multibyte glyph");

    TextInputEvent mark;
    mark.type_        = TextInputEvent::Type::MARK;
    mark.replacement_ = std::pair<std::size_t, std::size_t>(0, 1);
    mark.text_        = u"candidate";
    Require(host->OnTextInput(mark), "stage a preedit before the accessible span");
    const auto shifted       = window->GetAccessibilityTextBounds(*field, 1, 2);
    const auto candidateLine = window->GetAccessibilityTextLine(*field, kNumber, 0);
    Require(
        shifted && shifted->left() > first->left() && candidateLine && candidateLine->last_ == 5 &&
            window->SetAccessibilityTextSelection(*field, 2, 1) &&
            !window->SetAccessibilityTextSelection(*field, 11, 1),
        "translate committed text past the candidate and accept a grapheme-aligned selection");
    const auto input = host->GetTextInputState();
    Require(
        input.anchor_ == 1 && input.caret_ == 3 && input.marked_.empty() &&
            field->GetText() == "A😎Z\nsecond",
        "cancel the candidate without altering committed text or splitting the emoji");
}

/**
 * @brief Exercise the debug console through XML, native text events, and virtual scrollback.
 */
void CheckDebugConsole() {
    std::string              error;
    std::vector<std::string> events;
    std::vector<std::string> commands;
    LayoutOptions            options;
    options.on_event_ = [&](std::string_view action, ViewEvent& event) {
        Require(action == "execute" && event.GetType() == "command", "route XML command event");
        events.push_back(std::get<std::string>(event.GetValue()));
        if (events.back() == "cancel") {
            event.PreventDefault();
        }
    };
    const auto console = std::dynamic_pointer_cast<ConsoleView>(BuildLayoutXml(
        R"xml(<Console prompt="dbg>" history-limit="2" max-lines="20000" on-command="execute"/>)xml",
        options,
        error));
    Require(static_cast<bool>(console), "build console via its XML alias");
    const auto window  = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::FULL, true);
    const auto host    = ElementHost::Attach(window, console);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(480, 240));
    Require(host && surface, "attach a debug console to the rendering host");
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {480, 240, 1}); };
    const auto key  = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };
    const auto list = std::dynamic_pointer_cast<ListView>(console->GetChildren().front());
    Require(static_cast<bool>(list), "console output uses a virtualized list");
    const auto prompt = std::dynamic_pointer_cast<ElementGroup>(console->GetChildren().back());
    const auto input  = prompt->GetChildren().back();
    draw();
    Require(console->RequestFocus(), "programmatic console focus enters the command editor");
    Require(
        host->PickElement({120, 18}) == input && host->GetAccessibilityNode(*input) &&
            host->GetTextInputState().y_ < 30,
        "place the empty terminal prompt at the top, with native input and accessibility");
    console->SetOnCommand([&](std::string_view command) {
        commands.emplace_back(command);
        console->AppendLine("ok");
    });

    TextInputEvent mark;
    mark.type_       = TextInputEvent::Type::MARK;
    mark.text_       = u"状态😎";
    const auto enter = TextCommand::ENTER;
    Require(
        host->OnTextInput(mark) && key(enter) && events.empty() &&
            console->GetCommandText() == "状态😎",
        "first Enter confirms IME composition without submitting");
    Require(
        key(enter) && commands == std::vector<std::string>{"状态😎"} &&
            console->GetOutputLine(0) == "dbg> 状态😎" && console->GetOutputLine(1) == "ok" &&
            console->GetCommandText().empty(),
        "submit committed Unicode input and accept synchronous output");
    Require(
        console->SetCommandText("cancel") && key(enter) && events.size() == 2 &&
            commands.size() == 1 && console->SetCommandText("unfinished"),
        "let XML listeners cancel the C++ callback");
    const auto up   = TextCommand::UP;
    const auto down = TextCommand::DOWN;
    Require(
        key(up) && console->GetCommandText() == "cancel" && key(up) &&
            console->GetCommandText() == "状态😎" && key(down) &&
            console->GetCommandText() == "cancel" && key(down) &&
            console->GetCommandText() == "unfinished",
        "recall bounded history and restore the unfinished draft");

    console->ClearOutput();
    console->AppendOutput("first\r");
    console->AppendOutput("\n\nwork");
    draw();
    console->AppendOutput("\rfinished");
    draw();
    Require(
        host->PickElement({120, 80}) == input && host->PickElement({120, 18}) != input &&
            host->GetTextInputState().y_ >= 70,
        "place the editable prompt on the line after the transcript");
    Require(
        console->GetOutputLineCount() == 3 && console->GetOutputLine(0) == "first" &&
            console->GetOutputLine(1) == "" && console->GetOutputLine(2) == "finished" &&
            !console->GetOutputLine(3),
        "assemble streamed CRLF, blanks, and a rewritten partial line");
    Require(
        std::dynamic_pointer_cast<Label>(list->GetChildren().front())->GetText() == "first" &&
            std::dynamic_pointer_cast<Label>(list->GetChildren()[2])->GetText() == "finished",
        "refresh a visible progress line before painting");
    console->AppendOutput("\n");
    const auto wideLine = std::string(4095, 'a') + "😎";
    console->AppendLine(wideLine);
    draw();
    Require(
        console->GetOutputLine(3) == wideLine &&
            std::dynamic_pointer_cast<Label>(list->GetChildren()[3])->GetText() ==
                std::string(4095, 'a') + "…",
        "keep complete log bytes and bound shaping without splitting the final Unicode scalar");

    console->ClearOutput();
    std::string burst;
    for (int index = 0; index < 20000; ++index) {
        burst += std::to_string(index) + '\n';
    }
    console->AppendOutput(burst);
    draw();
    const auto bottom = list->GetScrollOffset();
    Require(
        console->GetOutputLineCount() == 20000 && bottom > 390000 && list->GetRealizedCount() < 24,
        "follow a 20,000-line burst while realizing only the viewport");
    Require(
        host->PickElement({120, 220}) == input && host->GetAccessibilityNode(*input),
        "keep the prompt and its native editor in the final visible row");
    auto scroll = PointerEvent{
        .type_           = PointerEvent::Type::SCROLL,
        .x_              = 120,
        .y_              = 220,
        .scroll_y_       = -2,
        .scroll_source_  = PointerEvent::ScrollSource::FINGER,
        .scroll_time_ms_ = 100,
        .scroll_begin_   = true};
    window->SendPointer(scroll);
    scroll.scroll_time_ms_ += 16;
    scroll.scroll_begin_ = false;
    window->SendPointer(scroll);
    scroll.y_             = 260;
    scroll.scroll_y_      = 0;
    scroll.scroll_source_ = PointerEvent::ScrollSource::FINGER_END;
    scroll.scroll_time_ms_ += 4;
    window->SendPointer(scroll);
    Require(
        list->GetScrollOffset() == bottom - 4 && list->IsScrollAnimating(),
        "continue prompt scrolling when touchpad contact ends outside the console");
    window->SendPointer({PointerEvent::Type::CANCEL});
    Require(!list->IsScrollAnimating(), "cancel the prompt's forwarded transcript motion");
    list->ScrollTo(bottom);
    using Phase           = PointerEvent::ScrollPhase;
    scroll.y_             = 220;
    scroll.scroll_y_      = -4;
    scroll.scroll_source_ = PointerEvent::ScrollSource::PRECISE;
    scroll.scroll_phase_  = Phase::BEGAN;
    window->SendPointer(scroll);
    scroll.y_             = 260;
    scroll.scroll_y_      = -30;
    scroll.scroll_source_ = PointerEvent::ScrollSource::MOMENTUM;
    window->SendPointer(scroll);
    draw();
    Require(
        list->GetScrollOffset() == bottom - 34,
        "continue a native gesture accepted by the prompt even after the cursor leaves");
    scroll.scroll_y_     = 0;
    scroll.scroll_phase_ = Phase::ENDED;
    window->SendPointer(scroll);
    list->ScrollTo(bottom);
    host->OnPointer({.type_ = PointerEvent::Type::SCROLL, .x_ = 120, .y_ = 220, .scroll_y_ = -40});
    draw();
    Require(
        list->GetScrollOffset() < bottom && host->PickElement({120, 220}) != input &&
            !host->GetAccessibilityNode(*input),
        "wheel over the prompt scrolls the transcript and moves the prompt out of view");
    Require(
        key(TextCommand::END) && list->GetScrollOffset() == bottom &&
            host->GetTextInputState().y_ >= 210,
        "return native input to the prompt before editing while reading scrollback");
    list->ScrollTo(1000);
    std::vector<std::weak_ptr<Element>> previousRows;
    for (const auto& child : list->GetChildren()) {
        if (dynamic_cast<Label*>(child.get())) {
            previousRows.push_back(child);
        }
    }
    console->AppendLine("new");
    draw();
    Require(
        console->GetOutputLineCount() == 20000 && console->GetOutputLine(0) == "1" &&
            console->GetOutputLine(19999) == "new",
        "evict the oldest line and publish the latest one");
    Require(
        list->GetScrollOffset() == 980,
        "keep the same reading position after eviction at offset " +
            std::to_string(list->GetScrollOffset()));
    Require(
        list->GetRealizedCount() < 24 &&
            std::ranges::any_of(previousRows, [](const auto& row) { return !row.expired(); }),
        "reuse the viewport rows after scrollback eviction");
    console->ScrollToBottom();
    draw();
    Require(list->GetScrollOffset() == bottom, "jump back to the newest output");
    host->Draw(*surface->getCanvas(), {480, 110, 1});
    Require(
        host->PickElement({120, 90}) == input && list->GetScrollOffset() == list->GetScrollLimit(),
        "keep the prompt visible while resizing a terminal at its tail");
    draw();
    console->SetFollowTail(false);
    Require(console->SetScrollbackLimit(20001), "increase capacity while it displays output");
    console->AppendLine("detached");
    draw();
    Require(
        list->GetScrollOffset() == bottom, "turn off tail following without moving the viewport");
    console->ClearOutput();
    draw();
    Require(
        list->GetRealizedCount() == 0 && list->GetScrollOffset() == 0 &&
            console->GetCommandText() == "unfinished",
        "clear the rendering model while preserving command input");
}

/**
 * @brief Check XML construction, text commands and gutter coordinates using the normal host.
 */
void CheckSublimeEditor() {
    std::string error;
    auto        editor = std::dynamic_pointer_cast<SublimeEditor>(
        BuildLayoutXml(R"xml(<sublime-editor language="json" tab-width="4" />)xml", {}, error));
    auto                       window  = std::make_shared<TestWindow>();
    auto                       host    = ElementHost::Attach(window, editor);
    auto                       surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(480, 240));
    constexpr std::string_view kSource = "{\r\n    \"x\": true,\n    \"x\": 1\r\n}\n";
    Require(host && surface && editor->SetText(kSource), "build the named editor from XML");
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {480, 240, 1}); };
    const auto key  = [&](TextCommand command, bool extend = false) {
        return host->OnTextInput(MakeTextCommand(command, extend));
    };
    const auto position = [&] { return host->QueryTextInputState(TextInputQuery::SUMMARY); };
    draw();

    const auto first  = kSource.find('x');
    const auto second = kSource.rfind('x');
    Require(
        editor->GetLineCount() == 5 && editor->GoToLine(1) && editor->Find("x") &&
            position().anchor_ == first && editor->Find("x", true) &&
            position().anchor_ == second && editor->Find("x") && position().anchor_ == first &&
            !editor->Find("absent"),
        "count CRLF as one break and wrap search in both directions");
    Require(editor->GoToLine(2) && position().caret_ == 3, "jump to a one-based source line");
    draw();
    const auto withGutter = host->GetTextInputState().x_;
    Require(
        editor->AreLineNumbersVisible() && editor->SetAttribute("line-numbers", "false") &&
            !editor->AreLineNumbersVisible(),
        "hide the optional source gutter");
    draw();
    Require(
        withGutter - host->GetTextInputState().x_ >= 60 && position().caret_ == 3,
        "apply the same gutter offset to paint and caret geometry while retaining selection");
    editor->SetLineNumbersVisible(true);
    Require(editor->AreLineNumbersVisible(), "enable line numbers through the C++ API");

    Require(
        key(TextCommand::TAB) && editor->GetText().starts_with("{\r\n        \"x\"") &&
            key(TextCommand::UNDO) && editor->GetText() == kSource,
        "route Tab to one undoable indent command");
    const auto nextLine = kSource.find('\n', 3) + 1;
    editor->SetSelection(nextLine, 3);
    Require(
        key(TextCommand::TAB, true) &&
            editor->GetText().starts_with("{\r\n\"x\": true,\n    \"x\"") &&
            position().anchor_ > position().caret_ && key(TextCommand::UNDO) &&
            editor->GetText() == kSource,
        "outdent the selected line without including the next line or losing selection direction");

    const auto comma = kSource.find(',');
    editor->SetSelection(comma, comma);
    Require(
        key(TextCommand::ENTER) && editor->GetText().find("true\n    ,") != std::string::npos &&
            key(TextCommand::UNDO) && editor->GetText() == kSource,
        "copy leading whitespace to a new line and undo in one step");

    const auto checkLines = [&](std::initializer_list<std::size_t> starts) {
        Require(editor->GetLineCount() == starts.size(), "count the edited hard lines");
        std::size_t number = 0;
        for (const auto offset : starts) {
            Require(
                editor->GoToLine(++number) && position().caret_ == offset,
                "jump to the current UTF-16 start of each edited hard line");
        }
    };
    Require(editor->SetText("a\r\nb\u2028c\rd\n"), "index mixed source separators");
    checkLines({0, 3, 5, 7, 9});

    TextInputEvent replacement;
    replacement.type_              = TextInputEvent::Type::REPLACE;
    replacement.replacement_       = std::pair<std::size_t, std::size_t>{2, 2};
    replacement.text_              = u"x";
    replacement.exact_replacement_ = true;
    Require(host->OnTextInput(replacement), "split CRLF at a native replacement boundary");
    checkLines({0, 2, 4, 6, 8, 10});
    Require(key(TextCommand::UNDO), "rejoin the CRLF on undo");
    checkLines({0, 3, 5, 7, 9});
    Require(key(TextCommand::REDO), "split the CRLF on redo");
    checkLines({0, 2, 4, 6, 8, 10});
    Require(key(TextCommand::UNDO), "restore the original mixed separators");
    replacement.replacement_ = std::pair<std::size_t, std::size_t>{3, 7};
    replacement.text_        = u"前\u2029后\r\n";
    Require(host->OnTextInput(replacement), "replace several physical lines");
    checkLines({0, 3, 5, 8, 10});
}

/**
 * @brief Verify an embedded scrollbar's logical coordinates, capture and estimated document end.
 */
void CheckSublimeEditorScrollbar() {
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(
        <Flex padding="16" width="100%" height="100%">
          <sublime-editor id="source" flex-grow="1" scrollbar-thumb-color="#FF0000" />
        </Flex>)xml",
        {},
        error));
    Require(static_cast<bool>(root), error);
    const auto editor  = std::dynamic_pointer_cast<SublimeEditor>(root->FindViewById("source"));
    auto       window  = std::make_shared<TestWindow>();
    auto       host    = ElementHost::Attach(window, root);
    auto       surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(480, 250));
    Require(editor && host && surface, "attach a nested editor with a colored scrollbar");
    std::string text;
    for (int line = 0; line < 350; ++line) {
        text += "A nested editor track should also work with wrapped source lines. Entry ";
        text += std::to_string(line);
        text += '\n';
    }
    Require(editor->SetText(text), "set a document with estimated block heights");
    editor->SetSelection(0, 0);
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {480, 250, 1}); };
    draw();
    Require(editor->RequestFocus(), "focus the nested editor");
    draw();
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "inspect the raster scrollbar positions");
    constexpr float kTrackX = 450;
    Require(pixels.getColor(kTrackX, 32) == SK_ColorRED, "draw the thumb at the top");

    host->OnPointer({PointerEvent::Type::MOVE, 120, 32});
    Require(window->GetCursor().shape_ == CursorKind::TEXT, "keep a text cursor over source");
    host->OnPointer({PointerEvent::Type::MOVE, kTrackX, 32});
    Require(window->GetCursor().shape_ == CursorKind::ARROW, "show an arrow over the scrollbar");

    const auto top = host->GetTextInputState().y_;
    host->OnPointer({PointerEvent::Type::DOWN, kTrackX, 32});
    host->OnPointer({PointerEvent::Type::MOVE, 120, 55});
    Require(window->GetCursor().shape_ == CursorKind::ARROW, "keep the arrow during thumb capture");
    host->OnPointer({PointerEvent::Type::MOVE, -10, 260});
    host->OnPointer({PointerEvent::Type::UP, -10, 260});
    draw();
    const auto afterDrag = host->GetTextInputState();
    Require(
        pixels.getColor(kTrackX, 216) == SK_ColorRED && afterDrag.y_ < top - 200 &&
            afterDrag.caret_ == 0 && afterDrag.anchor_ == 0,
        "capture an out-of-bounds drag to the measured end without moving the selection");

    Require(editor->GoToLine(1), "jump directly back to the first source line");
    draw();
    Require(pixels.getColor(kTrackX, 32) == SK_ColorRED, "follow a programmatic jump");
    host->OnPointer({PointerEvent::Type::DOWN, kTrackX, 32});
    host->OnPointer({PointerEvent::Type::UP, 120, 55});
    Require(window->GetCursor().shape_ == CursorKind::TEXT, "restore the body cursor on release");
    host->OnPointer({PointerEvent::Type::MOVE, kTrackX, 32});
    Require(
        editor->SetAttribute("smooth-scrolling", "false") &&
            !editor->SetAttribute("smooth-scrolling", "maybe") &&
            editor->SetAttribute("vertical-scrollbar", "false"),
        "configure smooth motion and the embedded scrollbar");
    draw();
    Require(
        pixels.getColor(kTrackX, 32) != SK_ColorRED &&
            window->GetCursor().shape_ == CursorKind::TEXT,
        "hide the scrollbar and restore the text cursor when disabled");
}

/**
 * @brief Verify Monokai token roles and that an edit invalidates an inherited lexical context.
 */
void CheckSublimeEditorCpp() {
    const std::u16string_view source =
        u"#include <string>\nconstexpr int Sum(int n) { return n + 1'000; }\n"
        u"auto raw = R\"tag(\n/* a raw string */\n)tag\";\n"
        u"/* a comment\nreturn false;\n*/\n";
    std::vector<Detail::CppContinuation> continuations;
    Detail::IndexCppContinuations(source, continuations);
    Require(
        continuations.size() == 2 && continuations[0].delimiter_ == u")tag\"" &&
            continuations[1].delimiter_ == u"*/",
        "index multiline raw strings and comments without mixing their delimiters");

    std::u16string edited(source);
    const auto     first   = source.find(u"constexpr");
    const auto     next    = source.find(u"auto raw");
    auto           updated = continuations;
    edited.insert(first, u"static ");
    Require(
        Detail::UpdateCppContinuations(edited, first, next, next + 7, updated),
        "reuse unaffected continuations after changing a complete source line");
    std::vector<Detail::CppContinuation> rebuilt;
    Detail::IndexCppContinuations(edited, rebuilt);
    Require(
        std::ranges::equal(
            updated,
            rebuilt,
            [](const auto& left, const auto& right) {
                return left.first_ == right.first_ && left.last_ == right.last_ &&
                       left.delimiter_ == right.delimiter_;
            }),
        "preserve full-index offsets and delimiters after reusing the suffix");
    edited.insert(first, u"/*");
    Require(
        !Detail::UpdateCppContinuations(edited, first, next + 7, next + 9, updated),
        "rebuild the lexer when a new token crosses the resumption boundary");

    using Token = Detail::CppToken;
    std::vector<std::pair<std::u16string_view, Token>> tokens;
    Detail::VisitCppTokens(source, {}, [&](std::size_t first, std::size_t last, Token token) {
        tokens.emplace_back(source.substr(first, last - first), token);
    });
    const auto has = [&](std::u16string_view text, Token token) {
        return std::ranges::find(tokens, std::pair(text, token)) != tokens.end();
    };
    Require(
        has(u"#include", Token::KEYWORD) && has(u"<string>", Token::STRING) &&
            has(u"constexpr", Token::KEYWORD) && has(u"int", Token::TYPE) &&
            has(u"Sum", Token::FUNCTION) && has(u"1'000", Token::NUMBER) &&
            has(u"/* a comment\nreturn false;\n*/", Token::COMMENT) &&
            !has(u"false", Token::NUMBER),
        "color directives, keywords, literals and comments using their separate roles");

    const auto  field   = std::make_shared<SublimeEditor>();
    const auto  window  = std::make_shared<TestWindow>();
    const auto  host    = ElementHost::Attach(window, field);
    const auto  surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(640, 240));
    std::string text    = "/*\n";
    for (int line = 0; line < 6000; ++line) {
        text += "return;\n";
    }
    Require(
        host && surface && field->SetAttribute("language", "cpp") &&
            field->SetAttribute("keyword-color", "#FF0000") && field->SetText(text),
        "load a comment spanning multiple layout blocks");
    const auto draw = [&] {
        auto&               canvas = *surface->getCanvas();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.scale(2, 2);
        host->Draw(canvas, {640, 240, 2});
    };
    draw();
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "inspect colors on a raster editor surface");
    const auto hasRed = [&] {
        for (int y = 20; y < 220; ++y) {
            for (int x = 140; x < 340; ++x) {
                if (pixels.getColor(x, y) == SK_ColorRED) {
                    return true;
                }
            }
        }
        return false;
    };

    Require(field->GoToLine(3000), "reveal the comment far below its opening delimiter");
    draw();
    Require(!hasRed(), "suppress keyword coloring inside a continued block comment");
    field->SetSelection(0, 2);
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)) && field->GoToLine(3000),
        "remove the opening delimiter and revisit the same block text");
    draw();
    Require(hasRed(), "recompute cached shapes when only their inherited token context changes");
}

/**
 * @brief Verify external syntax and switching live token palettes without editing the source.
 */
void CheckSublimeEditorThemePackage() {
    std::string error;
    const auto package = SublimeEditorTheme::Load(NXR_UI_SUBLIME_THEME_PACKAGE, error);
    Require(static_cast<bool>(package), error);
    Require(!SublimeEditorTheme::Parse(
                R"({"version":1,"default":"missing","variants":{"dark":{}}})", error),
            "reject a JSON palette whose default variant is missing");
    Require(!SublimeEditorTheme::Parse(
                R"({"version":1,"default":"dark","variants":{"dark":{"colors":{"text":"black"}}}})",
                error),
            "reject invalid color roles before a JSON palette can change an editor");
    Require(!SublimeEditorTheme::Parse(
                R"({"version":1,"default":"dark","variants":{"dark":{"keywordColors":{"a b":"#008000"}}}})",
                error),
            "require whole identifiers in per-keyword overrides");
    const auto editor = std::dynamic_pointer_cast<SublimeEditor>(BuildLayoutXml(
        R"xml(<sublime-editor width="100%" height="100%" language="custom" font-size="14"
                 syntax-keywords="def return" syntax-types="str" syntax-literals="True"
                 syntax-line-comments="# //" syntax-functions="true" line-numbers="false"/>)xml",
        {},
        error));
    Require(editor && package->Apply(*editor), error);
    constexpr std::string_view kSource =
        "def fn(s: str):\n  return True and ' # return ' or 0x2A + 1e+2 // return\n"
        "  # return\n  prefixed_return\n";
    Require(editor->SetText(kSource), "load a custom syntax profile without C++ keywords");
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1280, 360));
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, editor);
    Require(host && surface && editor->RequestFocus(), "prepare the externally themed source editor");

    const auto draw = [&] {
        auto& canvas = *surface->getCanvas();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.scale(2, 2);
        host->Draw(canvas, {1280, 360, 2});
    };
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "inspect custom syntax rendering");
    const auto hasColor = [&](SkColor color) {
        for (int y = 0; y < pixels.height(); ++y) {
            for (int x = 0; x < pixels.width(); ++x) {
                if (pixels.getColor(x, y) == color) {
                    return true;
                }
            }
        }
        return false;
    };
    draw();
    Require(
        hasColor(0xfff92672) && hasColor(0xffff4c7c) && hasColor(0xff66d9ef) &&
            hasColor(0xffa6e22e) && hasColor(0xffe6db74) && hasColor(0xffae81ff) &&
            hasColor(0xff88846f),
        "draw external keywords, exact keyword overrides, types, literals, strings and comments");
    Require(!editor->SetAttribute("keyword-colors", "return=#00FF00 def=invalid"),
            "reject an invalid keyword color list without applying its valid prefix");
    Require(!package->Apply(*editor, "missing"), "reject an absent variant without recoloring");
    draw();
    Require(hasColor(0xffff4c7c), "keep the active palette when loading an unknown variant");
    const auto index = kSource.find("return");
    editor->SetSelection(index, index + 6);
    Require(host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)),
            "remove the only independently highlighted keyword");
    draw();
    Require(!hasColor(0xffff4c7c), "exclude words inside identifiers, strings and comments");
    const auto edited = editor->GetText();
    const auto selection = [&] {
        const auto state = host->QueryTextInputState(TextInputQuery::SUMMARY);
        return std::pair(state.anchor_, state.caret_);
    };
    editor->SetSelection(0, 3);
    const auto savedSelection = selection();
    Require(package->Apply(*editor, "light"), "switch the live editor package");
    draw();
    Require(hasColor(0xfffafaf8) && hasColor(0xffa52352) && hasColor(0xffd4e2fc) &&
                !hasColor(0xfff92672) && editor->GetText() == edited &&
                selection() == savedSelection,
            "recolor the current source without replacing the document or selection");
    Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)), "retain undo after recoloring");
    draw();
    Require(hasColor(0xff762253), "apply the new exact keyword color to restored text");
    const auto base = SublimeEditorTheme::Parse(
        R"({"version":1,"default":"default","variants":{"default":{}}})", error);
    Require(base && base->Apply(*editor), "allow a variant composed of built-in defaults");
    draw();
    Require(hasColor(0xfff92672) && !hasColor(0xff762253),
            "restore omitted color roles and clear omitted keyword overrides");
}

/**
 * @brief Measure viewport paint, insertion and IME updates with syntax styling and line numbers.
 * @param output Stream receiving timings in milliseconds.
 * @param cpp True to benchmark the C++ syntax formatter instead of JSON.
 * @param extended True to load approximately five million C++ characters.
 */
void CheckSublimeEditorPerformance(std::ostream& output, bool cpp, bool extended) {
    // Retain every insert in the shared editor's 64-entry undo history.
    constexpr std::size_t kSamples = 60;
    const auto            text   = cpp ? Benchmark::BuildCppEditorDocument(extended ? 68000 : 8400)
                                       : Benchmark::BuildSublimeEditorDocument();
    auto                  editor = std::make_shared<SublimeEditor>();
    auto                  window =
        std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::VISIBLE_SURROUNDING);
    auto host    = ElementHost::Attach(window, editor);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1800, 1240));
    Require(
        host && surface && text.size() >= 500000 &&
            editor->SetAttribute("language", cpp ? "cpp" : "json") && editor->SetText(text),
        "load over half a million source characters with syntax highlighting");
    const auto draw = [&] {
        auto&               canvas = *surface->getCanvas();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.scale(2, 2);
        host->Draw(canvas, {1800, 1240, 2});
    };
    const auto report = [&](std::string_view label, const auto& step) {
        std::array<double, kSamples> times{};
        for (std::size_t index = 0; index < times.size(); ++index) {
            const auto start = Window::Clock::now();
            step(index);
            times[index] =
                std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count();
        }
        std::ranges::sort(times);
        output << label << " (ms) p50 " << times[kSamples / 2] << " p95 "
               << times[kSamples * 95 / 100] << " max " << times.back() << std::endl;
    };

    output << "sublime-editor " << (cpp ? "C++: " : "JSON: ") << text.size() << " characters, "
           << editor->GetLineCount() << " logical lines, 900x620 at 2x CPU raster" << std::endl;
    editor->SetSelection(0, 0);
    const auto firstDraw = Window::Clock::now();
    draw();
    output << "First draw (ms) "
           << std::chrono::duration<double, std::milli>(Window::Clock::now() - firstDraw).count()
           << std::endl;
    Require(editor->RequestFocus(), "focus the source editor for native input");
    draw();
    const auto top = host->GetTextInputState().y_;
    report("Scroll and draw", [&](std::size_t) {
        PointerEvent scroll{PointerEvent::Type::SCROLL, 120, 80};
        scroll.scroll_y_ = 150;
        host->OnPointer(scroll);
        draw();
    });
    Require(host->GetTextInputState().y_ < top, "scroll the beginning out of the viewport");

    Require(editor->GoToLine(editor->GetLineCount() / 2), "reveal the middle of the document");
    draw();
    const auto editAt = host->QueryTextInputState(TextInputQuery::SUMMARY).caret_ + 10;
    editor->SetSelection(editAt, editAt);
    TextInputEvent insert;
    insert.type_ = TextInputEvent::Type::COMMIT;
    insert.text_ = u"字";
    report("Insert and draw", [&](std::size_t) {
        Require(host->OnTextInput(insert), "insert into the middle of the large document");
        draw();
    });
    report("Undo and draw", [&](std::size_t) {
        Require(
            host->OnTextInput(MakeTextCommand(TextCommand::UNDO)), "undo one large document edit");
        draw();
    });
    Require(editor->GetText() == text, "restore the original large document");

    TextInputEvent candidate;
    candidate.type_ = TextInputEvent::Type::MARK;
    report("IME update and draw", [&](std::size_t index) {
        candidate.text_     = index % 2 ? u"候" : u"候補😎";
        candidate.mark_end_ = candidate.text_.size();
        Require(host->OnTextInput(candidate), "replace the visible candidate");
        draw();
    });
    Require(
        host->GetTextInputState().marked_ == candidate.text_ &&
            host->OnTextInput({.type_ = TextInputEvent::Type::UNMARK}) && editor->GetText() == text,
        "discard preedit without changing the committed fixture");
}

/**
 * @brief Exercise a hosted editor with a numbered large text fixture.
 * @param output Stream receiving phase timings and correctness feedback.
 * @param mode Empty for hard lines, "single-paragraph" or "mixed-paragraph" for soft wrapping.
 * @param lines Number of numbered lines, each containing 50 Chinese characters.
 */
void CheckLargeEditor(std::ostream& output, std::string_view mode, int lines) {
    constexpr int kSamples     = 8;
    const auto    fixture      = Benchmark::BuildLargeEditorDocument(mode, lines);
    const auto&   document     = fixture.text_;
    const auto    middleOffset = fixture.middle_offset_;
    auto          field        = std::make_shared<TextField>();
    auto          window =
        std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::VISIBLE_SURROUNDING);
    auto host    = ElementHost::Attach(window, field);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(720, 480));
    Require(host && surface && field->SetMultiline(true), "attach the long text editor");
    const auto draw = [&](int width = 720) { host->Draw(*surface->getCanvas(), {width, 480, 1}); };
    const auto elapsed = [](auto start) {
        return std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count();
    };
    if (lines == Benchmark::kExtendedEditorLines) {
        Require(
            !field->SetAttribute("max-length", "8388609") &&
                field->SetAttribute("max-length", Benchmark::kExtendedEditorCapacity),
            "opt in to the extended text capacity");
    }
    const auto loadStart = Window::Clock::now();
    Require(field->SetText(document), "load the requested large text fixture");
    field->SetSelection(0, 0);
    output << "Large editor load " << lines * Benchmark::kLargeEditorLineLength
           << " Chinese characters (ms) " << elapsed(loadStart) << std::endl;
    const auto start = Window::Clock::now();
    draw();
    output << "Large editor first draw (ms) " << elapsed(start) << std::endl;
    Require(field->RequestFocus(), "focus the long text editor");
    draw();
    const auto report = [&](std::string_view label, const auto& run) {
        std::array<double, kSamples> samples{};
        for (auto& sample : samples) {
            const auto begin = Window::Clock::now();
            run();
            sample = elapsed(begin);
        }
        std::ranges::sort(samples);
        output << label << " (ms) p50 " << samples[kSamples / 2] << "  max " << samples.back()
               << std::endl;
    };
    const auto firstCaret    = host->GetTextInputState();
    const auto scrollAndDraw = [&] {
        PointerEvent scroll{PointerEvent::Type::SCROLL, 30, 30};
        scroll.scroll_y_ = 230.f;
        host->OnPointer(scroll);
        draw();
    };
    report("Large editor scroll and draw", scrollAndDraw);
    Require(
        host->GetTextInputState().y_ < firstCaret.y_ - 10,
        "scroll the beginning of the long text out of view");
    field->SetSelection(0, 0);
    TextInputEvent edit;
    edit.type_ = TextInputEvent::Type::COMMIT;
    edit.text_ = u"字";
    if (mode == "single-paragraph" && lines == Benchmark::kExtendedEditorLines) {
        const auto editStart = Window::Clock::now();
        Require(host->OnTextInput(edit), "edit the extended unbroken paragraph");
        draw();
        output << "Large editor single insertion and draw (ms) " << elapsed(editStart) << '\n';
        Require(field->GetText().starts_with("字文"), "retain the insertion in the long paragraph");
        return;
    }
    report("Large editor insert and draw", [&] {
        Require(host->OnTextInput(edit), "insert into the long document");
        draw();
    });
    Require(field->GetText().starts_with("字字字字字字字字文"), "retain every inserted character");
    report("Large editor undo and draw", [&] {
        Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)), "undo a long document edit");
        draw();
    });
    Require(field->GetText() == document, "restore the entire long document");
    if (mode.empty()) {
        constexpr std::size_t kSplitOffset = 10;
        field->SetSelection(kSplitOffset, kSplitOffset);
        report("Large editor line split and draw", [&] {
            Require(
                host->OnTextInput(MakeTextCommand(TextCommand::ENTER)),
                "split a hard line in the indexed document");
            draw();
        });
        Require(
            field->GetText().starts_with(
                document.substr(0, kSplitOffset * 3) + std::string(kSamples, '\n')),
            "keep each inserted hard line in the committed document");
        report("Large editor undo line split and draw", [&] {
            Require(
                host->OnTextInput(MakeTextCommand(TextCommand::UNDO)),
                "join an edited hard line on undo");
            draw();
        });
        Require(field->GetText() == document, "restore the entire document after hard-line edits");
    }
    bool narrow = false;
    report("Large editor resize and draw", [&] {
        narrow = !narrow;
        draw(narrow ? 640 : 720);
    });
    field->SetSelection(kSamples, kSamples);
    report("Large editor backspace and draw", [&] {
        Require(host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)), "delete a character");
        draw();
    });
    Require(field->GetText() == document.substr(kSamples * 3), "delete eight complete characters");
    for (int index = 0; index < kSamples; ++index) {
        Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)), "restore deleted text");
    }
    Require(field->GetText() == document, "restore the document after backspace");
    const auto units = host->GetTextInputState().text_.size();
    field->SetSelection(units, 0);
    const auto selectionStart = Window::Clock::now();
    draw();
    output << "Large editor first selected draw (ms) " << elapsed(selectionStart) << '\n';
    report("Large editor scroll with full selection and draw", scrollAndDraw);
    const auto selected = host->GetTextInputState();
    Require(
        selected.anchor_ == units && selected.caret_ == 0, "retain the selection while scrolling");
    if (mode.empty()) {
        field->SetSelection(1, 3);
        draw();
        TextInputEvent candidate;
        candidate.type_    = TextInputEvent::Type::MARK;
        std::size_t update = 0;
        report("Large editor change preedit and draw", [&] {
            // Different lengths move the display offsets of all blocks after the edit.
            candidate.text_     = ++update % 2 ? u"候" : u"候補😎";
            candidate.mark_end_ = candidate.text_.size();
            Require(host->OnTextInput(candidate), "update the native candidate text");
            draw();
        });
        const auto active = host->GetTextInputState();
        Require(
            active.marked_ == candidate.text_ && active.caret_ == 3 && field->GetText() == document,
            "retain committed offsets while the IME updates the displayed value");
        Require(
            host->OnTextInput({.type_ = TextInputEvent::Type::UNMARK}),
            "cancel the overlay without changing the text");
        draw();
        Require(
            host->GetTextInputState().marked_.empty() && field->GetText() == document &&
                host->OnTextInput(candidate) &&
                host->OnTextInput({.type_ = TextInputEvent::Type::CONFIRM_MARKED}) &&
                field->GetText().starts_with("文候補😎文") &&
                host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                field->GetText() == document,
            "cancel, confirm, and undo a preedit that changes the display offsets");
        const auto lineEnd     = static_cast<std::size_t>(Benchmark::kLargeEditorLineLength + 1);
        candidate.replacement_ = std::pair(lineEnd - 1, lineEnd + 1);
        Require(host->OnTextInput(candidate), "stage preedit across an existing hard break");
        draw();
        Require(
            host->GetTextInputState().marked_ == candidate.text_ &&
                host->OnTextInput({.type_ = TextInputEvent::Type::UNMARK}) &&
                field->GetText() == document,
            "lay out and undo a candidate spanning two hard lines");
    }
    if (mode == "single-paragraph") {
        field->SetSelection(0, 0);
        const auto editStart = Window::Clock::now();
        Require(host->OnTextInput(edit), "commit the profiled edit");
        const auto inputMs      = elapsed(editStart);
        const auto contextStart = Window::Clock::now();
        Require(host->GetTextInputState().caret_ == 1, "resolve the profiled edit geometry");
        const auto contextMs  = elapsed(contextStart);
        const auto paintStart = Window::Clock::now();
        draw();
        output << "Large editor profiled edit (ms) dispatch and IME context " << inputMs
               << " context reread " << contextMs << " paint " << elapsed(paintStart) << '\n';
        Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)), "undo the profiled edit");
        TextInputEvent echo;
        echo.type_              = TextInputEvent::Type::REPLACE;
        echo.text_              = u"文";
        echo.replacement_       = std::pair<std::size_t, std::size_t>{0, 1};
        echo.exact_replacement_ = true;
        std::size_t nativeCaret = 0;
        report("Large editor unchanged native replacement and draw", [&] {
            nativeCaret           = 1 - nativeCaret;
            echo.selection_after_ = std::pair(std::size_t{0}, nativeCaret);
            Require(host->OnTextInput(echo), "apply a native selection-only replacement");
            draw();
        });
        field->SetSelection(0, 0);
        echo       = {};
        echo.type_ = TextInputEvent::Type::MARK;
        echo.text_ = u"候補";
        Require(host->OnTextInput(echo), "shape the initial native preedit");
        draw();
        report("Large editor unchanged preedit and draw", [&] {
            echo.mark_start_ = echo.mark_end_ = 1 - echo.mark_end_;
            Require(host->OnTextInput(echo), "move the caret within existing preedit");
            draw();
        });
        Require(
            field->GetText() == document && host->GetTextInputState().marked_ == u"候補",
            "move the native selection without changing the committed value or preedit");
    }
    field->SetSelection(units, units);
    draw();
    const auto tail = host->GetTextInputState();
    Require(
        tail.caret_ == units && tail.y_ >= 0 && tail.y_ + tail.height_ <= 480,
        "bring the insertion caret at the end of the document into view");
    field->SetSelection(0, 0);
    draw();
    const auto head = host->GetTextInputState();
    Require(
        head.caret_ == 0 && std::abs(head.y_ - firstCaret.y_) < 1,
        "jump back to the original caret position without accumulating scroll error");
    if (mode != "single-paragraph") {
        constexpr int kBoundaryLine = 16;
        std::size_t   boundary      = 0;
        for (int index = 0; index < kBoundaryLine; ++index) {
            boundary += Benchmark::kLargeEditorLineLength + std::to_string(index).size() + 1;
        }
        field->SetSelection(boundary, boundary);
        draw();
        const auto state = host->GetTextInputState();
        Require(
            state.y_ >= 0 && state.y_ + state.height_ <= 480,
            "keep a caret at a shaped block boundary in the viewport");
        const auto x = state.x_ + 0.1f;
        const auto y = state.y_ + state.height_ / 2;
        host->OnPointer({PointerEvent::Type::DOWN, x, y});
        host->OnPointer({PointerEvent::Type::UP, x, y});
        Require(
            host->GetTextInputState().caret_ == boundary,
            "map a visible block's pointer location to the original text offset");
        edit.text_ = u"👩🏽‍💻";
        Require(host->OnTextInput(edit), "insert a joined emoji at the block boundary");
        draw();
        field->SetSelection(boundary + 1, boundary + 1);
        Require(
            host->GetTextInputState().caret_ == boundary, "keep the caret before a joined emoji");
        Require(
            host->OnTextInput(MakeTextCommand(TextCommand::RIGHT)) &&
                host->GetTextInputState().caret_ == boundary + edit.text_.size() &&
                host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)) &&
                field->GetText() == document,
            "traverse and delete the full joined emoji in the visible block");
        edit.text_ = u"\r\n";
        Require(host->OnTextInput(edit), "insert a hard break within the indexed document");
        draw();
        field->SetSelection(boundary + 1, boundary + 1);
        Require(
            host->GetTextInputState().caret_ == boundary &&
                host->OnTextInput(MakeTextCommand(TextCommand::RIGHT)) &&
                host->GetTextInputState().caret_ == boundary + 2 &&
                host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                field->GetText() == document,
            "move across a CRLF boundary and restore the indexed document");
        edit.type_     = TextInputEvent::Type::MARK;
        edit.text_     = u"候";
        edit.mark_end_ = 1;
        Require(host->OnTextInput(edit), "stage native preedit at a shaped block boundary");
        draw();
        Require(
            host->GetTextInputState().marked_ == u"候" && field->GetText() == document,
            "keep the candidate separate from the committed document across blocks");
    }
    if (mode == "mixed-paragraph") {
        field->SetSelection(middleOffset, middleOffset);
        draw();
        const auto middle = host->GetTextInputState();
        Require(
            middle.caret_ == middleOffset && middle.y_ >= 0 && middle.y_ + middle.height_ <= 480,
            "reveal the caret inside the isolated paragraph, expected offset " +
                std::to_string(middleOffset) + ", actual " + std::to_string(middle.caret_) +
                ", y " + std::to_string(middle.y_));
        const auto x = middle.x_ + .1f;
        const auto y = middle.y_ + middle.height_ / 2;
        host->OnPointer({PointerEvent::Type::DOWN, x, y});
        host->OnPointer({PointerEvent::Type::UP, x, y});
        Require(
            host->GetTextInputState().caret_ == middleOffset,
            "retain the original code-unit offset when hit testing the isolated paragraph");

        // Keep focus and the caret inside the large paragraph while drawing short lines above it.
        PointerEvent toTop{PointerEvent::Type::SCROLL, 30, 30};
        toTop.scroll_y_ = -1e7f;
        host->OnPointer(toTop);
        report("Large editor resize with offscreen paragraph and draw", [&] {
            narrow = !narrow;
            draw(narrow ? 640 : 720);
        });
        const auto passive = host->QueryTextInputState(TextInputQuery::VISIBLE_SURROUNDING);
        Require(
            passive.enabled_ && passive.caret_ == middleOffset && passive.height_ == 0 &&
                passive.surrounding_ && passive.surrounding_->first_ == middleOffset,
            "synchronize the input method context without positioning the offscreen caret");
        const auto offscreen = host->GetTextInputState();
        Require(
            offscreen.caret_ == middleOffset && offscreen.y_ > 480,
            "preserve the offscreen caret and resolve exact geometry when requested");
        field->SetSelection(middleOffset + 1, middleOffset + 1);
        draw(narrow ? 640 : 720);
        const auto revealed = host->QueryTextInputState(TextInputQuery::VISIBLE_CARET);
        Require(
            revealed.caret_ == middleOffset + 1 && revealed.height_ > 0 && revealed.y_ >= 0 &&
                revealed.y_ + revealed.height_ <= 480,
            "measure the paragraph when the caret is revealed again");
    }
}

/**
 * @brief Exercise Unicode word motion, reversed selections and reversible deletion.
 */
void CheckEditorWordCommands() {
    using Motion     = Detail::TextWordNavigation::Motion;
    const auto field = std::make_shared<TextField>();
    const auto host  = ElementHost::Attach(std::make_shared<TestWindow>(), field);
    const auto key   = [&](TextCommand command, bool extend = false) {
        return host->OnTextInput(MakeTextCommand(command, extend));
    };
    const auto selection = [&] {
        const auto state = host->QueryTextInputState(TextInputQuery::SUMMARY);
        return std::pair{state.anchor_, state.caret_};
    };
    const auto requireSelection = [&](std::size_t anchor, std::size_t caret) {
        return selection() == std::pair{anchor, caret};
    };
    constexpr std::string_view kText = "alpha café　👩‍💻 beta";
    Require(host && field->RequestFocus() && field->SetText(kText), "focus a multilingual editor");
    field->SetSelection(0, 0);
    Require(
        key(TextCommand::NEXT_WORD_START) && requireSelection(6, 6) &&
            key(TextCommand::NEXT_WORD_START) && requireSelection(11, 11) &&
            key(TextCommand::NEXT_WORD_END) && requireSelection(16, 16),
        "seek successive word starts and cross an entire joined emoji to its end");
    Require(
        key(TextCommand::PREVIOUS_WORD_START, true) && requireSelection(16, 11) &&
            key(TextCommand::DELETE_WORD_BACKWARD) && field->GetText() == "alpha café　 beta" &&
            key(TextCommand::UNDO) && field->GetText() == kText && requireSelection(16, 11),
        "delete the reversed word selection and restore both endpoints on undo");
    Require(
        field->SetText("blue green") && key(TextCommand::PREVIOUS_WORD_START) &&
            requireSelection(5, 5) && key(TextCommand::DELETE_WORD_FORWARD) &&
            field->GetText() == "blue ",
        "resolve a word against the new document after replacing previously cached text");

    Require(
        field->SetInputType(TextField::InputType::PASSWORD) && field->SetText("one two") &&
            key(TextCommand::PREVIOUS_WORD_START) && key(TextCommand::DELETE_WORD_FORWARD) &&
            field->GetText().empty(),
        "treat masked text as one word");

    std::u16string             large;
    Detail::TextWordNavigation navigation;
    for (std::size_t index = 0; index < 110000; ++index) {
        large.append(u"alpha ");
    }
    std::size_t offset = 330000;
    for (std::size_t index = 0; index < 2000; ++index) {
        offset = navigation.Move(large, 1, offset, Motion::NEXT_START);
    }
    Require(offset == 342000, "navigate locally through a 660,000-unit document");
}

/**
 * @brief Verify edit deltas restore text, directional selections and redo ownership.
 */
void CheckEditorHistory() {
    auto field = std::make_shared<TextField>();
    auto host  = ElementHost::Attach(std::make_shared<TestWindow>(), field);
    Require(host && field->RequestFocus() && field->SetText("A😎Z"), "focus an editor with emoji");
    const auto key = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };
    const auto selected = [&](std::size_t anchor, std::size_t caret) {
        const auto state = host->GetTextInputState();
        return state.anchor_ == anchor && state.caret_ == caret;
    };
    unsigned changes = 0;
    field->SetOnTextChanged([&](TextField&) { ++changes; });
    field->SetSelection(3, 1);
    TextInputEvent edit;
    edit.type_              = TextInputEvent::Type::REPLACE;
    edit.text_              = u"A🙂Z";
    edit.replacement_       = std::pair<std::size_t, std::size_t>{0, 4};
    edit.selection_after_   = std::pair<std::size_t, std::size_t>{1, 3};
    edit.exact_replacement_ = true;
    Require(
        host->OnTextInput(edit) && field->GetText() == "A🙂Z" && selected(1, 3),
        "apply a native replacement with unchanged text and a shared surrogate prefix");
    field->SetSelection(4, 3);
    Require(
        key(TextCommand::UNDO) && field->GetText() == "A😎Z" && selected(3, 1),
        "undo a delta and restore the original backward selection");
    field->SetSelection(0, 1);
    Require(
        key(TextCommand::REDO) && field->GetText() == "A🙂Z" && selected(4, 3) &&
            key(TextCommand::UNDO) && selected(0, 1),
        "save each selection at the time history is traversed");

    edit.text_ = u"A😎Z";
    Require(
        host->OnTextInput(edit) && changes == 4 && selected(1, 3),
        "leave history intact when native input changes only the selection");
    edit.text_.assign(1, static_cast<char16_t>(0xd800));
    Require(
        host->OnTextInput(edit) && changes == 4 && key(TextCommand::REDO) &&
            field->GetText() == "A🙂Z" && changes == 5,
        "preserve redo after rejecting malformed replacement text");
    Require(key(TextCommand::UNDO), "move to the history branch point");
    field->SetSelection(4, 4);
    TextInputEvent input;
    input.type_ = TextInputEvent::Type::COMMIT;
    input.text_ = u"!";
    Require(
        host->OnTextInput(input) && key(TextCommand::REDO) && field->GetText() == "A😎Z!",
        "discard the superseded redo branch after a new edit");

    Require(field->SetText("start"), "prepare native confirmation");
    input.type_ = TextInputEvent::Type::MARK;
    input.text_ = u"候";
    Require(host->OnTextInput(input), "retain temporarily marked text");
    input.type_ = TextInputEvent::Type::CONFIRM_MARKED;
    input.text_.clear();
    Require(
        host->OnTextInput(input) && field->GetText() == "start候" && key(TextCommand::UNDO) &&
            field->GetText() == "start",
        "confirm a borrowed preedit and undo it as one edit");

    Require(
        field->SetText("12.5") && field->SetInputType(TextField::InputType::NUMBER),
        "prepare a numeric editor");
    input.type_ = TextInputEvent::Type::COMMIT;
    input.text_ = u".";
    Require(
        host->OnTextInput(input) && field->GetText() == "12.5", "reject a second decimal point");
    Require(field->SetInputType(TextField::InputType::PASSWORD), "prepare a private editor");
    input.text_ = u"x";
    Require(
        host->OnTextInput(input) && key(TextCommand::UNDO) && field->GetText() == "12.5x",
        "leave password edits out of history");

    auto parent = std::make_shared<ElementGroup>();
    auto nested = std::make_shared<TextField>();
    Require(parent->AddChild(nested), "attach an editor with an ancestor event listener");
    auto nestedHost = ElementHost::Attach(std::make_shared<TestWindow>(), parent);
    Require(nestedHost && nested->RequestFocus(), "focus the nested editor");
    std::string received;
    bool        callbackCalled = false;
    parent->AddEventListener("text-changed", EventPhase::BUBBLE, [&](ViewEvent& event) {
        received = std::get<std::string>(event.GetValue());
        event.PreventDefault();
    });
    nested->SetOnTextChanged([&](TextField&) { callbackCalled = true; });
    Require(
        nestedHost->OnTextInput(input) && received == "x" && !callbackCalled,
        "emit the text payload to ancestors and honor cancellation of the callback");
}

/**
 * @brief Check native candidate coordinates at the boundaries of shaped emoji clusters.
 */
void CheckEmojiCaret() {
    auto window  = std::make_shared<TestWindow>();
    auto field   = std::make_shared<TextField>();
    auto host    = ElementHost::Attach(window, field);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(host && surface && field->RequestFocus(), "attach and focus the emoji editor");
    const auto sample = [&] {
        host->Draw(*surface->getCanvas(), window->GetMetrics());
        return host->GetTextInputState();
    };
    const auto start = sample();
    TextInputEvent input;
    input.type_ = TextInputEvent::Type::COMMIT;
    input.text_ = u"😎";
    Require(host->OnTextInput(input), "insert the first emoji");
    const auto first = sample();
    Require(host->OnTextInput(input), "insert another emoji");
    const auto second = sample();
    Require(
        first.caret_ == 2 && second.caret_ == 4 && first.x_ > start.x_ && second.x_ > first.x_,
        "move the caret to the end of each emoji grapheme");
    Require(host->OnTextInput(MakeTextCommand(TextCommand::LEFT)), "move left by one emoji");
    const auto middle = sample();
    Require(
        middle.caret_ == 2 && std::abs(middle.x_ - first.x_) < 0.75f,
        "place the caret between the two emoji glyphs");
    Require(field->SetText("👩‍💻"), "shape a joined emoji grapheme");
    const auto joined = sample();
    Require(
        joined.caret_ == 5 && joined.x_ > start.x_ &&
            host->OnTextInput(MakeTextCommand(TextCommand::LEFT)) && sample().caret_ == 0,
        "use the full grapheme when placing and moving the joined emoji caret");
    input.type_ = TextInputEvent::Type::MARK;
    input.text_ = u"😎😎";
    input.mark_start_ = 1;
    input.mark_end_ = 4;
    Require(host->OnTextInput(input) && sample().x_ > first.x_, "anchor an IME preedit after emoji");
    const auto marked = host->GetTextInputState();
    Require(marked.marked_start_ == 0 && marked.marked_end_ == 4,
            "align native preedit endpoints to complete UTF-16 scalars");
    input.replacement_ = std::pair<std::size_t, std::size_t>{1, 2};
    input.text_        = u"candidate";
    Require(
        host->OnTextInput(input) && host->GetTextInputState().marked_ == marked.marked_,
        "preserve composition when a mark would replace half a surrogate pair");
    input.replacement_.reset();
    input.text_ = std::u16string(1, static_cast<char16_t>(0xd800));
    Require(
        host->OnTextInput(input) && host->GetTextInputState().marked_ == marked.marked_,
        "reject malformed UTF-16 preedit without changing the current composition");

    Require(field->SetText("👩💻!"), "place separate emoji on each side of a selection");
    field->SetSelection(2, 2);
    input.type_ = TextInputEvent::Type::COMMIT;
    input.text_ = u"\u200D";
    Require(
        host->OnTextInput(input) && field->GetText() == "👩‍💻!" && sample().caret_ == 5,
        "place the caret after a grapheme formed by joining both sides of an edit");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)) && field->GetText() == "!" &&
            host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
            field->GetText() == "👩‍💻!" && sample().caret_ == 5 &&
            host->OnTextInput(MakeTextCommand(TextCommand::REDO)) && field->GetText() == "!" &&
            sample().caret_ == 0,
        "delete one joined grapheme and restore its caret through undo and redo");

    Require(field->SetText("abc"), "prepare ordinary scalar boundaries");
    field->SetSelection(1, 1);
    Require(
        sample().caret_ == 1 && field->SetText("e\u0301x"),
        "replace the document with different boundaries at the same UTF-16 length");
    field->SetSelection(1, 1);
    Require(sample().caret_ == 0, "invalidate cached boundaries even for same-length text");
}

/**
 * @brief Verify that native input observes current caret geometry before Skia paints again.
 */
void CheckImmediateCandidateGeometry() {
    auto window  = std::make_shared<TestWindow>();
    auto field   = std::make_shared<TextField>();
    auto host    = ElementHost::Attach(window, field);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(160, 56));
    Require(
        host && surface && field->SetSize(SkSize::Make(144, 36)) && field->RequestFocus(),
        "attach an editor with a bounded text viewport");
    const auto draw                  = [&] { host->Draw(*surface->getCanvas(), {160, 56, 1}); };
    const auto requirePaintAgreement = [&](const TextInputState& before) {
        draw();
        const auto after = host->GetTextInputState();
        Require(
            before.x_ == after.x_ && before.y_ == after.y_ && before.height_ == after.height_,
            "paint and native query agree on the candidate rectangle");
    };

    draw();
    const auto     start = host->GetTextInputState();
    TextInputEvent edit;
    edit.type_ = TextInputEvent::Type::COMMIT;
    edit.text_ = u"😎";
    Require(host->OnTextInput(edit), "commit an emoji without presenting a frame");
    const auto first = host->GetTextInputState();
    Require(
        first.caret_ == 2 && first.x_ > start.x_ && first.y_ == start.y_,
        "candidate placement advances immediately after committing an emoji");

    edit.type_     = TextInputEvent::Type::MARK;
    edit.text_     = u"漢🙂";
    edit.mark_end_ = 3;
    Require(host->OnTextInput(edit), "start IME composition before the next paint");
    const auto marked = host->GetTextInputState();
    Require(
        marked.marked_ == edit.text_ && marked.x_ > first.x_,
        "candidate placement tracks the current end of marked text before paint");
    const auto summary = host->QueryTextInputState(TextInputQuery::SUMMARY);
    const auto caret   = host->QueryTextInputState(TextInputQuery::CARET);
    const auto text    = host->QueryTextInputState(TextInputQuery::TEXT);
    Require(
        summary.text_.empty() && summary.marked_.empty() && summary.height_ == 0 &&
            summary.GetTextLength() == first.text_.size() && summary.GetMarkedLength() == 3 &&
            summary.marked_replacement_ == marked.marked_replacement_ &&
            summary.focus_session_ == marked.focus_session_,
        "query committed and preedit ranges without copying text or resolving geometry");
    Require(
        caret.text_.empty() && caret.marked_.empty() && caret.x_ == marked.x_ &&
            caret.y_ == marked.y_ && caret.height_ == marked.height_ && text.height_ == 0 &&
            text.text_ == marked.text_ && text.marked_ == marked.marked_,
        "resolve native candidate geometry and text through independent queries");
    requirePaintAgreement(marked);
    edit.type_ = TextInputEvent::Type::UNMARK;
    Require(
        host->OnTextInput(edit) && host->GetTextInputState().x_ == first.x_,
        "restore the committed candidate position when cancelling preedit before paint");

    Require(field->SetText(std::string(80, 'W')), "put the caret past the horizontal viewport");
    const auto right = host->GetTextInputState();
    Require(
        std::abs(right.x_ + field->GetCaretWidth() - 136.f) <= .01f &&
            host->GetTextInputState().x_ == right.x_,
        "report the visible insertion point after pending horizontal scrolling");
    requirePaintAgreement(right);
    Require(host->OnTextInput(MakeTextCommand(TextCommand::HOME)), "return to the text start");
    const auto left = host->GetTextInputState();
    Require(left.x_ == start.x_, "report pending scroll back to the start");
    requirePaintAgreement(left);

    Require(
        field->SetMultiline(true) && field->SetText("A\nB\nC\nD\nE"),
        "edit multiple lines in a short field");
    const auto lastLine = host->GetTextInputState();
    Require(
        lastLine.y_ >= 8 && lastLine.y_ + lastLine.height_ <= 28.01f,
        "report the last line's visible caret after pending vertical scrolling");
    requirePaintAgreement(lastLine);
    field->SetSelection(0, 0);
    const auto firstLine = host->GetTextInputState();
    Require(
        firstLine.caret_ == 0 && firstLine.y_ <= lastLine.y_ && firstLine.x_ == start.x_,
        "report the first line when the insertion point returns above the current scroll");
    requirePaintAgreement(firstLine);
    Require(
        field->SetText("secret") && field->SetMultiline(false) &&
            field->SetInputType(TextField::InputType::PASSWORD),
        "prepare a password editor for scoped input queries");
    for (const auto query :
         {TextInputQuery::SUMMARY,
          TextInputQuery::TEXT,
          TextInputQuery::CARET,
          TextInputQuery::SURROUNDING,
          TextInputQuery::FULL}) {
        const auto state = host->QueryTextInputState(query);
        Require(
            state.password_ && !state.surrounding_ && !state.document_revision_ &&
                state.text_.empty() && state.GetTextLength() == 0 && state.GetMarkedLength() == 0 &&
                state.anchor_ == 0 && state.caret_ == 0,
            "withhold private context and lengths in every query");
    }
}

/**
 * @brief Check that the visible cap band is centered at 2x for single-line editor modes.
 */
void CheckSingleLineVerticalAlignment() {
    auto field   = std::make_shared<TextField>();
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, field);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(360, 104));
    Require(
        host && surface && field->SetAttribute("text-color", "#000000") &&
            field->SetAttribute("placeholder-color", "#000000") &&
            field->SetAttribute("placeholder", "CENTER") &&
            field->SetAttribute("outline-width", "0"),
        "attach the single-line alignment fixture");
    auto& canvas = *surface->getCanvas();
    canvas.scale(2, 2);
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "read editor ink at Retina scale");
    const auto inkCenter = [&](int height) {
        Require(field->SetSize(SkSize::Make(180, height)), "resize the single-line editor");
        host->Draw(canvas, {360, height * 2, 2, 0});
        int top    = height * 2;
        int bottom = -1;
        for (int y = 0; y < height * 2; ++y) {
            for (int x = 16; x < 240; ++x) {
                const auto color = pixels.getColor(x, y);
                if (SkColorGetR(color) < 64 && SkColorGetG(color) < 64 && SkColorGetB(color) < 64) {
                    top    = std::min(top, y);
                    bottom = y;
                }
            }
        }
        Require(bottom >= top, "find the field's rendered glyphs");
        return (top + bottom + 1) / 4.f;
    };
    const auto requireCentered = [&](int height, std::string_view context) {
        const float center = inkCenter(height);
        Require(
            std::abs(center - height / 2.f) <= 1.5f,
            std::string(context) + " ink center was " + std::to_string(center));
    };
    requireCentered(36, "default placeholder");
    Require(field->SetText("CENTER"), "enter a value matching the placeholder");
    requireCentered(36, "committed text");
    Require(
        field->SetText("12345") && field->SetAttribute("input-type", "number"),
        "enter a numeric value");
    requireCentered(32, "numeric input after resizing");
    Require(field->SetAttribute("input-type", "password"), "mask the same field as a password");
    requireCentered(52, "password bullets");
    Require(field->SetAttribute("text-vertical-align", "top"), "explicitly align at the top");
    const auto top = inkCenter(52);
    Require(field->SetAttribute("text-vertical-align", "bottom"), "explicitly align at the bottom");
    const auto bottom = inkCenter(52);
    Require(
        top < 21 && bottom > 31 && bottom - top >= 14,
        "retain distinct top and bottom alignment, with ink centers " + std::to_string(top) +
            " and " + std::to_string(bottom));
}

/**
 * @brief Check that the painted caret and native candidate anchor stay vertically centered.
 */
void CheckSingleLineCaretAlignment() {
    auto field   = std::make_shared<TextField>();
    auto window  = std::make_shared<TestWindow>();
    auto host    = ElementHost::Attach(window, field);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(360, 104));
    Require(
        host && surface && field->SetAttribute("text-color", "#000000") &&
            field->SetAttribute("outline-width", "0") && field->RequestFocus(),
        "attach a focused single-line caret fixture");
    auto& canvas = *surface->getCanvas();
    canvas.scale(2, 2);
    const auto sample = [&](int height) {
        Require(field->SetSize(SkSize::Make(180, height)), "resize the focused editor");
        host->Draw(canvas, {360, height * 2, 2, 0});
        return host->GetTextInputState();
    };
    const auto requireCentered = [&](int height, std::string_view context) {
        const auto state  = sample(height);
        const auto center = state.y_ + state.height_ / 2;
        Require(
            state.height_ > 0 && std::abs(center - height / 2.f) <= .25f,
            std::string(context) + " caret center was " + std::to_string(center));
        return state;
    };

    const auto empty = requireCentered(36, "empty editor");
    SkPixmap   pixels;
    Require(surface->peekPixels(&pixels), "read the painted caret pixels");
    const auto x   = static_cast<int>(std::floor(2 * (empty.x_ + .5f)));
    int        top = 0;
    while (top < 72 && pixels.getColor(x, top) != SK_ColorBLACK) {
        ++top;
    }
    int bottom = 71;
    while (bottom >= top && pixels.getColor(x, bottom) != SK_ColorBLACK) {
        --bottom;
    }
    Require(
        top <= bottom && std::abs((top + bottom + 1) / 4.f - 18.f) <= .5f,
        "paint the caret symmetrically about the editor's visual center");
    const auto barPixels = [&](const TextInputState& state) {
        Require(surface->peekPixels(&pixels), "read the rendered insertion bar width");
        const auto left = static_cast<int>(std::lround(2 * state.x_));
        const auto center = static_cast<int>(2 * state.y_ + state.height_);
        auto end = left;
        while (end < pixels.width() && pixels.getColor(end, center) == SK_ColorBLACK) {
            ++end;
        }
        return end - left;
    };
    Require(field->GetCaretWidth() == 2.f && barPixels(empty) == 4,
            "paint the default two logical pixels as four physical pixels at 2x");
    Require(field->SetAttribute("caret-width", "3") &&
                !field->SetCaretWidth(0.f) && field->GetCaretWidth() == 3.f &&
                barPixels(requireCentered(36, "configurable bar")) == 6,
            "apply a three-pixel bar through XML and reject zero without changing it");
    Require(field->SetCaretWidth(2.f), "restore the default test configuration");
    Require(field->SetText("CENTER"), "enter text between caret samples");
    Require(
        requireCentered(36, "committed text").x_ > empty.x_,
        "advance horizontally without changing the caret center");
    TextInputEvent mark;
    mark.type_     = TextInputEvent::Type::MARK;
    mark.text_     = u"漢🙂";
    mark.mark_end_ = 3;
    Require(host->OnTextInput(mark), "compose mixed script and emoji through the input host");
    Require(
        requireCentered(32, "IME composition").marked_ == mark.text_,
        "center the native candidate anchor during composition");
    Require(
        field->SetText("12345") && field->SetAttribute("input-type", "password"),
        "reuse the editor as a password field");
    const auto compact = requireCentered(12, "compact password");
    Require(
        compact.y_ >= 2 && compact.y_ + compact.height_ <= 10,
        "fit the caret inside a field shorter than the font");
}

/**
 * @brief Verify that vertical text placement affects the caret and pointer in the same way.
 */
void CheckEditorVerticalAlignment() {
    auto window  = std::make_shared<TestWindow>();
    auto field   = std::make_shared<TextField>();
    auto host    = ElementHost::Attach(window, field);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(
        host && surface && field->SetAttribute("width", "240") &&
            field->SetAttribute("height", "180") && field->RequestFocus() &&
            field->SetMultiline(true) && field->SetText("Start\nEnd"),
        "attach and focus the multiline alignment fixture");
    field->SetSelection(0, 0);
    const auto sample = [&] {
        host->Draw(*surface->getCanvas(), window->GetMetrics());
        return host->GetTextInputState();
    };
    const auto top = sample();
    Require(field->SetAttribute("text-vertical-align", "bottom"), "align text to the bottom");
    const auto bottom = sample();
    Require(field->SetAttribute("text-vertical-align", "center"), "center editor text");
    const auto center = sample();
    // The top-aligned caret can scroll a fraction of a pixel to clear the clip inset.
    Require(
        bottom.y_ > top.y_ + 20 && std::abs(center.y_ - (top.y_ + bottom.y_) / 2) < 1.f &&
            center.x_ == top.x_,
        "move the native input anchor vertically with the text block. Top y=" +
            std::to_string(top.y_) + ", center y=" + std::to_string(center.y_) +
            ", bottom y=" + std::to_string(bottom.y_) + ", center x=" + std::to_string(center.x_) +
            ", top x=" + std::to_string(top.x_) +
            ", editor height=" + std::to_string(field->GetBounds().height()));

    field->SetSelection(9, 9);
    const auto y = center.y_ + center.height_ / 2;
    window->SendPointer({PointerEvent::Type::DOWN, center.x_, y});
    window->SendPointer({PointerEvent::Type::UP, center.x_, y});
    Require(host->GetTextInputState().caret_ == 0, "hit the first centered line at its origin");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::DOWN)) && sample().caret_ == 6,
        "move down one line in the centered paragraph");
}

/**
 * @brief Exercise text and pointer dispatch while callbacks change focus or replace the root.
 */
void CheckReentrantFocus() {
    auto window  = std::make_shared<TestWindow>();
    auto root    = std::make_shared<ElementGroup>();
    auto first   = std::make_shared<TextField>();
    auto second  = std::make_shared<TextField>();
    auto host    = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(
        host && surface && root->AddChild(first) && root->AddChild(second) &&
            first->SetText("old") && first->RequestFocus(),
        "prepare two hosted editors");
    host->Draw(*surface->getCanvas(), window->GetMetrics());

    const auto input = first->AddEventListener("text-input", EventPhase::TARGET, [&](ViewEvent&) {
        Require(second->RequestFocus() && first->RequestFocus(), "return focus during an edit");
    });
    TextInputEvent commit;
    commit.type_ = TextInputEvent::Type::COMMIT;
    commit.text_ = u"!";
    Require(
        host->OnTextInput(commit) && first->GetText() == "old",
        "discard a commit from an earlier focus session on the same editor");
    first->RemoveEventListener(input);
    first->SetSelection(3, 3);
    Require(
        host->OnTextInput(commit) && first->GetText() == "old!",
        "apply the next commit to the current focus session");

    int  notifications = 0;
    bool redirect      = true;
    const auto blur = first->AddEventListener("blur", EventPhase::TARGET, [&](ViewEvent&) {
        if (std::exchange(redirect, false)) {
            Require(first->RequestFocus() && second->RequestFocus(), "redirect during blur");
        }
    });
    const auto focus = second->AddEventListener(
        "focus", EventPhase::TARGET, [&](ViewEvent&) { ++notifications; });
    Require(second->RequestFocus() && notifications == 1, "notify the surviving focus once");
    first->RemoveEventListener(blur);
    second->RemoveEventListener(focus);

    auto next = std::make_shared<TextField>();
    Require(next->SetText("new"), "prepare the replacement editor");
    bool cancelled = false;
    first->SetPointerHandler([&](const PointerEvent& event) {
        if (event.type_ == PointerEvent::Type::CANCEL) {
            cancelled = true;
            Require(next->RequestFocus(), "focus the replacement during pointer cancellation");
        }
        return false;
    });
    const auto field = first->GetBounds();
    window->SendPointer({PointerEvent::Type::DOWN, field.centerX(), field.centerY()});
    auto preedit  = commit;
    preedit.type_ = TextInputEvent::Type::MARK;
    Require(
        host->OnTextInput(preedit) && host->GetTextInputState().marked_ == u"!",
        "start a captured preedit");
    Require(host->SetRoot(next) && cancelled, "cancel the press when replacing the root");
    const auto state = host->GetTextInputState();
    Require(
        state.enabled_ && state.text_ == u"new" && state.marked_.empty(),
        "retain the replacement editor's own text input context");
    first->SetPointerHandler({});
    window->SendPointer({PointerEvent::Type::UP, field.centerX(), field.centerY()});

    Require(
        host->SetRoot(root) && first->RequestFocus() && host->GetTextInputState().marked_.empty(),
        "clear preedit when the old editor is detached");
    Require(host->SetRoot(next) && host->SetRoot(root), "restore a tree with no active editor");
    const auto command = root->AddEventListener("key-command", EventPhase::TARGET, [&](ViewEvent&) {
        Require(host->SetRoot(next) && host->SetRoot(root), "reinstall the root during Tab");
    });
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::TAB)) && !host->GetTextInputState().enabled_,
        "discard default keyboard navigation when the listener reinstalls the tree");
    root->RemoveEventListener(command);
}

/**
 * @brief Exercise byte-addressed native editing through a real hosted TextField.
 */
void CheckByteAddressedIme() {
    auto root  = std::make_shared<ElementGroup>();
    auto field = std::make_shared<TextField>();
    auto other = std::make_shared<TextField>();
    auto host  = ElementHost::Attach(std::make_shared<TestWindow>(), root);
    Require(host && root->AddChild(field) && root->AddChild(other), "host two text input targets");
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    Require(static_cast<bool>(surface), "allocate byte-addressed editor fixture");
    Require(
        field->SetText("x你🙂中e\u0301y") && other->SetText("next"), "create mixed Unicode inputs");
    host->Draw(*surface->getCanvas(), {320, 240, 1, 0});
    Require(field->RequestFocus(), "activate the first editing session");
    field->SetSelection(4, 2);
    const auto            beforeEdit   = host->GetTextInputState();
    constexpr std::size_t kNativeLimit = 4000;
    const auto            surrounding  = Detail::MakeUtf8SurroundingText(beforeEdit, kNativeLimit);
    const auto            limited      = host->QueryTextInputState(TextInputQuery::SURROUNDING);
    Require(
        surrounding && limited.text_.empty() &&
            limited.GetTextLength() == beforeEdit.text_.size() &&
            limited.surrounding_ == surrounding && limited.x_ == beforeEdit.x_ &&
            limited.y_ == beforeEdit.y_ && surrounding->cursor_ == 4 && surrounding->anchor_ == 8 &&
            !surrounding->GetReplacementRange(1, 0) && !surrounding->GetReplacementRange(0, 1),
        "reject split scalar offsets and preserve reversed native selection");
    const auto replace = Detail::MakeUtf8SurroundingEdit(limited, &*surrounding, 3, 3, "候");
    unsigned   edits   = 0;
    field->SetOnTextChanged([&](TextField&) { ++edits; });
    Require(
        replace && host->OnTextInput(*replace) && edits == 1 && field->GetText() == "x候e\u0301y",
        "delete surrounding UTF-8 and commit the candidate once");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
            field->GetText() == "x你🙂中e\u0301y" && host->GetTextInputState().anchor_ == 4 &&
            host->GetTextInputState().caret_ == 2,
        "undo the complete compositor transaction in one step");
    const auto deletion = Detail::MakeUtf8SurroundingEdit(limited, &*surrounding, 3, 3, {});
    Require(
        deletion && host->OnTextInput(*deletion) && field->GetText() == "x🙂e\u0301y" &&
            host->GetTextInputState().anchor_ == 3 && host->GetTextInputState().caret_ == 1,
        "delete around a selection without deleting or reversing the selected text");

    Require(field->SetText("e\u0301"), "prepare a grapheme containing two code points");
    field->SetSelection(2, 2);
    const auto combiningState = host->GetTextInputState();
    const auto combiningText  = Detail::MakeUtf8SurroundingText(combiningState, kNativeLimit);
    Require(combiningText.has_value(), "encode a composed grapheme for native editing");
    const auto combiningEdit =
        Detail::MakeUtf8SurroundingEdit(combiningState, &*combiningText, 2, 0, {});
    Require(
        combiningEdit && host->OnTextInput(*combiningEdit) && field->GetText() == "e",
        "honor a valid native sub-grapheme deletion");
    Require(
        other->RequestFocus() &&
            host->GetTextInputState().focus_session_ != beforeEdit.focus_session_ &&
            field->RequestFocus() &&
            host->GetTextInputState().focus_session_ != beforeEdit.focus_session_,
        "distinguish focus revisions across editors and when refocusing the same element");

    auto large = beforeEdit;
    large.text_.assign(3000, u'中');
    large.anchor_ = large.caret_ = 1500;
    const auto bounded           = Detail::MakeUtf8SurroundingText(large, kNativeLimit);
    Require(bounded && bounded->text_.size() == 3999, "truncate context using UTF-8 byte length");
    large.anchor_ = 0;
    Require(
        !Detail::MakeUtf8SurroundingText(large, kNativeLimit),
        "reject an oversized native selection");
    large.text_               = u"x🙂y";
    large.anchor_             = 1;
    large.caret_              = 3;
    large.marked_replacement_ = std::pair<std::size_t, std::size_t>{1, 3};
    const auto composing      = Detail::MakeUtf8SurroundingText(large, kNativeLimit);
    Require(
        composing && composing->text_ == "xy" && composing->anchor_ == 1 &&
            composing->cursor_ == 1 &&
            composing->GetReplacementRange(1, 1) ==
                std::optional(std::pair<std::size_t, std::size_t>{0, 4}),
        "exclude the preedit replacement while retaining document offset mapping");
    const auto keepPreeditSpan    = Detail::MakeUtf8SurroundingEdit(large, &*composing, 1, 1, {});
    auto       compactComposition = large;
    compactComposition.text_.clear();
    Require(
        keepPreeditSpan && keepPreeditSpan->text_ == u"🙂" &&
            !Detail::MakeUtf8SurroundingEdit(compactComposition, &*composing, 1, 1, {}),
        "preserve committed text underneath a marked replacement during deletion-only IME");
    large.password_ = true;
    Require(
        !Detail::MakeUtf8SurroundingText(large, kNativeLimit), "withhold private editor context");
}

/**
 * @brief Measure repeated native context queries for a half-million-character editor.
 * @param output Stream receiving time and retained payload size.
 */
void CheckLargeSurroundingContext(std::ostream& output) {
    std::string half;
    half.reserve(250000);
    std::string line(79, 'a');
    line += '\n';
    for (int row = 0; row < 3125; ++row) {
        half += line;
    }
    auto field = std::make_shared<TextField>();
    auto host  = ElementHost::Attach(std::make_shared<TestWindow>(), field);
    Require(
        host && field->SetMultiline(true) && field->SetText(half + "x你🙂中y" + half) &&
            field->RequestFocus(),
        "load half a million characters into the hosted editor");
    const auto first = half.size() + 2;
    const auto last  = first + 2;
    field->SetSelection(last, first);
    field->Layout(SkSize::Make(720, 480));
    const auto full    = host->GetTextInputState();
    const auto bounded = host->QueryTextInputState(TextInputQuery::SURROUNDING);
    Require(
        bounded.text_.empty() && bounded.marked_.empty() &&
            bounded.GetTextLength() == full.text_.size() &&
            bounded.surrounding_ == Detail::MakeUtf8SurroundingText(full, 4000) &&
            bounded.surrounding_ && bounded.surrounding_->text_.size() <= 4000 &&
            bounded.surrounding_->first_ == first && bounded.surrounding_->last_ == last,
        "match a full snapshot's byte encoding and document offsets using bounded context");
    const auto report = [&](std::string_view label, TextInputQuery query) {
        std::array<double, 256> samples{};
        for (auto& sample : samples) {
            const auto before = Window::Clock::now();
            const auto state  = host->QueryTextInputState(query);
            sample =
                std::chrono::duration<double, std::micro>(Window::Clock::now() - before).count();
            Require(state.enabled_ && state.caret_ == first, "read the current document caret");
        }
        std::ranges::sort(samples);
        output << label << " context (µs), p50 " << samples[samples.size() / 2] << " p95 "
               << samples[243] << '\n';
    };
    report("Full", TextInputQuery::FULL);
    report("Bounded", TextInputQuery::SURROUNDING);
    const auto edit = Detail::MakeUtf8SurroundingEdit(bounded, &*bounded.surrounding_, 3, 3, {});
    Require(
        edit && host->OnTextInput(*edit) && field->GetText() == half + "x🙂y" + half &&
            host->QueryTextInputState(TextInputQuery::SUMMARY).document_revision_ !=
                bounded.document_revision_,
        "preserve reversed selection and invalidate the document generation after byte deletion");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
            field->GetText() == half + "x你🙂中y" + half,
        "undo the native deletion as one edit");
    field->SetSelection(0, last);
    const auto largeSelection = host->QueryTextInputState(TextInputQuery::SURROUNDING);
    Require(
        !largeSelection.surrounding_ && largeSelection.text_.empty(),
        "withhold an oversized selection without copying the document");
}

/**
 * @brief Compare rich-text blocks against independent paragraphs and the full document height.
 */
void CheckRichTextBlockLayout() {
    using namespace skia::textlayout;
    std::string text;
    std::vector<std::size_t> paragraphEnds;
    for (int row = 0; row < 340; ++row) {
        text += "שלום " + std::to_string(row) + " · العربية · 重点 👩‍💻 ";
        if (row % 2 == 0) {
            text += "This is a longer wrapped sentence with a soft line break.";
        }
        text += row % 3 == 0 ? "\r\n" : row % 3 == 1 ? "\n" : "\u2029";
        paragraphEnds.push_back(text.size());
    }
    auto rich = std::make_shared<RichText>();
    ElementGroup root;
    Require(rich->SetRuns({{.text_ = text}}) && root.AddChild(rich), "create mixed-direction blocks");
    Require(rich->SetAttribute("text-align", "justify"), "configure justified rich text");
    constexpr int width = 276;
    constexpr int height = 145;
    root.Layout(SkSize::Make(width, 100000), YGDirectionRTL);

    TextStyle defaults;
    defaults.setFontSize(13);
    defaults.setColor(SkColorSetRGB(28, 31, 38));
    ParagraphStyle style;
    style.setTextStyle(defaults);
    style.setTextAlign(TextAlign::kJustify);
    style.setTextDirection(TextDirection::kRtl);
    const auto shape = [&](std::string_view span) {
        auto builder = ParagraphBuilder::make(style, Detail::GetTextFonts(), Detail::GetTextUnicode());
        builder->addText(span.data(), span.size());
        auto paragraph = builder->Build();
        paragraph->layout(width);
        return paragraph;
    };
    const auto reference = shape(text);
    Require(std::abs(rich->GetBounds().height() - reference->getHeight()) <= 1,
            "block boundaries preserve exact wrapped height without extra blank lines");

    // Shape each hard paragraph independently for the pixel reference. A single Skia run
    // can accumulate advances across thousands of glyphs before wrapping into visual lines.
    std::vector<std::pair<float, std::unique_ptr<Paragraph>>> referenceRows;
    std::size_t start = 0;
    float cumulativeHeight = 0;
    for (const auto end : paragraphEnds) {
        auto paragraph = shape(std::string_view(text).substr(start, end - start));
        const auto paragraphHeight = paragraph->getHeight();
        LineMetrics trailing;
        Require(paragraph->getLineMetricsAt(
                    static_cast<int>(paragraph->lineNumber()) - 1, &trailing),
                "measure the hard paragraph's final visual line");
        referenceRows.emplace_back(cumulativeHeight, std::move(paragraph));
        cumulativeHeight += end == text.size()
                                ? paragraphHeight : paragraphHeight - static_cast<float>(trailing.fHeight);
        start = end;
    }
    Require(std::abs(cumulativeHeight - reference->getHeight()) <= 1,
            "independent hard paragraphs preserve the full document height");

    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
    auto expected = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
    for (int top = 0; top < static_cast<int>(reference->getHeight()); top += height) {
        {
            auto& canvas = *surface->getCanvas();
            canvas.clear(SK_ColorWHITE);
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.translate(0, -top);
            rich->Paint(canvas);
        }
        auto* canvas = expected->getCanvas();
        canvas->clear(SK_ColorWHITE);
        for (const auto& [offset, paragraph] : referenceRows) {
            if (offset < top + height && offset + paragraph->getHeight() >= top) {
                paragraph->paint(canvas, 0, offset - top);
            }
        }
        SkPixmap actual;
        SkPixmap referencePixels;
        Require(surface->peekPixels(&actual) && expected->peekPixels(&referencePixels),
                "read matching paragraph viewports");
        for (int y = 0; y < height; ++y) {
            const auto* row = actual.addr32(0, y);
            const auto mismatch = std::mismatch(row, row + width, referencePixels.addr32(0, y));
            if (mismatch.first != row + width) {
                std::cerr << "Rich text block pixel at " << mismatch.first - row << ','
                          << top + y << " (viewport starts at " << top << ") actual "
                          << *mismatch.first << ", expected " << *mismatch.second << '\n';
            }
            Require(mismatch.first == row + width,
                    "hard-paragraph partitioning preserves bidi, wrapping and glyph placement");
        }
    }
}

/**
 * @brief Compare retained rich-text blocks with a fresh layout after insertions and removals.
 */
void CheckRichTextBlockEdits() {
    auto imageSurface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(17, 14));
    imageSurface->getCanvas()->clear(SK_ColorRED);
    const auto image = imageSurface->makeImageSnapshot();
    std::vector<RichTextRun> model{{.text_ = std::string(767, 'x') + "\r"},
                                  {.text_ = "Document begins\n"}};
    for (int line = 0; line < 420; ++line) {
        model.push_back({.text_ = "Row " + std::to_string(line) + " — 记录 ", .bold_ = true});
        model.push_back({.text_ = "[red]", .image_ = image});
        model.push_back({.text_ = " content\n"});
    }
    auto edited = std::make_shared<RichText>();
    ElementGroup editedRoot;
    Require(edited->SetRuns(model) && editedRoot.AddChild(edited), "prepare retained rich blocks");
    constexpr int width = 280;
    constexpr int height = 135;
    const auto bounds = SkSize::Make(width, 100000);
    editedRoot.Layout(bounds);

    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
    auto expected = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
    const auto paint = [&](RichText& rich, SkSurface& target, int top) {
        auto& canvas = *target.getCanvas();
        canvas.clear(SK_ColorWHITE);
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.translate(0, -top);
        rich.Paint(canvas);
    };
    const auto check = [&] {
        auto fresh = std::make_shared<RichText>();
        ElementGroup freshRoot;
        Require(fresh->SetRuns(model) && freshRoot.AddChild(fresh), "prepare fresh comparison");
        freshRoot.Layout(bounds);
        editedRoot.Layout(bounds);
        const auto documentHeight = fresh->GetBounds().height();
        Require(edited->GetBounds().height() == documentHeight &&
                    edited->GetText() == fresh->GetText(),
                "incremental edits preserve measured height and document offsets");
        edited->SetSelection(0, edited->GetText().size());
        fresh->SetSelection(0, fresh->GetText().size());
        Require(edited->GetSelectedText() == fresh->GetSelectedText(),
                "preserve image alternate text after shifting the suffix");
        for (int top = 0; top < static_cast<int>(documentHeight); top += height) {
            paint(*edited, *surface, top);
            paint(*fresh, *expected, top);
            SkPixmap actual;
            SkPixmap reference;
            Require(surface->peekPixels(&actual) && expected->peekPixels(&reference),
                    "read retained and freshly rebuilt viewports");
            for (int y = 0; y < height; ++y) {
                Require(std::equal(actual.addr32(0, y), actual.addr32(0, y) + width,
                                   reference.addr32(0, y)),
                        "reuse shaped paragraphs without shifting pixels or selection geometry");
            }
        }
    };
    model[1].text_.insert(0, "\n");
    Require(edited->SetRuns(model), "turn a cached CR break into a CRLF across source runs");
    model.insert(model.begin() + 250, RichTextRun{.text_ = "Inserted 👩‍💻\n", .font_size_ = 19});
    Require(edited->ReplaceRuns(250, 0, {model[250]}), "insert a styled run before the next paint");
    check();
    model.erase(model.begin() + 249, model.begin() + 253);
    Require(edited->ReplaceRuns(249, 4, {}), "remove text and inline images from a retained document");
    check();
}

/**
 * @brief Verify rich XML, inline image geometry and read-only native clipboard routing.
 */
void CheckRichText() {
    Theme theme;
    theme.SetResource("color/accent", "#1475BD");
    std::string error;
    const auto xml = BuildLayoutXml(
        R"xml(<RichText text-align="start">
          <Run text="粗体 &amp; " bold="true" font-size="23" color="@color/accent" />
          <Run text="italic" italic="true" underline="true" strikethrough="true" />
          <Break />
          <Run text="👩‍💻" />
        </RichText>)xml",
        {.theme_ = &theme},
        error);
    auto rich = std::dynamic_pointer_cast<RichText>(xml);
    Require(rich && rich->GetText() == u"粗体 & italic\n👩‍💻", "build styled XML runs in order");
    rich->SetSelection(rich->GetText().size() - 2, rich->GetText().size() - 1);
    Require(rich->GetSelectedText() == "👩‍💻", "select complete emoji graphemes");
    Require(
        !BuildLayoutXml("<RichText><Run text='x' bold='maybe'/></RichText>", {}, error) &&
            error.find("<Run>") != std::string::npos,
        "report the source element for invalid styles");
    Require(
        !BuildLayoutXml("<RichText><Image src=''/></RichText>", {}, error) &&
            error.find("<Image>") != std::string::npos,
        "reject an invalid local image source");

    auto bitmap = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(24, 24));
    bitmap->getCanvas()->clear(SK_ColorRED);
    const auto image = bitmap->makeImageSnapshot();
    Require(
        rich->SetAttribute("padding", "10") &&
            rich->SetRuns({
                {.text_ = "Start ", .bold_ = true},
                {.text_ = "[photo]", .image_ = image},
                {.text_ = " and wrap to another line after the photo.\nFinished."}}),
        "replace document with a raster placeholder and styled text");
    rich->SetSelection(6, 7);
    Require(rich->GetSelectedText() == "[photo]", "select an inline image as one document unit");
    Require(
        !rich->SetRuns({{.image_ = image, .image_size_ = SkSize::Make(-1, 10)}}) &&
            rich->GetSelectedText() == "[photo]",
        "invalid runs leave the original content and selection intact");

    auto root = std::make_shared<ElementGroup>();
    Require(root->AddChild(rich), "attach the rich text to a Yoga container");
    root->Layout(SkSize::Make(300, 240));
    const auto wide = rich->GetBounds().height();
    root->Layout(SkSize::Make(100, 240));
    Require(rich->GetBounds().height() > wide, "reflow mixed content when Yoga narrows its width");

    rich->SetSelection(0, 0);
    auto window = std::make_shared<TestWindow>();
    auto host = ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(300, 240));
    Require(host != nullptr, "attach the rich text clipboard test");
    surface->getCanvas()->clear(SK_ColorWHITE);
    host->Draw(*surface->getCanvas(), {300, 240, 1, 60});
    SkPixmap pixels;
    Require(surface->peekPixels(&pixels), "inspect mixed text and image rendering");
    int imagePixels = 0;
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 125; ++x) {
            imagePixels += pixels.getColor(x, y) == SK_ColorRED;
        }
    }
    Require(imagePixels >= 22 * 22, "draw a full-sized image in the shaped line");

    int changes = 0;
    rich->AddEventListener("selection-changed", EventPhase::TARGET, [&](ViewEvent&) { ++changes; });
    window->SendPointer({PointerEvent::Type::DOWN, 5, 5});
    window->SendPointer({PointerEvent::Type::MOVE, 210, 200});
    window->SendPointer({PointerEvent::Type::UP, 210, 200});
    Require(
        changes == 1 && host->OnTextInput(MakeTextCommand(TextCommand::COPY)) &&
            window->GetClipboard() == u"Start [photo] and wrap to another line after the photo.\nFinished.",
        "drag across mixed content and copy with image descriptions through the host");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)) &&
            rich->GetSelectedText().empty() &&
            host->OnTextInput(MakeTextCommand(TextCommand::SELECT_ALL)) &&
            !host->OnTextInput(MakeTextCommand(TextCommand::CUT)) &&
            !host->OnTextInput(MakeTextCommand(TextCommand::PASTE)) &&
            rich->GetText().find(u'\ufffc') != std::u16string_view::npos,
        "support native selection commands without exposing editable input");
    rich->SetSelection(6, 11);
    Require(rich->CopySelection() && window->GetClipboard() == u"[photo] and",
            "copy just the selected range and substitute an image's alternate text");
    rich->SetSelectable(false);
    rich->SetSelection(0, 5);
    window->SendPointer({PointerEvent::Type::DOWN, 5, 5});
    window->SendPointer({PointerEvent::Type::MOVE, 210, 200});
    window->SendPointer({PointerEvent::Type::UP, 210, 200});
    Require(!rich->IsSelectable() && rich->GetSelectedText().empty() && !rich->CopySelection() &&
                window->GetClipboard() == u"[photo] and",
            "disabling selection clears the range and prevents pointer and API copy");
    Require(rich->SetAttribute(RichStrings::kSelectable, "true") && rich->IsSelectable(),
            "re-enable range selection through the declarative property");
    Require(rich->SetRuns({{.text_ = "Docs", .link_ = "https://example.com"}}), "set a linked run");
    std::string clicked;
    rich->AddEventListener(RichStrings::kLinkActivated, EventPhase::TARGET, [&](ViewEvent& event) {
        clicked = std::get<std::string>(event.GetValue());
    });
    host->Draw(*surface->getCanvas(), {300, 240, 1, 60});
    window->SendPointer({PointerEvent::Type::MOVE, 14, 16});
    Require(window->GetCursor().shape_ == CursorKind::POINTER, "show a hand inside a linked glyph");
    window->SendPointer({PointerEvent::Type::DOWN, 14, 16});
    window->SendPointer({PointerEvent::Type::UP, 14, 16});
    Require(clicked == "https://example.com", "activate the link advertised by the cursor");
    clicked.clear();
    window->SendPointer({PointerEvent::Type::MOVE, 130, 16});
    Require(window->GetCursor().shape_ == CursorKind::TEXT, "keep an I-beam beyond the visible link");
    window->SendPointer({PointerEvent::Type::DOWN, 130, 16});
    window->SendPointer({PointerEvent::Type::UP, 130, 16});
    Require(clicked.empty(), "do not activate a link from adjacent whitespace");
}

/** @brief Exercise Unicode names, reversible navigation, filters and save confirmation. */
void CheckFilePicker() {
    namespace fs = std::filesystem;
    const auto temporary = Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(temporary), "create a private fixture directory");
    const auto base = fs::canonical(temporary.GetValue().Path());
    const auto folder = base / fs::path(u8"资料");
    const auto file = base / fs::path(u8"方案.TXT");
    fs::create_directory(folder);
    std::ofstream(file) << "unchanged";
    std::ofstream(base / "visible.txt") << "visible";
    std::ofstream(base / ".secret.txt") << "hidden";
    std::ofstream(base / "skip.jpg") << "filtered";

    const auto window = std::make_shared<TestWindow>();
    std::shared_ptr<ElementGroup> root;
    std::shared_ptr<ElementHost> host;
    std::vector<FilePickerWindow::Result> results;
    const auto places = std::make_shared<FilePickerPlaces>();
    const auto start = [&](FilePickerMode mode, fs::path name = {}, std::string locale = "en",
                           std::vector<std::string> extensions = {}, std::optional<bool> dark = {}) {
        host.reset();
        root = FilePickerWindow::CreateContent(
            {.mode_ = mode, .directory_ = base, .filename_ = std::move(name),
             .filters_ = {{"Text files", {"txt"}}, {"All files", {}}}, .places_ = places,
             .locale_ = std::move(locale), .extensions_ = std::move(extensions), .dark_ = dark},
            [&](auto result) { results.push_back(std::move(result)); });
        Require(static_cast<bool>(root), "construct the reusable file picker");
        host = ElementHost::Attach(window, root);
        Require(static_cast<bool>(host), "attach a headless file picker");
        root->Layout(SkSize::Make(900, 550));
        results.clear();
    };
    const auto key = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };
    const auto focus = [&](std::string_view id) {
        return root->FindViewById(id)->RequestFocus();
    };
    const auto activate = [&](std::string_view id) {
        return focus(id) && key(TextCommand::ACTIVATE);
    };
    const auto field = [&](std::string_view id) {
        return std::dynamic_pointer_cast<TextField>(root->FindViewById(id));
    };

    start(FilePickerMode::OPEN_FILE, file.filename());
    Require(activate("bookmark") && places->bookmarks_ == std::vector{base},
            "retain bookmarks in shared picker state");
    Require(focus("filename") &&
                host->OnTextInput({.type_ = TextInputEvent::Type::MARK, .text_ = u"候选"}) &&
                field("filename")->HasMarkedText() && key(TextCommand::ENTER) && results.empty() &&
                key(TextCommand::ESCAPE) && !field("filename")->HasMarkedText() && results.empty(),
            "composition keys never confirm a file or close its picker");
    Require(focus("filename") && key(TextCommand::ENTER) && results.size() == 1 &&
                results.front() == std::vector{file} && places->recent_ == std::vector{base},
            "return the exact native Unicode path and update recent folders");

    start(FilePickerMode::OPEN_FILES);
    const auto originalLocation = field("location")->GetText();
    Require(focus("entries") && key(TextCommand::HOME) && key(TextCommand::ENTER) &&
                results.empty() && field("location")->GetText() != originalLocation,
            "enter a Unicode directory with the keyboard");
    Require(activate("back") && focus("entries") && key(TextCommand::END) &&
                key(TextCommand::ACTIVATE) && key(TextCommand::UP) && key(TextCommand::ACTIVATE) &&
                activate("confirm") && results.size() == 1 && results[0] &&
                results[0]->size() == 2 &&
                std::ranges::find(*results[0], base / "visible.txt") != results[0]->end() &&
                std::ranges::find(*results[0], file) != results[0]->end(),
            "select two projected files while excluding hidden and nonmatching files");

    start(FilePickerMode::OPEN_FILES);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(900, 550));
    Require(static_cast<bool>(surface), "create a raster viewport for file picker pointer tests");
    host->Draw(*surface->getCanvas(), {900, 550, 1});
    const auto list = window->GetAccessibilityNode(*root->FindViewById("entries"));
    Require(list && !list->bounds_.isEmpty(), "locate the visible file list");
    const auto click = [&](std::size_t row, bool extend, bool toggle) {
        const auto& children = std::static_pointer_cast<ListView>(root->FindViewById("entries"))->GetChildren();
        const auto first = std::ranges::find_if(children, [](const auto& item) {
            return !std::dynamic_pointer_cast<ScrollBar>(item);
        });
        Require(first != children.end(), "realize the first compact picker row");
        const auto x = list->bounds_.left() + 74;
        const auto y = list->bounds_.top() + (static_cast<float>(row) + .5f) * (*first)->GetBounds().height();
        window->SendPointer({.type_ = PointerEvent::Type::DOWN, .x_ = x, .y_ = y,
                             .extend_selection_ = extend, .toggle_selection_ = toggle});
        window->SendPointer({PointerEvent::Type::UP, x, y});
    };
    click(1, false, false);
    click(2, true, false);
    click(1, false, true);
    Require(activate("sort-size") && activate("confirm") && results.size() == 1 &&
                results.front() == std::vector{file},
            "keep the Shift and toggle selection across a reorder");

    start(FilePickerMode::OPEN_DIRECTORY);
    Require(activate("new-folder") && field("folder-name")->SetText("Imported") &&
                focus("folder-name") && key(TextCommand::ENTER) &&
                fs::is_directory(base / "Imported") && activate("confirm") &&
                results.size() == 1 && results.front() == std::vector{base / "Imported"},
            "create and confirm a directory");

    start(FilePickerMode::SAVE_FILE, "design");
    Require(activate("confirm") && results.size() == 1 &&
                results.front() == std::vector{base / "design.txt"} &&
                !fs::exists(base / "design.txt"),
            "append a single allowed extension and leave the save to the caller");

    start(FilePickerMode::SAVE_FILE, file.filename());
    Require(activate("confirm") && results.empty() && activate("confirm") &&
                results.size() == 1 && results.front() == std::vector{file} &&
                fs::file_size(file) == std::string_view("unchanged").size(),
            "require a second action to confirm an existing save target");

#if defined(_WIN32)
    for (const auto* name : {"CON.txt", "LPT1.txt", "report:stream.txt", "trailing.txt."}) {
        start(FilePickerMode::SAVE_FILE, name);
        Require(activate("confirm") && results.empty(),
                "reject Windows device names, streams and invalid leaf names");
    }
#endif

    start(FilePickerMode::OPEN_FILE);
    const auto previousLocation = field("location")->GetText();
    Require(activate("edit-path") && field("location")->SetText("does-not-exist") && focus("location") &&
                key(TextCommand::ENTER) && !root->FindViewById("back")->IsEnabled() &&
                field("location")->SetText(previousLocation) && key(TextCommand::ENTER) &&
                !root->FindViewById("back")->IsEnabled(),
            "preserve the current directory and history when navigation fails");
    Require(focus("edit-path") && key(TextCommand::ESCAPE) && results.size() == 1 &&
                !results.front(),
            "return cancellation from the same keyboard route as native windows");

    start(FilePickerMode::OPEN_FILE, "skip.jpg", "zh-CN", {"*.TXT"});
    const auto label = [&](std::string_view id) {
        return std::dynamic_pointer_cast<Label>(root->FindViewById(id))->GetText();
    };
    const auto filter = std::dynamic_pointer_cast<ComboBox>(root->FindViewById("filter"));
    Require(label("confirm") == "打开" && label("cancel") == "取消" &&
                filter->SetSelectedIndex(1) &&
                field("filename")->SetText("skip.jpg") && focus("filename") &&
                key(TextCommand::ENTER) && results.empty() &&
                label("status") == "文件名与所选文件类型不符",
            "localize actions and errors and apply the allowlist even with the All files filter");
    Require(activate("close") && results.size() == 1 && !results.front(),
            "the custom title bar close delivers cancellation");

    for (int index = 0; index < 30; ++index) {
        std::ofstream(base / ("archive-" + std::to_string(index) + ".txt")) << "fixture";
    }
    start(FilePickerMode::OPEN_FILE);
    const auto entries = std::dynamic_pointer_cast<ListView>(root->FindViewById("entries"));
    const auto rowWidth = [&] {
        for (const auto& row : entries->GetChildren()) {
            if (!std::dynamic_pointer_cast<ScrollBar>(row)) {
                return row->GetBounds().width();
            }
        }
        return 0.f;
    };
    host->Draw(*surface->getCanvas(), {790, 416, 1});
    const float scrollingWidth = rowWidth();
    Require(focus("query") &&
                host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"visible"}),
            "filter the compact picker using keyboard input");
    host->Draw(*surface->getCanvas(), {790, 416, 1});
    Require(scrollingWidth > 0 && rowWidth() == scrollingWidth,
            "keep details columns aligned when filtering changes scrollbar visibility");
    const auto pane = root->FindViewById("preview-pane");
    Require(pane->IsVisible() && key(TextCommand::DOWN) &&
                field("filename")->GetText() == "visible.txt" && label("preview-name") == "visible.txt",
            "move from search to the first result and show its details");
    Require(activate("toggle-preview") && !pane->IsVisible(),
            "collapse the inspector without changing selection");
    host->Draw(*surface->getCanvas(), {790, 416, 1});
    Require(rowWidth() > scrollingWidth && field("filename")->GetText() == "visible.txt",
            "give the entire inspector width back to the list");
    Require(activate("toggle-preview") && label("preview-name") == "visible.txt" &&
                activate("clear-query") && field("query")->GetText().empty(),
            "restore the inspector and clear the search by button");
    Require(focus("query") &&
                host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"no-such-entry"}) &&
                !pane->IsVisible() && root->FindViewById("empty-state")->IsVisible() &&
                key(TextCommand::ESCAPE) && field("query")->GetText().empty() &&
                pane->IsVisible() && results.empty(),
            "use one empty state and let Escape cancel a search before dismissing the picker");
    start(FilePickerMode::OPEN_FILE, file.filename());
    host->Draw(*surface->getCanvas(), {790, 416, 1});
    const auto preselected = std::dynamic_pointer_cast<ListView>(root->FindViewById("entries"));
    Require(preselected->GetScrollOffset() > 0 && label("preview-name") == "方案.TXT",
            "bring an initial selection near the end of a long directory into view");
    Require(activate("sort-name") && field("filename")->GetText() == "方案.TXT" &&
                preselected->GetScrollOffset() < 100,
            "follow the same selected entry after reversing sort order");
    Require(focus("entries") && key(TextCommand::END) && focus("query") &&
                host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"visible"}),
            "filter a scrolled directory without binding stale indices");
    host->Draw(*surface->getCanvas(), {790, 416, 1});
    Require(preselected->GetRealizedCount() == 1 && preselected->GetScrollOffset() == 0,
            "start a narrower search at its first result");

    places->bookmarks_ = {base, folder};
    start(FilePickerMode::OPEN_FILE, file.filename(), "en", {}, true);
    const auto bookmarks = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("bookmarks"));
    Require(bookmarks && bookmarks->GetChildren().size() == 2, "display nested pinned folders");
    const auto parent = bookmarks->GetChildren()[0];
    const auto child = bookmarks->GetChildren()[1];
    SkPixmap pixels;
    const auto paint = [&] {
        host->Draw(*surface->getCanvas(), {900, 550, 1});
        Require(surface->peekPixels(&pixels), "inspect file picker colors");
    };
    const auto fill = [&](const std::shared_ptr<Element>& button, int offset = 0) {
        const auto node = window->GetAccessibilityNode(*button);
        Require(node && !node->bounds_.isEmpty(), "locate the rendered shortcut or action");
        return pixels.getColor(static_cast<int>(node->bounds_.right() - 7),
                               static_cast<int>(node->bounds_.centerY()) + offset);
    };
    paint();
    const auto primary = root->FindViewById("confirm");
    Require(SkColorGetB(fill(primary)) > 200 && SkColorGetR(fill(primary)) < 80 &&
                fill(parent) == 0xFF252525 && fill(child) == 0xFF0A0A0A,
            "place a blue primary action on a neutral gray sidebar and selection");
    for (const auto& action : {primary, root->FindViewById("cancel"), root->FindViewById("new-folder")}) {
        Require(SkColorGetR(fill(action, -9)) > SkColorGetR(fill(action, 9)),
                "light the top of every raised action from the same direction");
    }
    Require(child->RequestFocus() && key(TextCommand::ACTIVATE), "open a nested pinned folder");
    paint();
    Require(fill(parent) == 0xFF0A0A0A && fill(child) == 0xFF252525 && activate("back"),
            "reuse shortcut buttons and highlight just the closest containing folder");
    paint();
    Require(fill(parent) == 0xFF252525 && fill(child) == 0xFF0A0A0A,
            "restore the parent highlight after going back");

    start(FilePickerMode::OPEN_FILE, file.filename(), "zh-CN", {}, false);
    paint();
    const auto lightPins = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("bookmarks"));
    const auto blue = fill(root->FindViewById("confirm"));
    Require(lightPins && lightPins->GetChildren().size() == 2 &&
                fill(lightPins->GetChildren()[0]) == 0xFFE0E9FC &&
                fill(lightPins->GetChildren()[1]) == 0xFFF2F4F8 &&
                SkColorGetB(blue) > 200 && SkColorGetG(blue) < 130 && SkColorGetR(blue) < 80,
            "pair a blue primary action with the silver rail and pale blue selection");

    const auto redPixel = Common::DecodeBase64(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC", 128);
    Require(static_cast<bool>(redPixel), "decode the red preview fixture");
    const auto& bytes = redPixel.GetValue();
    std::ofstream(base / "probe-a.png", std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const auto longName = "probe-z-" + std::string(110, 'w') + ".png";
    std::ofstream(base / longName) << "broken image";
    start(FilePickerMode::OPEN_FILE);
    Require(std::dynamic_pointer_cast<ComboBox>(root->FindViewById("filter"))->SetSelectedIndex(1) &&
                focus("query") &&
                host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"probe-"}),
            "find both the valid and malformed thumbnail fixtures");
    paint();
    const auto rows = window->GetAccessibilityNode(*root->FindViewById("entries"));
    Require(rows && !rows->bounds_.isEmpty(), "locate filtered file artwork");
    const auto tile = [&](int index) {
        return pixels.getColor(static_cast<int>(rows->bounds_.left()) + 20,
                               static_cast<int>(rows->bounds_.top()) + 16 + 32 * index);
    };
    Require(tile(0) == SK_ColorRED && tile(1) != SK_ColorRED && activate("sort-name"),
            "paint a photo in its row and keep a vector icon on decode failure");
    paint();
    Require(tile(0) != SK_ColorRED && tile(1) == SK_ColorRED && focus("query") &&
                key(TextCommand::DOWN) && field("filename")->GetText() == longName &&
                key(TextCommand::ESCAPE) && field("query")->GetText().empty() && results.empty(),
            "move artwork with files when sorting and clear search from a result without closing");
    Require(focus("entries") && key(TextCommand::HOME) && key(TextCommand::RIGHT) &&
                field("location")->GetText() != originalLocation,
            "use the right arrow to enter the focused folder");
    paint();
    Require(root->FindViewById("empty-state")->IsVisible() && key(TextCommand::LEFT) &&
                field("location")->GetText() == originalLocation,
            "retain focus in an empty folder and return to its parent with the left arrow");

    for (const auto backend : {BackendKind::APPKIT, BackendKind::WINDOWS,
                               BackendKind::X11, BackendKind::WAYLAND}) {
        auto frame = FilePickerOptions{}.window_;
        frame.modal_ = true;
        const bool mac = backend == BackendKind::APPKIT;
        Require(frame.custom_title_bar_ && frame.ResolveTitleBar(backend) &&
                    frame.extend_content_into_titlebar_ == mac && frame.borderless_ != mac,
                "resolve a single integrated picker header on every desktop backend");
    }
}

/** @brief Verify rendering, decoration and modal cancellation for both native pickers. */
void CheckNativeFilePicker(BackendKind backend) {
    using namespace std::chrono_literals;
    auto app = Application::Create(backend);
    Require(static_cast<bool>(app), "connect to the specified desktop backend");
    backend = app->GetBackend();
    auto owner = app->OpenWindow(
        {.title_ = "File picker owner", .width_ = 300, .height_ = 130, .render_mode_ = RenderMode::CPU});
    Require(static_cast<bool>(owner), "open the native owner");
    const auto waitForFrame = [&](const std::shared_ptr<Window>& window, RenderMode renderer) {
        std::optional<FrameSubmission> submitted;
        window->SetVSyncEnabled(false);
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) { submitted = frame; });
        window->RequestFrame();
        const auto deadline = Window::Clock::now() + 3s;
        while (!submitted && Window::Clock::now() < deadline && app->Pump(16ms)) {
        }
        window->SetFrameSubmissionCallback({});
        Require(submitted.has_value(), "submit a native picker frame");
        Require(renderer == RenderMode::GPU || submitted->render_mode_ == RenderMode::CPU,
                "honor an explicit CPU picker renderer");
        Require(submitted->gpu_readback_ == Window::Clock::duration::zero(),
                "present picker frames without GPU readback");
        if (renderer == RenderMode::GPU) {
            std::cout << "Picker GPU request used "
                      << (submitted->render_mode_ == RenderMode::GPU ? "GPU" : "CPU fallback")
                      << '\n';
        }
        const auto metrics = submitted->metrics_;
        Require(metrics.pixel_width_ > 0 && metrics.pixel_height_ > 0 &&
                    std::abs(metrics.GetLogicalWidth() * metrics.scale_ - metrics.pixel_width_) <= 1 &&
                    std::abs(metrics.GetLogicalHeight() * metrics.scale_ - metrics.pixel_height_) <= 1,
                "match logical picker bounds to the physical drawable");
    };
    const auto hasControl = [](const Window& window, std::string_view id) {
        return std::ranges::any_of(window.GetAccessibleElements(), [id](const auto& element) {
            return element->GetId() == id;
        });
    };
    const auto temporary = Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(temporary), "create a directory for the native scan");
    const auto base = std::filesystem::canonical(temporary.GetValue().Path());
    std::ofstream(base / "visible.txt") << "native";
    FilePickerOptions options;
    options.window_.owner_ = owner;
    options.window_.render_mode_ = RenderMode::CPU;
    options.dark_ = false;
    options.directory_ = base;
    auto count = 0;
    const auto open = [&] {
        return FilePickerWindow::Open(*app, options, [&](auto result) {
            Require(!result && !owner->IsInputBlocked(),
                    "notify cancellation after unblocking the owner");
            ++count;
        });
    };
    auto dialog = open();
    Require(dialog && dialog->IsModal() && owner->IsInputBlocked() && !owner->RequestClose(),
            "block the owner while the file picker is open");
    const auto published = [&] {
        for (const auto& view : dialog->GetAccessibleElements()) {
            if (view->GetId() == "reload" && view->IsEnabled()) {
                return true;
            }
        }
        return false;
    };
    const auto deadline = Window::Clock::now() + 3s;
    while (!published() && Window::Clock::now() < deadline && app->Pump(16ms)) {
    }
    Require(published(), "publish the directory on the common native UI loop");
    waitForFrame(dialog, RenderMode::CPU);
    if (backend == BackendKind::APPKIT || backend == BackendKind::WINDOWS) {
        Require(!dialog->GetAppearance().dark_ || dialog->GetAppearance().increased_contrast_,
                "keep light picker corners and the native window on the same palette");
    }
    Require(hasControl(*dialog, "close") == dialog->GetAppearance().client_title_bar_required_,
            "show the file picker close control only when the client owns the title bar");
#if defined(__APPLE__)
    if (__builtin_available(macOS 11.0, *)) {
        const auto appearance = dialog->GetAppearance();
        Require(appearance.window_background_.has_value() && appearance.content_background_.has_value(),
                "resolve the file picker's window and content colors from AppKit");
    }
#endif
    Require(dialog->RequestClose() && app->Pump(0ms) && count == 1,
            "cancel the first picker through the native close request");
    dialog = FilePickerWindow::OpenFiles(*app, owner, {"txt"}, [&](auto result) {
        Require(!result && !owner->IsInputBlocked(), "notify convenience API cancellation once");
        ++count;
    }, base);
    Require(dialog && dialog->RequestClose() && app->Pump(0ms) && count == 2,
            "cancel a second picker while a directory read is pending");
    options.window_.render_mode_ = RenderMode::GPU;
    options.window_.width_ = options.window_.min_width_;
    options.window_.height_ = options.window_.min_height_;
    options.filename_ = "visible.txt";
    options.dark_ = true;
    dialog = open();
    Require(static_cast<bool>(dialog), "open the compact picker with GPU rendering requested");
    const auto ready = Window::Clock::now() + 3s;
    while (!published() && Window::Clock::now() < ready && app->Pump(16ms)) {}
    Require(published() && hasControl(*dialog, "toggle-preview"),
            "expose the preview action in a compact native picker");
    waitForFrame(dialog, RenderMode::GPU);
    if (backend == BackendKind::APPKIT || backend == BackendKind::WINDOWS) {
        Require(dialog->GetAppearance().dark_ || dialog->GetAppearance().increased_contrast_,
                "keep dark picker corners and the native window on the same palette");
    }
    if (backend == BackendKind::APPKIT) {
        const auto controls = dialog->GetTitleBarButtonsBounds();
        Require(!controls.isEmpty() && std::abs(controls.centerY() - 26.f) < 2 &&
                    hasControl(*dialog, "caption") && !hasControl(*dialog, "close"),
                "align AppKit controls with the picker toolbar and avoid a duplicate close button");
    }
    Require(dialog->RequestClose() && app->Pump(0ms) && count == 3,
            "close the compact picker once");
    for (const auto [renderer, customTitle, dark] : {
        std::tuple{RenderMode::CPU, false, false}, std::tuple{RenderMode::GPU, false, true},
        std::tuple{RenderMode::CPU, true, true}, std::tuple{RenderMode::GPU, true, false}}) {
        WindowOptions pickerOptions{.borderless_ = customTitle, .owner_ = owner,
                                    .render_mode_ = renderer, .frame_dark_ = dark};
        const auto done = [&](std::optional<SkColor> color) {
            Require(!color && !owner->IsInputBlocked(),
                    "notify color picker cancellation after restoring owner input");
            ++count;
        };
        dialog = customTitle ? ColorPickerWindow::Open(*app, pickerOptions, 0x80026B9E, done)
                             : ColorPickerWindow::Open(*app, pickerOptions, done);
        Require(dialog && dialog->IsModal() && owner->IsInputBlocked() && !owner->RequestClose(),
                "block the owner while the color picker is open");
        waitForFrame(dialog, renderer);
        Require(!dialog->HasCaptionButtons() && !hasControl(*dialog, "picker-close") &&
                    !dialog->AllowsFrameAction(WindowFrameAction::MINIMIZE) &&
                    !dialog->AllowsFrameAction(WindowFrameAction::MAXIMIZE),
                "modal pickers use their action row without duplicate title controls");
        Require(hasControl(*dialog, "apply") && hasControl(*dialog, "cancel"),
                "retain the bottom actions at the native scale");
        const auto nodes = dialog->GetAccessibleElements();
        const auto entry = std::ranges::find_if(nodes, [](const auto& view) {
            return view->GetId() == "apply";
        });
        const auto host = (*entry)->GetElementHost();
        const auto tree = host ? std::dynamic_pointer_cast<ElementGroup>(host->GetRoot()) : nullptr;
        Require(tree && tree->FindViewById("picker-titlebar")->IsVisible(),
                "paint the color picker caption inside the client on every backend");
        const auto hex = std::static_pointer_cast<TextField>(tree->FindViewById("hex"));
        Require(hex && hex->GetText() == (customTitle ? "#026B9E80" : "#2865E6"),
                "open the native picker with a supplied RGBA or the default color");
        const auto strip = tree->FindViewById("picker-titlebar")->GetBounds();
        const auto plane = tree->FindViewById("plane")->GetBounds();
        Require(strip.top() == 0 && strip.height() >= 30 && strip.width() == tree->GetBounds().width() &&
                    std::abs(strip.bottom() - plane.top()) < 1 &&
                    dialog->GetTitleBarButtonsBounds().isEmpty(),
                "reserve exactly one full-width drag strip without a native button overlay");
        // Inspect the client paint in isolation. Native frames must not read back a GPU texture.
        auto proof = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(263, 440));
        tree->Paint(*proof->getCanvas());
        SkPixmap pixels;
        const bool useDark = dialog->GetAppearance().increased_contrast_
                              ? dialog->GetAppearance().dark_ : dark;
        const auto surface = useDark ? 0xff121212u : SK_ColorWHITE;
        Require(proof->peekPixels(&pixels) && pixels.getColor(16, 2) == surface &&
                    pixels.getColor(244, 20) == surface && pixels.getColor(5, 90) == surface,
                "match the picker title, edge and body surface colors");
        const auto previous = count;
        if (customTitle) {
            const auto elements = dialog->GetAccessibleElements();
            const auto cancel = std::ranges::find_if(elements, [](const auto& view) {
                return view->GetId() == "cancel";
            });
            Require(cancel != elements.end() &&
                        dialog->PerformAccessibilityAction(**cancel, AccessibilityAction::PRESS),
                    "activate the visible cancel action on a custom picker");
        } else {
            Require(dialog->RequestClose(), "accept the system close request");
        }
        Require(app->Pump(0ms) && count == previous + 1 && !owner->IsInputBlocked(),
                "cancel the color picker once and unblock its owner");
    }
    owner->Close();
#if defined(__APPLE__)
    Require(CheckAppKitTitlebarExtension(*app), "keep AppKit's controls around a custom title area");
#endif
}

/**
 * @brief Exercise precise RGBA entry, pointer capture, live preview and final color actions.
 */
void CheckColorPicker() {
    {
        const auto fresh = ColorPickerWindow::CreateContent();
        const auto clear = ColorPickerWindow::CreateContent(SK_ColorTRANSPARENT);
        const auto hex = [](const auto& root) {
            return std::static_pointer_cast<TextField>(root->FindViewById("hex"))->GetText();
        };
        Require(fresh && clear && hex(fresh) == "#2865E6" && hex(clear) == "#00000000",
                "distinguish omitted and explicitly transparent picker colors");
        std::optional<SkColor> applied;
        std::vector<SkColor> changes;
        const auto picker = ColorPickerWindow::CreateContent(
            [&](auto result) { applied = result; }, [&](SkColor color) { changes.push_back(color); });
        const auto host = ElementHost::Attach(std::make_shared<TestWindow>(), picker);
        const auto size = ColorPickerWindow::GetContentSize();
        picker->Layout(SkSize::Make(size.width(), size.height()));
        const auto click = [&](const char* name) {
            return picker->FindViewById(name)->RequestFocus() &&
                   host->OnTextInput(MakeTextCommand(TextCommand::ENTER));
        };
        Require(host && changes.empty() && picker->FindViewById("hex")->RequestFocus() &&
                    host->OnTextInput(MakeTextCommand(TextCommand::SELECT_ALL)) &&
                    host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"#11223344"}) &&
                    changes == std::vector<SkColor>{0x44112233} && click("reset") &&
                    changes.back() == ColorPickerWindow::default_color_ && click("apply") &&
                    applied == ColorPickerWindow::default_color_,
                "reset and apply the default without previewing the initial value");
    }
    std::vector<SkColor>                preview;
    std::vector<std::optional<SkColor>> completed;
    const auto                          root = ColorPickerWindow::CreateContent(
        0x80204060,
        [&](auto color) { completed.push_back(color); },
        [&](auto color) { preview.push_back(color); });
    Require(root != nullptr, "build the native color picker");
    const auto size   = ColorPickerWindow::GetContentSize();
    Require(size.width() == 263, "use the compact color picker width");
    Require(!root->FindViewById("picker-titlebar")->IsVisible(),
            "embedded pickers leave the heading to their parent");
    const auto window = std::make_shared<TestWindow>();
    const auto host   = ElementHost::Attach(window, root);
    root->Layout(SkSize::Make(size.width(), size.height()));
    const auto entry = std::dynamic_pointer_cast<TextField>(root->FindViewById("hex"));
    const auto apply = root->FindViewById("apply");
    Require(
        host && entry && apply && entry->RequestFocus() && entry->GetText() == "#20406080",
        "focus CSS RGBA entry and retain the original alpha");
    const auto enterHex = [&](std::u16string text) {
        return host->OnTextInput(MakeTextCommand(TextCommand::SELECT_ALL)) &&
               host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = std::move(text)});
    };
    Require(
        enterHex(u"#bad-hex") && !apply->IsEnabled() &&
            host->OnTextInput(MakeTextCommand(TextCommand::ENTER)) && completed.empty() &&
            preview.empty(),
        "reject an invalid value without committing the previous selection");
    Require(
        enterHex(u"#C0204080") && apply->IsEnabled() &&
            preview == std::vector<SkColor>{0x80C02040} && completed.empty(),
        "preview a valid exact color independently of completion");
    Require(
        enterHex(u"112233") && preview.back() == 0x80112233,
        "six-digit entry preserves the separately selected opacity");

    const auto channels = root->FindViewById("channels")->GetBounds();
    const auto row      = root->FindViewById("opacity-row")->GetBounds();
    const auto opacity  = root->FindViewById("opacity")->GetBounds().makeOffset(
        channels.left() + row.left(), channels.top() + row.top());
    const auto previewsBeforeGrab = preview.size();
    window->SendPointer({PointerEvent::Type::DOWN, opacity.centerX() + 3, opacity.centerY()});
    Require(preview.size() == previewsBeforeGrab, "grab the opacity thumb without jumping");
    window->SendPointer({PointerEvent::Type::MOVE, opacity.right() + 10, opacity.centerY()});
    window->SendPointer({PointerEvent::Type::UP, opacity.right() + 10, opacity.centerY()});
    Require(
        entry->GetText() == "#112233" && preview.back() == 0xFF112233 && completed.empty(),
        "drag the captured opacity thumb beyond the track and clamp it");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::LEFT)) && SkColorGetA(preview.back()) == 252,
        "adjust opacity with the focused track's arrow keys");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::ENTER)) && completed.size() == 1 &&
            completed.back() == 0xFC112233 &&
            ColorPickerWindow::FormatHex(*completed.back()) == "#FC112233",
        "confirm ARGB compatible with framework foreground and highlight attributes");
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::ESCAPE)) && completed.size() == 2 &&
            !completed.back(),
        "cancel using the native keyboard route");

    const auto presets = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("presets"));
    const auto last    = presets->GetChildren().back()->GetBounds();
    Require(
        SkRect::MakeWH(presets->GetBounds().width(), presets->GetBounds().height()).contains(last),
        "fit the last preset within the painted row");
    const auto lastInWindow =
        last.makeOffset(presets->GetBounds().left(), presets->GetBounds().top());
    window->SendPointer({PointerEvent::Type::DOWN, lastInWindow.centerX(), lastInWindow.centerY()});
    window->SendPointer({PointerEvent::Type::UP, lastInWindow.centerX(), lastInWindow.centerY()});
    Require(
        entry->GetText() == "#A05C9F" && preview.back() == 0xFFA05C9F,
        "choose a preset through the standard button route");
}

/** Exercise the precision editors, error recovery, clipboard, and accessible slider paths. */
void CheckColorPickerEditing() {
    std::vector<SkColor> preview;
    auto root = ColorPickerWindow::CreateContent(
        0x80204060, {}, [&](SkColor color) { preview.push_back(color); });
    const auto size = ColorPickerWindow::GetContentSize();
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(size.width(), size.height()));
    auto window = std::make_shared<TestWindow>();
    auto host = ElementHost::Attach(window, root);
    Require(root && surface && host, "host a compact picker with precision fields");
    const auto draw = [&] {
        host->Draw(*surface->getCanvas(), {size.width(), size.height(), 1});
    };
    const auto field = [&](std::string_view id) {
        return std::dynamic_pointer_cast<TextField>(root->FindViewById(id));
    };
    const auto replace = [&](std::string_view id, std::u16string_view text) {
        return window->PerformAccessibilityAction(*field(id), AccessibilityAction::SET_TEXT, text);
    };
    const auto press = [&](std::string_view id) {
        return window->PerformAccessibilityAction(*root->FindViewById(id), AccessibilityAction::PRESS);
    };
    const auto key = [&](TextCommand command) { return host->OnTextInput(MakeTextCommand(command)); };
    draw();
    const auto plane = root->FindViewById("plane")->GetBounds();
    const auto apply = root->FindViewById("apply");
    const auto copy = root->FindViewById("copy");
    const auto reset = root->FindViewById("reset");
    Require(field("red")->GetText() == "32" && field("green")->GetText() == "64" &&
                field("blue")->GetText() == "96" && field("alpha")->GetText() == "128" &&
                !reset->IsEnabled() && preview.empty(), "synchronize initial RGBA without a preview");
    Require(press("copy") && window->GetClipboard() == u"#20406080" && preview.empty(),
            "copy CSS alpha last, independent of the ARGB attribute representation");
    Require(replace("red", u"256") && !copy->IsEnabled() && !apply->IsEnabled() &&
                reset->IsEnabled() && root->FindViewById("hex-hint")->IsVisible() &&
                !press("copy") && preview.empty(),
            "show an invalid byte without copying or applying a stale color");
    draw();
    Require(plane == root->FindViewById("plane")->GetBounds(),
            "an error never pushes the color plane or controls");
    Require(replace("green", u"12") && !apply->IsEnabled() && preview.empty() &&
                replace("red", u"255") && preview == std::vector<SkColor>{0x80FF0C60} &&
                field("hex")->GetText() == "#FF0C6080" && apply->IsEnabled(),
            "validate all drafts and publish one color after correction");
    Require(key(TextCommand::UP) && preview.size() == 1 && key(TextCommand::DOWN) &&
                preview.back() == 0x80FE0C60 && field("red")->GetText() == "254",
            "nudge a channel by one byte without duplicate previews at endpoints");
    Require(key(TextCommand::TAB) && host->GetFocusedElement() == field("green") &&
                field("green")->GetSelectionAnchor() == 0 &&
                field("green")->GetSelectionCaret() == 2,
            "tab selects the next channel for replacement");
    Require(replace("alpha", u"0") && field("hex")->GetText() == "#FE0C6000" &&
                replace("hex", u"  #112233  ") && preview.back() == 0x00112233 &&
                field("blue")->GetText() == "51", "preserve zero opacity and trim pasted hex");
    Require(replace("hex", u"#12G") && !apply->IsEnabled() && press("reset") &&
                preview.back() == 0x80204060 && !reset->IsEnabled() && apply->IsEnabled() &&
                field("hex")->GetText() == "#20406080" && field("alpha")->GetText() == "128",
            "restore the exact opening color even during a bad draft");
    window->SetClipboardWritable(false);
    Require(press("copy") && root->FindViewById("hex-hint")->IsVisible() && apply->IsEnabled(),
            "a rejected clipboard write never pretends to succeed or blocks Apply");

    draw();
    const auto bounds = window->GetAccessibilityNode(*field("red"));
    Require(bounds.has_value(), "locate the red input");
    const auto point = SkPoint::Make(bounds->bounds_.centerX(), bounds->bounds_.centerY());
    window->SendPointer({PointerEvent::Type::DOWN, point.x(), point.y()});
    window->SendPointer({PointerEvent::Type::UP, point.x(), point.y()});
    Require(host->GetFocusedElement() == field("red") &&
                field("red")->GetSelectionAnchor() == 0 && field("red")->GetSelectionCaret() == 2,
            "first click selects the entire byte");
    const auto slider = [&](std::string_view id) {
        return std::static_pointer_cast<ElementGroup>(root->FindViewById(id))->GetChildren().front();
    };
    const auto hue = slider("hue");
    const auto opacity = slider("opacity");
    const auto angle = std::static_pointer_cast<Label>(root->FindViewById("hue-value"));
    const auto percent = std::static_pointer_cast<Label>(root->FindViewById("opacity-value"));
    const auto hueNode = window->GetAccessibilityNode(*hue);
    Require(hueNode && hueNode->role_ == AccessibilityRole::SLIDER && !hueNode->name_.empty() &&
                window->SetAccessibilityRangeValue(*hue, 1) && angle->GetText() == "360°" &&
                replace("alpha", u"255") && angle->GetText() == "360°" &&
                hue->RequestFocus() && key(TextCommand::LEFT) && angle->GetText() == "359°",
            "expose a one-degree hue slider and retain the red endpoint across alpha edits");
    Require(window->SetAccessibilityRangeValue(*opacity, 0) && opacity->RequestFocus(),
            "adjust opacity through the same native range API");
    for (int i = 0; i < 50; ++i) Require(key(TextCommand::RIGHT), "step opacity");
    Require(percent->GetText() == "50%" && SkColorGetA(preview.back()) == 128,
            "fifty single-percent steps land at half alpha without accumulated rounding");
    Require(replace("hex", u"#000000FF") && reset->IsEnabled() && press("reset") &&
                field("hex")->GetText() == "#20406080", "restore from an achromatic edit");
}

/**
 * @brief Verify the picker localizes its captions and mirrors its action row in RTL.
 */
void CheckLocalizedColorPicker() {
    std::string error;
    const auto  strings = StringCatalog::Parse(
        R"(
        <Strings fallback="en">
          <Locale id="en" direction="ltr">
            <String id="ui.color_picker.cancel" value="Cancel"/>
          </Locale>
          <Locale id="ar" direction="rtl">
            <String id="ui.color_picker.apply" value="تطبيق"/>
            <String id="ui.color_picker.opacity_value" value="{value}٪"/>
          </Locale>
        </Strings>)",
        error);
    Require(strings.has_value(), "build translated color picker test resources");
    auto& localization = LocalizationManager::GetInstance();
    localization.Configure(*strings, "ar-EG");
    SkColor    changed = 0;
    const auto root    = ColorPickerWindow::CreateContent(
        0x80204060, {}, [&](SkColor value) { changed = value; }, {.dark_ = true});
    Require(root != nullptr, "build the RTL color picker");
    const auto size = ColorPickerWindow::GetContentSize();
    root->Layout(SkSize::Make(size.width(), size.height()));
    const auto apply   = std::dynamic_pointer_cast<Label>(root->FindViewById("apply"));
    const auto cancel  = std::dynamic_pointer_cast<Label>(root->FindViewById("cancel"));
    const auto opacity = std::dynamic_pointer_cast<Label>(root->FindViewById("opacity-value"));
    const auto entry   = std::dynamic_pointer_cast<TextField>(root->FindViewById("hex"));
    Require(
        apply && cancel && opacity && entry && apply->GetText() == "تطبيق" &&
            cancel->GetText() == "Cancel" && opacity->GetText() == "50٪" &&
            entry->GetText() == "#20406080" &&
            apply->GetBounds().left() < cancel->GetBounds().left(),
        "localize opacity and actions with English fallback and preserve hex digit order");

    const auto window = std::make_shared<TestWindow>();
    const auto host   = ElementHost::Attach(window, root);
    Require(host != nullptr, "attach the RTL picker for slider input");
    const auto channels = root->FindViewById("channels")->GetBounds();
    const auto row      = root->FindViewById("opacity-row")->GetBounds();
    const auto strip    = root->FindViewById("opacity")->GetBounds().makeOffset(
        channels.left() + row.left(), channels.top() + row.top());
    window->SendPointer({PointerEvent::Type::DOWN, strip.right() - 2, strip.centerY()});
    window->SendPointer({PointerEvent::Type::UP, strip.right() - 2, strip.centerY()});
    Require(
        changed == 0x00204060 && host->OnTextInput(MakeTextCommand(TextCommand::LEFT)) &&
            SkColorGetA(changed) == 3,
        "start opacity at the RTL leading edge and follow the physical arrow direction");
    localization.Configure({}, {});
}

/**
 * @brief Verify formatting, attachment interchange and native editing without a browser.
 */
void CheckRichEditor() {
    using Common::Value;
    const auto root   = std::make_shared<ElementGroup>();
    const auto editor = std::make_shared<RichEditor>();
    const auto window = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::SUMMARY);
    const std::string_view original =
        R"({"ops":[{"insert":"A😎","attributes":{"bold":true}},{"insert":"B\n"}]})";
    Require(editor->SetDelta(original) && root->AddChild(editor), "install mixed native rich text");
    const auto host    = ElementHost::Attach(window, root);
    auto       surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(420, 160));
    host->Draw(*surface->getCanvas(), {420, 160, 1, 60});
    Require(editor->RequestFocus(), "focus the native rich editor");
    const auto initial = editor->GetDelta();
    editor->SetSelection(1, 3);
    Require(editor->Format(RichFormat::ITALIC, Value(true)) &&
                editor->GetDelta().find("italic") != std::string::npos,
            "format a complete emoji and retain its existing style");
    const auto formatted = editor->GetDelta();
    Require(host->OnKeyInput({.symbol_ = 'u', .pressed_ = true, .super_ = true}) &&
                editor->GetDelta().find(RichStrings::kUnderline) != std::string::npos &&
                host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                editor->GetDelta() == formatted,
            "route a formatting shortcut through the focused editor");
    Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) && editor->GetDelta() == initial &&
                host->OnTextInput(MakeTextCommand(TextCommand::REDO)) && editor->GetDelta() == formatted,
            "undo and redo formatting without changing committed text");
    editor->SetSelection(3, 3);
    const auto image = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    Require(editor->InsertImage(image), "insert a serialized raster through the typed API");
    const auto withImage = editor->GetDelta();
    RichText display;
    Require(display.SetDelta(withImage) && display.GetText() == u"A😎\ufffcB\n",
            "RichText consumes the editor's styles, image and Unicode text");
    host->Draw(*surface->getCanvas(), {420, 160, 1, 60});
    Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) && editor->GetDelta() == formatted &&
                host->OnTextInput(MakeTextCommand(TextCommand::REDO)) && editor->GetDelta() == withImage,
            "undo and redo the attachment as one editor unit");
    editor->SetSelection(0, 1);
    Require(host->OnTextInput({.type_ = TextInputEvent::Type::MARK, .text_ = u"候補"}) &&
                editor->GetDelta() == withImage,
            "IME preedit leaves the exported committed Delta unchanged");
    host->Draw(*surface->getCanvas(), {420, 160, 1, 60});
    Require(host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"中"}) &&
                editor->GetText() == "中😎\ufffcB\n" &&
                host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                editor->GetDelta() == withImage,
            "commit native IME input and restore displaced formatting on undo");
    editor->SetReadOnly(true);
    Require(host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"blocked"}) &&
                editor->GetDelta() == withImage,
            "read-only mode rejects native editing");
    Require(!editor->SetDelta(R"({"ops":[{"retain":100}]})") && editor->GetDelta() == withImage,
            "rejects a change Delta without altering the open document");
    constexpr std::size_t kImageCount = 1024;
    std::string album = R"({"ops":[)";
    for (std::size_t index = 0; index < kImageCount; ++index) {
        if (index > 0) {
            album += ',';
        }
        album += std::string(R"({"insert":{"image":")") + image +
                 R"("},"attributes":{"alt":"photo"}})";
    }
    album += R"(,{"insert":"\n"}]})";
    Require(editor->SetDelta(album) && display.SetDelta(editor->GetDelta()) &&
                display.GetText() == std::u16string(kImageCount, u'\ufffc') + u"\n",
            "import a large raster batch in source order through both native components");
    display.SetSelection(2, 4);
    Require(display.GetSelectedText() == "photophoto",
            "copy the alternate text of two attachments from a large batch");
    editor->SetReadOnly(false);
    Require(editor->SetDelta(original), "reset styled document for incremental editing");
    const auto beforeChanges = editor->GetDelta();
    Require(!editor->UpdateDelta(R"({"ops":[{"retain":2},{"delete":1}]})") &&
                editor->GetDelta() == beforeChanges,
            "reject edits that cut an emoji surrogate pair atomically");
    Require(editor->UpdateDelta(
                R"({"ops":[{"retain":1},{"retain":2,"attributes":{"strike":true}},
                           {"delete":1},{"insert":"中","attributes":{"underline":true}}]})") &&
                editor->GetText() == "A😎中\n" &&
                editor->GetDelta(1, 2).find(RichStrings::kStrike) != std::string::npos &&
                display.SetDelta(editor->GetDelta()),
            "apply one format, deletion and styled insertion, then read it as RichText");
    Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                editor->GetDelta() == beforeChanges,
            "undo the complete incremental Delta in one command");
    editor->SetSelection(1, 3);
    Require(editor->ToggleFormat(RichFormat::STRIKE),
            "toggle deletion decoration using the same typed command as the toolbar");
    const auto attributes = editor->GetFormats();
    Require(attributes.FindScalar<bool>(RichStrings::kStrike) &&
                *attributes.FindScalar<bool>(RichStrings::kStrike) &&
                display.SetDelta(editor->GetDelta()),
            "query selected deletion decoration and render the same Delta in RichText");
    Require(editor->ToggleFormat(RichFormat::STRIKE) &&
                editor->GetDelta(1, 2).find(RichStrings::kStrike) == std::string::npos,
            "toggle the existing deletion decoration off");
    std::string error;
    Require(BuildLayoutXml("<RichEditor read-only='true' />", {}, error) != nullptr,
            "register the native editor in the XML builder");
}

/**
 * @brief Exercise Markdown fidelity, stylesheet loading, native editing and preview refresh.
 */
void CheckMarkdownComponents() {
    const std::filesystem::path directory(NXR_UI_MARKDOWN_SAMPLE_DIRECTORY);
    std::string error;
    const auto theme = LoadThemeFile(directory / "markdown-theme.xml", error);
    Require(static_cast<bool>(theme), error);
    int changes = 0;
    const auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex flex-direction="row">
             <MarkdownEditor id="editor" width="300" height="260" src="markdown-example.md"
                              on-markdown-edited="edited" />
             <MarkdownView id="viewer" width="300" src="markdown-example.md" />
           </Flex>)",
        {.theme_ = &*theme, .directory_ = directory, .on_event_ = [&](auto action, ViewEvent& event) {
            Require(action == "edited" && std::holds_alternative<std::monostate>(event.GetValue()),
                    "publish a lightweight declarative edit signal");
            ++changes;
        }},
        error));
    Require(static_cast<bool>(root), error);
    const auto editor = std::dynamic_pointer_cast<MarkdownEditor>(root->FindViewById("editor"));
    const auto viewer = std::dynamic_pointer_cast<MarkdownView>(root->FindViewById("viewer"));
    Require(editor && viewer && editor->GetMarkdown() == viewer->GetMarkdown() &&
                viewer->GetText().starts_with(u"Release notes\n"),
            "load the Markdown and theme from files using XML");
    const auto imported = Detail::ParseMarkdown("\xEF\xBB\xBF# Title\r\n\r\nA &amp; B", {}, {});
    Require(imported && imported->size() == 4 && (*imported)[0].text_ == "Title" &&
                (*imported)[1].line_.heading_ == 1 && (*imported)[2].text_ == "A & B",
            "decode CRLF and UTF-8 signatures and merge fragments with the same presentation");

    const auto syntax = Detail::ParseMarkdown(
        "Heading\n===\n\n[project][STRASSE] ***both*** ~~retired~~\n\n"
        "> - [x] quoted task\n\n9. ordered\n\n"
        "```\n**literal** &amp;\n```\n\n"
        "[Straße]: <https://example.test/a(b)?x=1&amp;y=2>\n", {}, {});
    Require(static_cast<bool>(syntax), "parse blocks and resolve forward references");
    Require(syntax->size() >= 2 && (*syntax)[0].text_ == "Heading" &&
                (*syntax)[1].text_ == "\n" && (*syntax)[1].line_.heading_ == 1 &&
            std::ranges::any_of(*syntax, [](const auto& run) {
                return run.text_ == "project" && run.link_ == "https://example.test/a(b)?x=1&y=2";
            }) && std::ranges::any_of(*syntax, [](const auto& run) {
                return run.text_ == "both" && run.bold_ && run.italic_;
            }) && std::ranges::any_of(*syntax, [](const auto& run) {
                return run.text_ == "retired" && run.strikethrough_;
            }),
            "retain heading levels, folded reference labels, and nested inline formatting");
    Require(std::ranges::any_of(*syntax, [](const auto& run) {
                return run.line_.quote_ && run.line_.list_ == RichListMarker::CHECKED;
            }) && std::ranges::any_of(*syntax, [](const auto& run) {
                return run.line_.list_ == RichListMarker::ORDERED && run.line_.ordinal_ == 9;
            }) && std::ranges::any_of(*syntax, [](const auto& run) {
                return run.text_ == "**literal** &amp;";
            }),
            "retain nested task markers, list start numbers and literal code");

    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, root);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(600, 440));
    Require(host && surface && editor->SetMarkdown("**first** &amp; *second*"),
            "attach an editable native sample");
    host->Draw(*surface->getCanvas(), {600, 440, 1});
    Require(editor->RequestFocus(), "focus the Markdown source editor");
    editor->SetSelection(2, 7);
    Require(editor->WrapSelection("~~", "~~") && editor->GetMarkdown() == "**~~first~~** &amp; *second*" &&
                host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                editor->GetMarkdown() == "**first** &amp; *second*" &&
                host->OnTextInput(MakeTextCommand(TextCommand::REDO)) && changes == 3,
            "edit a selection with one undo entry and notify once per committed change");
    Require(host->OnTextInput({.type_ = TextInputEvent::Type::MARK, .text_ = u"候補"}) &&
                changes == 3 && !editor->WrapSelection("*", "*") &&
                host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"中文"}) &&
                changes == 4 && editor->RefreshPreview(*viewer) &&
                viewer->GetText().find(u"中文 & second") != std::u16string_view::npos,
            "publish committed IME text after refreshing the preview");

    Require(viewer->SetMarkdown("[link](https://example.test/?a=1&amp;b=2) ![photo](test.png)\n\n"
                                "- [x] task\n\n| Field | Value |\n| --- | --- |\n| A | B |\n\n"
                                "<b>literal</b>\n") &&
                viewer->GetLink(0) == "https://example.test/?a=1&b=2" &&
                viewer->GetText().find(u"link photo\n") == 0 &&
                viewer->GetText().find(u"<b>literal</b>") != std::u16string_view::npos &&
                viewer->GetText().find(u"Field") != std::u16string_view::npos,
            "decode Markdown links, preserve image fallback, and keep literal HTML inert");
    const auto bitmap = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(12, 12));
    Require(bitmap && viewer->SetImageResolver([&](std::string_view path) {
                Require(path == "test.png", "pass the original decoded image destination");
                return bitmap->makeImageSnapshot();
            }) && viewer->GetText().find(u'\uFFFC') != std::u16string_view::npos,
            "accept an application-supplied Skia image");
    viewer->SetSelection(0, viewer->GetText().size());
    Require(viewer->GetSelectedText().starts_with("link photo"), "copy image alt text with surrounding content");
    Require(!viewer->SetMarkdown("\xC0\x80") && viewer->GetSelectedText().starts_with("link photo"),
            "preserve the displayed document when input is not valid UTF-8");
    Require(viewer->SetMarkdown("| Short | N |\n| --- | ---: |\n| Longer | 123 |\n") &&
                viewer->GetText().find(u"\u2502    N") != std::u16string_view::npos &&
                viewer->GetText().find(u"\u2502  123") != std::u16string_view::npos,
            "align compact table columns and honor the source's alignment markers");
    Require(viewer->SetMarkdown("> ```\n> literal\nOutside\n\nA  \nB\\\nC\nD") &&
                viewer->GetText() == u"literal\nOutside\nA\nB\nC D\n",
            "end a fenced quote at the container boundary and distinguish hard and soft line breaks");
    Require(viewer->SetMarkdown("(www.example.test)(https://example.test/a(b))") &&
                viewer->GetLink(1) == "http://www.example.test" &&
                viewer->GetLink(19) == "https://example.test/a(b)",
            "stop adjacent bare links at unmatched closing parentheses");

    const auto damaged = Detail::ParseMarkdown(
        "<span title='**literal** &amp;'>x</span> <!-- ~~literal~~ -->\n\n"
        "<broken title=\"oops\n\n[unfinished](path **still bold**\n\n"
        "**outer _cross** end_ &nope; &#xQQ; `unfinished\n\n"
        "## Continues\n\n[valid](https://example.test)", {}, {});
    Require(static_cast<bool>(damaged), "publish a document with unfinished and crossed syntax");
    std::string recovered;
    for (const auto& run : *damaged) {
        recovered.append(run.text_);
    }
    Require(recovered ==
                "<span title='**literal** &amp;'>x</span> <!-- ~~literal~~ -->\n"
                "<broken title=\"oops\n[unfinished](path still bold\n"
                "outer _cross end_ &nope; &#xQQ; `unfinished\nContinues\nvalid\n" &&
                std::ranges::any_of(*damaged, [](const auto& run) {
                    return run.text_ == "still bold" && run.bold_;
                }) && std::ranges::any_of(*damaged, [](const auto& run) {
                    return run.text_ == "valid" && run.link_ == "https://example.test";
                }),
            "keep malformed source visible and resume parsing subsequent valid markup");
    Common::StopSource stopped;
    stopped.request_stop();
    Require(!Detail::ParseMarkdown("# Obsolete", {}, {}, stopped.get_token()),
            "discard a canceled parse without publishing partial runs");
    Common::StopSource interrupted;
    unsigned resolved = 0;
    Require(!Detail::ParseMarkdown(
                "![first](one.png)\n\n![second](two.png)", {},
                [&](std::string_view) -> sk_sp<SkImage> {
                    ++resolved;
                    interrupted.request_stop();
                    return {};
                }, interrupted.get_token()) && resolved == 1,
            "stop at the next block boundary after canceling during a parse");
    Require(viewer->SetMarkdown("A <!-- incomplete\n\nB **recovers**\n\n"
                                "[label <i title=']'>ok</i>](https://example.test)\n") &&
                viewer->GetText().starts_with(u"A <!-- incomplete\nB recovers\nlabel ") &&
                viewer->GetLink(viewer->GetText().find(u"label")) == "https://example.test",
            "recover across blocks and ignore brackets inside a complete tag");

    Require(editor->SetMarkdown("# Edited separately") &&
                viewer->GetText().starts_with(u"A <!-- incomplete") &&
                editor->RefreshPreview(*viewer) && viewer->GetText().starts_with(u"Edited separately"),
            "standalone Markdown views change only when explicitly given new source");
}

/**
 * @brief Verify local package loading, runtime theme validation and selection retention.
 */
void CheckMarkdownThemePackages() {
    const std::filesystem::path assets(NXR_UI_MARKDOWN_SAMPLE_DIRECTORY);
    std::string error;
    const auto directory = assets / "markdown-theme-pack";
    const auto package = LoadThemePackage(directory, error);
    Require(package && error.empty() && package->GetId() == "desktop.markdown" &&
                package->GetDefaultVariant() == "paper" &&
                package->GetVariants() == std::vector<std::string>{"paper", "ink"} &&
                package->GetTheme() == package->GetTheme("paper") && !package->GetTheme("absent"),
            "read immutable variants in manifest order");
    Require(static_cast<bool>(LoadThemePackage(directory / "theme-package.xml", error)),
            "accept both a package directory and the explicit manifest");

    const auto session = std::make_shared<ThemeSession>();
    Require(session->SetPackage(package, "ink"), "activate a Markdown palette before building the views");
    int changes = 0;
    const auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex flex-direction="row" on-theme-changed="theme">
              <MarkdownEditor id="editor" width="120" markdown="# Source draft"/>
              <MarkdownView id="preview" width="360" height="160" markdown="# Release notes"/>
            </Flex>)",
        {.on_event_ = [&](auto action, auto& event) {
             Require(action == "theme" && std::get<std::string>(event.GetValue()) == "paper",
                     "deliver the selected runtime theme variant");
             ++changes;
         }, .theme_session_ = session}, error));
    Require(static_cast<bool>(root), error);
    const auto editor = std::dynamic_pointer_cast<MarkdownEditor>(root->FindViewById("editor"));
    const auto preview = std::dynamic_pointer_cast<MarkdownView>(root->FindViewById("preview"));
    Require(editor && preview && session->GetVariant() == "ink" && changes == 0,
            "apply the same package independently to both Markdown components");
    preview->SetSelection(0, 7);
    const auto selection = preview->GetSelection();
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(480, 160));
    const auto window = std::make_shared<TestWindow>();
    const auto host = ElementHost::Attach(window, root);
    Require(host && surface, "prepare the theme package visual fixture");
    const auto background = [&] {
        host->Draw(*surface->getCanvas(), {480, 160, 1});
        SkPixmap pixels;
        Require(surface->peekPixels(&pixels), "measure the packaged preview surface");
        return pixels.getColor(420, 120);
    };
    Require(background() == 0xff232322 && session->SetVariant("paper") && changes == 1 &&
                background() == 0xfffcfcfb && preview->GetSelection() == selection &&
                preview->GetSelectedText() == "Release" &&
                editor->GetMarkdown() == "# Source draft",
            "switch the package without changing either document or the preview selection");
    Require(!session->SetVariant("missing") && changes == 1 && background() == 0xfffcfcfb &&
                preview->GetSelection() == selection,
            "reject a missing variant and keep the current palette");

    const auto temporary = Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(temporary), "reserve an isolated temporary package directory");
    const auto directoryRoot = temporary.GetValue().Path();
    const auto bundle = directoryRoot / "bundle";
    Require(std::filesystem::create_directory(bundle), "create the fixture package folder");
    const auto write = [](const std::filesystem::path& path, std::string_view xml) {
        std::ofstream output(path);
        output << xml;
        output.close();
        return !output.fail();
    };
    Require(write(directoryRoot / "outside.xml", "<Theme />") && write(bundle / "theme-package.xml", R"(
        <ThemePackage version="1" id="test" name="Test" default="bad">
          <Variant name="bad" file="../outside.xml" />
        </ThemePackage>)") && !LoadThemePackage(bundle, error),
            "reject theme paths that escape the package directory");
}

/**
 * @brief Verify asynchronous parsing, shaping and mode switches through a real desktop loop.
 * @param app Native desktop application hosting the preview.
 */
void CheckNativeMarkdownPreview(Application& app) {
    using namespace std::chrono_literals;
    const auto window = app.OpenWindow({.title_ = "Markdown preview check", .width_ = 720,
                                       .height_ = 440, .render_mode_ = RenderMode::CPU});
    std::string error;
    const auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex width="100%" height="100%" flex-direction="row">
              <MarkdownEditor id="editor" flex-grow="1" flex-basis="0" min-width="0"/>
              <ScrollView id="preview-pane" flex-grow="1" flex-basis="0" min-width="0">
                <MarkdownView id="preview" width="100%" padding="16"/>
              </ScrollView>
            </Flex>)", {}, error));
    Require(window && root, error);
    const auto source = std::dynamic_pointer_cast<MarkdownEditor>(root->FindViewById("editor"));
    const auto viewer = std::dynamic_pointer_cast<MarkdownView>(root->FindViewById("preview"));
    const auto pane = root->FindViewById("preview-pane");
    Require(source && viewer && pane, "build independent Markdown components");
    source->SetLivePreview(viewer);
    const auto host = ElementHost::Attach(window, root);
    Require(static_cast<bool>(host), "attach the split Markdown layout");
    const auto waitFor = [&](const auto& ready) {
        const auto deadline = Window::Clock::now() + 10s;
        while (!ready() && Window::Clock::now() < deadline && app.Pump(20ms)) {
        }
        return ready();
    };
    auto& editor = *source;
    auto& preview = *viewer;
    Require(waitFor([&] { return editor.GetBounds().width() > 0; }) && editor.RequestFocus(),
            "start with the source pane visible and focused");
    Require(editor.SetMarkdown("# Older") && editor.SetMarkdown("# Current") &&
                host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u" state"}) &&
                waitFor([&] { return preview.GetMarkdown() == "# Current state"; }),
            "publish only the latest committed source to the live native preview");
    editor.SetVisible(false);
    Require(!editor.IsVisible() && preview.GetText().starts_with(u"Current state") &&
                !host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"ignored"}) &&
                editor.GetMarkdown() == "# Current state",
            "present the same document read-only without routing edits to the hidden source");
    preview.SetSelection(0, preview.GetText().size());
    Require(preview.GetSelectedText().starts_with("Current state"), "retain selection in read-only mode");
    editor.SetVisible(true);
    pane->SetVisible(false);
    editor.SetLivePreview(nullptr);
    Require(waitFor([&] { return editor.GetBounds().width() >= 700; }) && editor.RequestFocus() &&
                host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                editor.GetMarkdown() == "# Current",
            "retain the source editor's undo history across mode changes");

    std::string huge;
    constexpr std::string_view kLine = "Markdown [reference](https://example.test) and **notes**.\n\n";
    while (huge.size() < 500000) {
        huge.append(kLine.substr(0, 500000 - huge.size()));
    }
    pane->SetVisible(true);
    editor.SetLivePreview(viewer);
    Require(editor.SetMarkdown(huge), "begin a background preview of a 500,000-character document");
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(720, 440));
    Require(static_cast<bool>(surface), "allocate native preview fixture canvas");
    host->Draw(*surface->getCanvas(), {720, 440, 1});
    const auto start = Window::Clock::now();
    Require(editor.RequestFocus() && host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT,
                .text_ = u" latest"}) &&
                waitFor([&] { return preview.GetMarkdown().ends_with(" latest"); }) &&
                preview.GetMarkdown().size() == huge.size() + 7,
            "continue native editing while the large live preview catches up");
    std::cout << "Native live preview, 500000 characters (ms)  "
              << std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count()
              << '\n';

    Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) && editor.GetMarkdown() == huge,
            "retain source undo after a large asynchronous preview");

    // Let a one-shot UI timer mark the end of a bounded test interval.
    const auto pumpFor = [&](std::chrono::milliseconds delay) {
        bool eligible = false;
        const auto timer = app.StartTimer(delay, false, [&] { eligible = true; });
        const bool reached = timer != 0 && waitFor([&] { return eligible; });
        app.CancelTimer(timer);
        Require(reached, "wait through a native preview interval");
    };
    const auto obsolete = huge + "\n\nObsolete background preview";
    Require(editor.SetMarkdown(obsolete), "queue a large draft that will be superseded");
    pumpFor(79ms);
    std::string current;
    current.reserve(500032);
    for (std::size_t line = 0; current.size() < 500000; ++line) {
        current += "**Item " + std::to_string(line) + "** [details](https://example.test)\n\n";
    }
    current += "Latest after width change";
    const auto resizeStart = Window::Clock::now();
    Require(editor.SetMarkdown(current), "supersede the running preview");
    pumpFor(79ms);
    const auto splitWidth = preview.GetBounds().width();
    editor.SetVisible(false);
    Require(pane->SetAttribute("flex-basis", "auto") && pane->SetSize("720", "440"),
            "expand the standalone preview viewport");
    host->Draw(*surface->getCanvas(), {720, 440, 1});
    const bool reflowed = waitFor([&] {
        Require(preview.GetMarkdown() != obsolete, "never publish superseded worker output");
        return preview.GetBounds().width() > splitWidth && preview.GetMarkdown() == current;
    });
    if (!reflowed) {
        std::cerr << "Markdown reflow width " << splitWidth << " -> "
                  << preview.GetBounds().width() << ", pane width " << pane->GetBounds().width()
                  << ", current source " << (preview.GetMarkdown() == current) << '\n';
    }
    Require(reflowed && preview.GetText().ends_with(u"Latest after width change\n"),
            "publish the current document after reflowing a width change");
    std::cout << "Native live preview with distinct paragraphs and reflow (ms)  "
              << std::chrono::duration<double, std::milli>(Window::Clock::now() - resizeStart).count()
              << '\n';

    const auto ui = app.GetTaskRunner();
    const auto releaseAt = Common::Deadline::After(30s).GetTimePoint();
    using Task = Common::SequencedTaskRunner::Task;
    std::vector<Common::TaskTicket> pending;
    while (pending.size() < 8192) {
        auto ticket = ui.TryPostCancelableAt(Task([] {}), releaseAt);
        if (!ticket) {
            break;
        }
        pending.push_back(std::move(ticket));
    }
    constexpr std::string_view kRetried = "# Preview after reply capacity returns";
    Require(!pending.empty() && pending.size() < 8192 && editor.SetMarkdown(kRetried),
            "fill the reply queue before submitting a new preview");
    pumpFor(125ms);
    Require(preview.GetMarkdown() == current && pending.back().Cancel(),
            "keep the previous preview while reserving the reply fails");
    Require(waitFor([&] { return preview.GetMarkdown() == kRetried; }),
            "publish the latest snapshot after one reply slot is freed");
    for (auto& ticket : pending) {
        ticket.Cancel();
    }

    Require(editor.SetMarkdown(current + "\n\nDiscard after window close"),
            "submit another large document before closing the retained window");
    pumpFor(79ms);
    window->Close();
    pumpFor(175ms);
    Require(preview.GetMarkdown() == kRetried,
            "discard an outstanding reply after the retained UI window closes");
    std::cout << "Markdown preview recovered from a full reply queue and discarded a closed-window reply\n";
}

/**
 * @brief Measure editing and paint in 500,000-character Markdown source documents.
 * @param output Stream receiving milliseconds for the UI-thread workload.
 */
void CheckMarkdownEditPerformance(std::ostream& output) {
    constexpr std::size_t kCharacters = 500000;
    constexpr std::size_t kEdits = 96;
    constexpr std::pair<std::string_view, std::u16string_view> kDocuments[]{
        {"many lines", u"- **Status**: update the Markdown document.\n"},
        {"single line", u"**Status**: update the Markdown document. "},
        {"Chinese", u"- **处理状态**：记录编辑和预览的测试结果。\n"},
    };
    for (const auto& [label, fragment] : kDocuments) {
        std::u16string source;
        source.reserve(kCharacters);
        while (source.size() < kCharacters) {
            source.append(fragment.substr(0, kCharacters - source.size()));
        }
        const auto editor = std::make_shared<MarkdownEditor>();
        const auto window = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::SUMMARY);
        const auto host = ElementHost::Attach(window, editor);
        const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(720, 460));
        Require(host && surface && editor->SetMarkdown(Detail::ToUtf8(source)),
                "load 500,000 Markdown characters");
        const auto draw = [&] { host->Draw(*surface->getCanvas(), {720, 460, 1}); };
        draw();
        Require(editor->RequestFocus(), "focus the large native editor");
        editor->SetSelection(kCharacters / 2, kCharacters / 2);
        draw();
        std::array<double, kEdits> samples;
        for (std::size_t index = 0; index < kEdits; ++index) {
            const auto start = Window::Clock::now();
            Require(host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"x"}),
                    "accept a native edit inside the large Markdown document");
            draw();
            samples[index] =
                std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count();
        }
        Require(editor->GetMarkdown() == Detail::ToUtf8(source.insert(kCharacters / 2, kEdits, u'x')),
                "preserve all source bytes outside the edited interval");
        std::ranges::sort(samples);
        output << "Markdown edit and CPU paint, 500000 characters ("
               << label << ", ms)  p50 " << samples[kEdits / 2]
               << "  p95 " << samples[kEdits * 95 / 100] << "  max " << samples.back() << '\n';
    }
}

/**
 * @brief Verify shared rich line geometry and compact editing events.
 */
void CheckRichParagraphFormats() {
    using Common::Value;
    const auto editor = std::make_shared<RichEditor>();
    const auto window = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::SUMMARY);
    const auto host = ElementHost::Attach(window, editor);
    auto image = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(520, 210));
    Require(editor->SetDelta(
        R"({"ops":[{"insert":"Heading","attributes":{"color":"#FF0010","link":"https://example.org/"}},{"insert":"\n"},{"insert":"First item\nSecond item\n"}]})"),
        "install a styled document for paragraph editing");
    host->Draw(*image->getCanvas(), {520, 210, 1, 60});
    Require(editor->RequestFocus(), "focus the paragraph editor");
    int selectionChanges = 0;
    std::string change;
    editor->AddEventListener(
        RichStrings::kSelectionChanged, EventPhase::TARGET,
        [&](ViewEvent&) { ++selectionChanges; });
    editor->AddEventListener(
        RichStrings::kDeltaChanged, EventPhase::TARGET,
        [&](ViewEvent& event) { change = std::get<std::string>(event.GetValue()); });
    editor->SetSelection(1, 5);
    Require(selectionChanges == 1 && editor->Format(RichFormat::HEADER, Value(std::int64_t{2})) &&
                editor->Format(RichFormat::ALIGN, Value("center")) &&
                editor->GetDelta().find("\"header\":2") != std::string::npos &&
                change.find("\"retain\":7") != std::string::npos,
            "format the full line and publish a compact change addressed to its newline");
    Require(editor->FormatLine(8, 21, RichFormat::LIST, Value("ordered")),
            "apply ordered numbering to the selected hard lines");
    editor->SetSelection(8, 10);
    Require(editor->SetSelectionFontSize(27.5f) && !editor->SetSelectionFontSize(0.f),
            "set a fractional selection font size and reject a zero-pixel font");
    const auto attributes = editor->GetFormats();
    const auto* size = attributes.FindScalar<double>(RichStrings::kSize);
    Require(size && *size == 27.5 && editor->GetDelta(8, 2).find("27.5") != std::string::npos,
            "retain the numeric font size in the shared Delta format");
    const auto targetDelta = editor->GetDelta();
    RichText display;
    Require(display.SetDelta(targetDelta) && editor->GetLink(1) == display.GetLink(1) &&
                display.GetLink(1) == "https://example.org/",
            "resolve the same hyperlink and paragraph metadata in both rich controls");
    auto viewer = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(520, 210));
    display.Layout(SkSize::Make(520, 210));
    display.Paint(*viewer->getCanvas());
    editor->SetSelection(0, 0);
    host->Draw(*image->getCanvas(), {520, 210, 1, 60});
    const auto leftmostRed = [](SkSurface& rendered) {
        SkPixmap pixels;
        Require(rendered.peekPixels(&pixels), "read shared native raster output");
        int left = pixels.width();
        for (int y = 0; y < 56; ++y) {
            for (int x = 0; x < left; ++x) {
                const auto color = pixels.getColor(x, y);
                if (SkColorGetR(color) > 190 && SkColorGetG(color) < 50) {
                    left = x;
                }
            }
        }
        return left;
    };
    const auto editorLeft = leftmostRed(*image);
    const auto viewerLeft = leftmostRed(*viewer);
    Require(editorLeft > 160 && editorLeft < 280 && std::abs(editorLeft - viewerLeft) <= 8,
            "render the same heading size and centered position in editor and viewer");
}

/**
 * @brief Exercise mixed-language rich documents through native editing and paint.
 * @param output Stream receiving measured release-build latencies.
 * @param rows Number of distinct styled paragraphs.
 */
void BenchmarkRichEditor(std::ostream& output, std::size_t rows) {
    constexpr std::size_t kSamples = 120;
    const auto json = Benchmark::BuildRichStressDocument(rows);

    const auto editor = std::make_shared<RichEditor>();
    const auto window = std::make_shared<TestWindow>(WindowOptions{}, TextInputQuery::VISIBLE_SURROUNDING);
    const auto host = ElementHost::Attach(window, editor);
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1200, 720));
    const auto draw = [&] { host->Draw(*surface->getCanvas(), {1200, 720, 2, 60}); };
    const auto elapsed = [](Window::Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count();
    };
    const auto report = [&](std::string_view name, const auto& step) {
        std::array<double, kSamples> samples;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const auto start = Window::Clock::now();
            step(i);
            samples[i] = elapsed(start);
        }
        std::ranges::sort(samples);
        output << name << " p50 " << samples[kSamples / 2] << " p95 "
               << samples[kSamples * 95 / 100 - 1] << " max " << samples.back() << " ms"
               << std::endl;
    };

    output << rows * Benchmark::kRichStressSpansPerRow << " rich spans, " << rows << " paragraphs, "
           << rows * Benchmark::kRichStressUnitsPerRow << " UTF-16 units, 600x360 at 2x raster" << std::endl;
    auto start = Window::Clock::now();
    Require(host && surface && editor->SetDelta(json), "import all styled paragraphs");
    Require(editor->GetSelection().first == rows * Benchmark::kRichStressUnitsPerRow,
            "load every UTF-16 unit with no import truncation");
    output << "Delta parse and install " << elapsed(start) << " ms" << std::endl;
    start = Window::Clock::now();
    draw();
    output << "First layout and paint " << elapsed(start) << " ms" << std::endl;
    Require(editor->RequestFocus(), "focus the benchmark editor");

    const auto resetCaret = [&] {
        editor->SetSelection(1, 1);
        draw();
    };
    resetCaret();
    report("Insert/backspace and paint", [&](std::size_t i) {
        if (i % 2 == 0) {
            Require(host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"x"}),
                    "commit at the front and rebase remaining intervals");
        } else {
            Require(host->OnTextInput(MakeTextCommand(TextCommand::BACKSPACE)), "delete inserted text");
        }
        draw();
    });
    Require(editor->GetSelection().first == 1, "local editing retains the expected caret");
    editor->SetSelection(1, 3);
    report("Format/undo and paint", [&](std::size_t i) {
        if (i % 2 == 0) {
            Require(editor->Format(RichFormat::ITALIC, Common::Value(true)), "format one range");
        } else {
            Require(host->OnTextInput(MakeTextCommand(TextCommand::UNDO)), "undo one style edit");
        }
        draw();
    });
    resetCaret();
    report("Jump and paint distinct viewports", [&](std::size_t i) {
        const auto caret = ((i * 983) % rows) * Benchmark::kRichStressUnitsPerRow + 1;
        editor->SetSelection(caret, caret);
        draw();
    });
    resetCaret();
    Require(host->QueryTextInputState(TextInputQuery::VISIBLE_CARET).height_ > 0,
            "start scrolling with a visible caret");
    report("Trackpad scrolling and paint", [&](std::size_t) {
        window->SendPointer({
            .type_ = PointerEvent::Type::SCROLL,
            .x_ = 50,
            .y_ = 100,
            .scroll_y_ = 38,
            .scroll_source_ = PointerEvent::ScrollSource::PRECISE,
        });
        draw();
    });
    Require(host->QueryTextInputState(TextInputQuery::VISIBLE_CARET).height_ == 0,
            "move away from the caret while measuring scrolling");
}

/**
 * @brief Exercise asynchronous clipboard edits, native drag routing and privacy boundaries.
 */
void CheckClipboardAndDragging() {
    auto window = std::make_shared<TestWindow>();
    auto root   = std::make_shared<ElementGroup>();
    auto field  = std::make_shared<TextField>();
    auto other  = std::make_shared<TextField>();
    auto button = std::make_shared<Button>("Keep clicks");
    auto host   = ElementHost::Attach(window, root);
    Require(
        host && root->AddChild(button) && root->AddChild(field) && root->AddChild(other),
        "create clipboard and drag test tree");
    Require(!host->NeedsPaintOnKeyboardFocusChange(),
            "native focus alone does not damage a scene without a focused component");
    Require(!host->NeedsPaintOnWindowMove(), "moving an idle scene can reuse the submitted frame");
    Require(
        !ElementHost::Attach(window, std::make_shared<ElementGroup>()),
        "reject a conflicting host");
    Require(root->SetAttribute("window-drag", "true"), "configure XML window drag region");
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    host->Draw(*surface->getCanvas(), {320, 240, 1, 60});
    Require(!window->BeginMove(), "moves require a current primary-button event");
    const auto work = SkIRect::MakeLTRB(-1920, -55, -1, 1025);
    Require(Detail::AnchorFrame(WindowAnchor::CENTER, work, 401, 200) ==
                SkIRect::MakeXYWH(-1161, 385, 401, 200) &&
            Detail::AnchorFrame(WindowAnchor::BOTTOM_RIGHT, work, 4000, 3000) == work,
            "anchor on negative desktop coordinates and contain oversized frames");
    auto palette = std::make_shared<TestWindow>(WindowOptions{.focusable_ = false});
    palette->SendKeyboardFocus(true);
    int enters = 0, leaves = 0;
    palette->SetPointerHandler([&](Window::PointerPhase phase, const PointerEvent&) {
        enters += phase == Window::PointerPhase::ENTER;
        leaves += phase == Window::PointerPhase::LEAVE;
    });
    for (float x : {0.f, 12.f, 320.f, 321.f, 16.f}) {
        palette->SendPointer({PointerEvent::Type::MOVE, x, 3});
    }
    Require(enters == 2 && leaves == 1 && palette->IsPointerInside() &&
            !palette->HasNativeKeyboardFocus() && !palette->AllowsFrameAction(WindowFrameAction::ACTIVATE),
            "nonactivating palettes keep pointer transitions without accepting keyboard focus");
    std::vector<std::pair<Window::PointerPhase, float>> boundary;
    palette->SetPointerHandler([&](Window::PointerPhase phase, const PointerEvent& event) {
        enters += phase == Window::PointerPhase::ENTER;
        leaves += phase == Window::PointerPhase::LEAVE;
        boundary.emplace_back(phase, event.x_);
    });
    palette->SendPointer({PointerEvent::Type::DOWN, 16, 3});
    palette->SendPointer({PointerEvent::Type::UP, -1, 3});
    Require(!palette->IsPointerInside() && leaves == 2 &&
                boundary == std::vector<std::pair<Window::PointerPhase, float>>{
                    {Window::PointerPhase::INPUT, 16}, {Window::PointerPhase::LEAVE, 16},
                    {Window::PointerPhase::INPUT, -1}},
            "leave reports the last inside point before delivering the outside release");
    palette->SendPointerLeave();
    palette->SendPointer({.type_ = PointerEvent::Type::SCROLL, .x_ = 16, .y_ = 3,
                          .scroll_source_ = PointerEvent::ScrollSource::FINGER_END});
    palette->SendPointer({.type_ = PointerEvent::Type::SCROLL, .x_ = 16, .y_ = 3,
                          .scroll_phase_ = PointerEvent::ScrollPhase::CANCELLED});
    Require(enters == 2 && leaves == 2 && !palette->IsPointerInside(),
            "outside release leaves once even with late native leave and gesture packets");
    palette->SetPointerHandler({});

    int clicked = 0;
    button->SetOnClick([&] { ++clicked; });
    window->SendPointer({PointerEvent::Type::DOWN, 20, 15});
    window->SendPointer({PointerEvent::Type::UP, 20, 15});
    Require(clicked == 1 && window->GetMoveCount() == 0, "drag region preserves button activation");
    window->SendPointer({PointerEvent::Type::DOWN, 20, 220});
    Require(window->GetMoveCount() == 1, "unused drag region starts native move");
    auto caption = std::make_shared<ElementGroup>();
    auto inset = std::make_shared<CanvasView>();
    caption->SetWindowDrag(true);
    Require(inset->SetAttribute("height", "50") && inset->SetAttribute("width", "100%") &&
                inset->SetAttribute("window-drag", "false") && caption->AddChild(inset),
            "reserve a passive no-drag area in a custom caption");
    auto captionWindow = std::make_shared<TestWindow>();
    auto captionHost   = ElementHost::Attach(captionWindow, caption);
    captionHost->Draw(*surface->getCanvas(), {320, 240, 1, 60});
    captionWindow->SendPointer({PointerEvent::Type::DOWN, 15, 10});
    captionWindow->SendPointer({PointerEvent::Type::UP, 15, 10});
    Require(captionWindow->GetMoveCount() == 0 && inset->SetAttribute("window-drag", "auto"),
            "exclude a passive child from inherited drag handling");
    captionWindow->SendPointer({PointerEvent::Type::DOWN, 15, 10});
    Require(captionWindow->GetMoveCount() == 1, "restore inherited window dragging");
    auto fixed     = std::make_shared<TestWindow>(WindowOptions{.draggable_ = false});
    auto fixedRoot = std::make_shared<ElementGroup>();
    auto fixedHost = ElementHost::Attach(fixed, fixedRoot);
    fixedRoot->SetWindowDrag(true);
    fixedHost->Draw(*surface->getCanvas(), {320, 240, 1, 60});
    fixed->SendPointer({PointerEvent::Type::DOWN, 10, 10});
    Require(fixed->GetMoveCount() == 0, "window can disable native dragging");

    Require(
        field->RequestFocus() && host->NeedsPaintOnKeyboardFocusChange() && field->SetText("你好"),
        "keep focus repainting for a focused editor");
    field->SetSelection(0, 1);
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::COPY)) && window->GetClipboard() == u"你" &&
            field->GetText() == "你好",
        "copy selected Unicode text");
    window->SetClipboardWritable(false);
    host->OnTextInput(MakeTextCommand(TextCommand::CUT));
    Require(field->GetText() == "你好", "clipboard refusal prevents destructive cut");
    window->SetClipboardWritable(true);
    Require(
        host->OnTextInput(MakeTextCommand(TextCommand::CUT)) && field->GetText() == "好",
        "cut deletes only after a successful clipboard write");
    Require(window->SetClipboardText(u"甲\r\n乙"), "publish text with native line endings");
    host->OnTextInput(MakeTextCommand(TextCommand::PASTE));
    window->DeliverClipboard();
    Require(field->GetText() == "甲 乙好", "paste normalizes line endings in a single-line editor");

    host->OnTextInput(MakeTextCommand(TextCommand::PASTE));
    field->SetSelection(0, 1);
    window->DeliverClipboard();
    Require(
        field->GetText() == "甲 乙好", "discard stale paste after a programmatic selection change");
    host->OnTextInput(MakeTextCommand(TextCommand::PASTE));
    Require(other->RequestFocus(), "switch clipboard target");
    window->DeliverClipboard();
    Require(
        field->GetText() == "甲 乙好" && other->GetText().empty(),
        "clipboard replies never paste into another focused editor");

    Require(
        field->RequestFocus() && field->SetInputType(TextField::InputType::PASSWORD),
        "focus private editor");
    field->SetSelection(0, 4);
    host->OnTextInput(MakeTextCommand(TextCommand::COPY));
    host->OnTextInput(MakeTextCommand(TextCommand::CUT));
    Require(
        window->GetClipboard() == u"甲\r\n乙" && field->GetText() == "甲 乙好",
        "password text never leaves the editor through clipboard operations");
    host->OnTextInput(MakeTextCommand(TextCommand::PASTE));
    window->DeliverClipboard();
    Require(field->GetText() == "甲 乙", "private fields still accept explicit paste");
}

/**
 * @brief Verify default editor menus use DOM cancellation, clipboard privacy and the undo path.
 */
void CheckEditorContextMenu() {
    const auto window = std::make_shared<TestWindow>();
    const auto field = std::make_shared<TextField>();
    const auto host = ElementHost::Attach(window, field);
    Require(host && field->SetText("copy sample"), "attach and populate the context-menu editor");
    window->PaintForTest();
    field->SetSelection(0, 4);
    const auto menu = [&] {
        window->SendPointer({PointerEvent::Type::CONTEXT_MENU, 24, 20});
        window->PaintForTest();
    };
    const auto click = [&](float y) {
        window->SendPointer({PointerEvent::Type::DOWN, 40, y});
        window->SendPointer({PointerEvent::Type::UP, 40, y});
    };
    const auto listener = field->AddEventListener("context-menu", EventPhase::TARGET, [](ViewEvent& event) {
        event.PreventDefault();
    });
    menu();
    Require(!Popup::IsOpen(*field), "DOM default cancellation intercepts the editor menu");
    field->RemoveEventListener(listener);
    menu();
    Require(Popup::IsOpen(*field), "open the editor context menu at the pointer");
    click(70);
    Require(window->GetClipboard() == u"copy" && !Popup::IsOpen(*field),
            "copy the original selection and dismiss the menu");
    field->SetSelection(11, 11);
    menu();
    click(100);
    window->DeliverClipboard();
    Require(field->GetText() == "copy samplecopy", "paste through the focused clipboard command");
    menu();
    click(168);
    Require(field->GetText().empty() && host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                field->GetText() == "copy samplecopy", "clear text through the undoable edit path");
    Require(field->SetInputType(TextField::InputType::PASSWORD) && field->SetText("hidden"),
            "enable secure editor mode");
    field->SetSelection(0, 4);
    menu();
    click(70);
    Require(window->GetClipboard() == u"copy", "secure text cannot be copied by its menu");
    Popup::Close(*field);
}

/**
 * @brief Verify native-close policies preserve application state until closure is accepted.
 */
void CheckClosePolicy() {
    auto window   = std::make_shared<TestWindow>();
    int  attempts = 0;
    window->SetCloseHandler([&] {
        ++attempts;
        Require(!window->RequestClose(), "reject a recursive close request");
        return attempts == 2;
    });
    Require(!window->RequestClose() && !window->IsClosed(), "preserve window after close veto");
    Require(window->RequestClose() && window->IsClosed(), "accept later user close");
    auto fixed = std::make_shared<TestWindow>(WindowOptions{.closable_ = false});
    Require(!fixed->RequestClose(), "disable user close by configuration");
    fixed->Close();
    Require(fixed->IsClosed(), "retain explicit programmatic close");
}

/**
 * @brief Verify the default GPU frame and a texture tile restored on the same device.
 * @param app Native application used to create the test drawable.
 */
void CheckNativeGpuTiles(Application& app) {
    using namespace std::chrono_literals;
    /**
     * @brief Inspect the window drawable directly for framebuffer and tile checks.
     */
    class WindowDrawableProbe final : public Element {
    public:
        /**
         * @brief Test callback borrowing the native drawable.
         */
        std::function<void(SkCanvas&)> inspect_;

    private:
        /**
         * @brief Provide the window canvas during its normal paint callback.
         * @param canvas Native Skia destination.
         * @param bounds Logical view bounds.
         */
        void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
            static_cast<void>(bounds);
            if (inspect_) {
                inspect_(canvas);
            }
        }
    };
    auto window = app.OpenWindow({.title_ = "NXR GPU tile check", .width_ = 360, .height_ = 160});
    auto probe = std::make_shared<WindowDrawableProbe>();
    auto host = ElementHost::Attach(window, probe);
    Require(window && host, "create the default GPU window");

    Detail::TileCache cache;
    bool tilePixels = false;
    bool gpuFrame = false;
    probe->inspect_ = [&](SkCanvas& canvas) {
        if (tilePixels || !canvas.recordingContext()) {
            return;
        }
        auto target = canvas.makeSurface(SkImageInfo::MakeN32Premul(272, 32));
        if (!target || !target->recordingContext()) {
            return;
        }
        SkBitmap cursorPixels;
        auto cursorTarget = canvas.makeSurface(SkImageInfo::MakeN32Premul(16, 16));
        Require(static_cast<bool>(cursorTarget), "create a GPU cursor input fixture");
        auto cursorImage = cursorTarget->makeImageSnapshot();
        Require(
            cursorImage && cursorImage->isTextureBacked() &&
                !RasterizeCursor({.image_ = cursorImage}, cursorPixels),
            "reject a GPU texture rather than downloading it for the native cursor");
        Require(CheckNativeSolidRects(canvas), "batch opaque GPU fills without changing pixels");
        CheckCanvasLayer(canvas);
        CheckCanvasBoard(canvas);
        Require(CheckCharts(&canvas), "paint and pick charts through the native GPU");
        Require(CheckGifView(&canvas), "compose GIF frames through the native GPU");
        const auto stacking = canvas.makeSurface(SkImageInfo::MakeN32Premul(1024, 1024));
        Require(static_cast<bool>(stacking), "allocate GPU surface for sibling stacking");
        CheckElementStacking(*stacking);
        CheckElementStates(*stacking);
#if defined(__APPLE__)
        // Use the actual CAMetalLayer drawable. A regular GPU scratch surface is always readable
        // by a shader and would miss a framebuffer-only configuration on the window layer.
        CheckBackdropBlur(canvas);
#else
        CheckBackdropBlur(*stacking->getCanvas());
#endif
        Require(
            CheckTileDamageAndScale(canvas),
            "GPU tile damage and fractional scale match direct pixels");
        auto&      drawing    = *target->getCanvas();
        const auto bounds = SkRect::MakeWH(272, 32);
        int recordings = 0;
        const auto paint = [&](SkCanvas& recorder, std::span<const SkRect>) {
            ++recordings;
            recorder.drawColor(SK_ColorGREEN);
        };
        std::uint32_t color = 0;
        const SkPixmap pixel(SkImageInfo::MakeN32Premul(1, 1), &color, sizeof(color));
        tilePixels = cache.Draw(drawing, bounds, 1, paint) &&
                     cache.Draw(drawing, bounds, 1, paint) && recordings == 1 &&
                     cache.GetResidentTextureCount() == 2 &&
                     target->readPixels(pixel, 260, 8) && pixel.getColor(0, 0) == SK_ColorGREEN;
    };
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        gpuFrame = frame.render_mode_ == RenderMode::GPU &&
                   frame.gpu_readback_ == Window::Clock::duration::zero();
    });
    const auto deadline = Window::Clock::now() + 4s;
    while (!(gpuFrame && tilePixels) && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    window->SetFrameSubmissionCallback({});
    probe->inspect_ = {};
    window->Close();
    Require(gpuFrame && tilePixels, "submit a GPU frame and draw cached GPU tile pixels");
}

/**
 * @brief Keep an owned GPU window and its owner alive through a nested close dispatch.
 * @param app Native application providing the drawable and the nested pump.
 */
void CheckNativeDrawRetirement(Application& app) {
    using namespace std::chrono_literals;
    auto main = app.OpenWindow({.title_ = "NXR paint lifetime main", .render_mode_ = RenderMode::CPU});
    Require(static_cast<bool>(main), "open the native paint lifetime main window");
    std::vector<int> retired;
    auto owner = Dialog::Open(app, {.title_ = "NXR paint lifetime owner", .owner_ = main,
                                    .render_mode_ = RenderMode::CPU},
                              std::make_shared<Element>(), [&] { retired.push_back(2); });
    Require(static_cast<bool>(owner), "open the owner whose native teardown is observed");
    auto probe = std::make_shared<CanvasView>();
    bool drew = false;
    std::shared_ptr<Window> dialog;
    probe->SetDrawHandler([&](SkCanvas& canvas, const SkRect&) {
        if (drew || !canvas.recordingContext()) {
            return;
        }
        drew = true;
        owner->Close();
        Require(dialog->IsClosed() && app.Pump(0ms), "process a nested close during GPU drawing");
        Require(retired.empty(), "retain the drawing branch until its native frame scope exits");
    });
    dialog = Dialog::Open(app, {.title_ = "NXR paint lifetime dialog", .owner_ = owner},
                          probe, [&] { retired.push_back(1); });
    Require(static_cast<bool>(dialog), "open the owned GPU drawable");
    const auto deadline = Window::Clock::now() + 4s;
    while (retired.size() < 2 && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    probe->SetDrawHandler({});
    Require(drew && retired == std::vector<int>{1, 2},
            "retire the drawable before its owner after paint returns");
    main->Close();
    Require(app.Pump(0ms), "retire the test's main window");
}

/**
 * @brief Verify custom dialog ownership and message-box results.
 * @param app Native application hosting the modal windows.
 * @param owner Window which temporarily loses modal input.
 */
void CheckDialogs(Application& app, const std::shared_ptr<Window>& owner) {
    using namespace std::chrono_literals;
    std::string error;
    auto root = BuildLayoutXml(R"(<Flex><Label text="Custom dialog" /></Flex>)", {}, error);
    std::weak_ptr<Element> content = root;
    int completions = 0;
    auto dialog = Dialog::Open(app, {.owner_ = owner, .render_mode_ = RenderMode::CPU},
        std::move(root), [&] {
            Require(!owner->IsInputBlocked() && content.expired(), "release modal content, then notify");
            ++completions;
        });
    Require(dialog && !content.expired() && owner->IsInputBlocked(), "retain a custom XML dialog");
    dialog->Close();
    Require(app.Pump(0ms) && completions == 1, "deliver one custom dialog completion");

    MessageBoxOptions options;
    options.window_.title_ = "NXR message box check";
    options.window_.owner_ = owner;
    options.window_.render_mode_ = owner->GetRequestedRenderMode();
    options.message_ = "Keep the current changes?";
    options.buttons_ = {"Discard", "Keep"};
    options.default_button_ = 1;
    options.cancel_button_ = 0;
    std::optional<std::size_t> selection;
    const auto show = [&] {
        return MessageBox::Show(app, options, [&](auto index) {
            Require(!owner->IsInputBlocked(), "restore owner input before the message-box result");
            selection = index;
            ++completions;
        });
    };

    auto box = show();
    Require(box && box->RequestClose() && app.Pump(0ms) && completions == 2 && !selection,
            "closing the native message box dismisses it without choosing an action");
#if defined(__APPLE__)
    box = show();
    Require(
        box && SendAppKitDialogCommand(app, options.window_.title_, true),
        "deliver Enter to the open AppKit message box");
    Require(box->IsClosed(), "Enter closes the AppKit message box");
    Require(app.Pump(0ms) && completions == 3 && selection == 1,
            "deliver the default message-box action result");
    box = show();
    Require(
        box && SendAppKitDialogCommand(app, options.window_.title_, false),
        "deliver Escape to the open AppKit message box");
    Require(box->IsClosed(), "Escape closes the AppKit message box");
    Require(app.Pump(0ms) && completions == 4 && selection == 0,
            "deliver the configured cancel action result");
    options.window_.width_ = 280;
    options.buttons_ = {"Continue editing this document", "Keep all changes", "Save a copy"};
    options.default_button_ = 2;
    options.message_.assign(900, 'x');
    box = show();
    Require(box && app.Pump(16ms) && box->GetMetrics().GetLogicalHeight() > 112 &&
            SendAppKitDialogCommand(app, options.window_.title_, true) && app.Pump(0ms) &&
            selection == 2 && completions == 5, "fit wrapped actions and retain their original indices");
#endif
    for (auto kind : {AlertKind::INFO, AlertKind::SUCCESS, AlertKind::WARNING, AlertKind::DANGER}) {
        AlertOptions alert{.kind_ = kind, .title_ = "NXR decision check",
                           .message_ = "This action cannot be undone.", .primary_ = "Continue",
                           .alternative_ = "Review changes", .dark_ = kind == AlertKind::DANGER};
        std::optional<Alert::Result> result;
        auto decision = Alert::Show(app, owner, alert, [&](auto choice) {
            Require(!owner->IsInputBlocked() && !result, "complete once after restoring input");
            result = choice;
        });
        Require(decision && owner->IsInputBlocked() && app.Pump(16ms), "present the alert");
#if defined(__APPLE__)
        Require(SendAppKitDialogCommand(app, alert.title_, true) && app.Pump(0ms) &&
                result == (kind == AlertKind::DANGER ? Alert::Result::CANCEL : Alert::Result::PRIMARY),
                "Enter never confirms an irreversible alert by default");
#else
        decision->Close();
        Require(app.Pump(0ms) && result == Alert::Result::CANCEL, "dismiss a modal alert safely");
#endif
    }
}

/**
 * @brief Verify that display callback invalidation is consumed by the frame it updates.
 * @param kind Native desktop backend to exercise.
 */
void CheckNativeFrameCoalescing(BackendKind kind) {
    using namespace std::chrono_literals;
    auto app = Application::Create(kind);
    Require(static_cast<bool>(app), "open desktop for the frame coalescing test");
    auto window = app->OpenWindow({
        .title_       = "NXR Frame Coalescing",
        .width_       = 640,
        .height_      = 480,
        .render_mode_ = RenderMode::CPU,
    });
    auto root   = std::make_shared<ElementGroup>();
    auto marker = std::make_shared<CanvasView>();
    auto list   = std::make_shared<ListView>();
    auto probe  = std::make_shared<Detail::FrameDeadlineProbe>();
    const std::vector<float> heights(50000, 20);
    std::array<float, 512>   suffix;
    suffix.fill(32.5f);
    std::size_t firstRecord = 0;
    Require(
        window && marker->SetAttribute("height", "16") && list->SetAttribute("flex-grow", "1") &&
            root->AddChild(marker) && root->AddChild(list) && root->AddChild(probe) &&
            list->SetSizedItems(
                heights,
                [] { return std::make_shared<Label>(); },
                [&](Element& row, std::size_t index) {
                    static_cast<Label&>(row).SetText(
                        "Row " + std::to_string(firstRecord + index + 1));
                }),
        "host the 50,000-row coalescing fixture");
    auto host = ElementHost::Attach(window, root);
    Require(static_cast<bool>(host), "attach the coalescing scene to the native window");
    const auto pumpUntil = [&](const auto& done) {
        const auto deadline = Window::Clock::now() + 2s;
        while (!done() && Window::Clock::now() < deadline && app->Pump(20ms)) {
        }
        return done();
    };
    bool mapped = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission&) { mapped = true; });
    Require(pumpUntil([&] { return mapped; }), "map and present the initial viewport");

    std::size_t revision             = 0;
    std::size_t paintedRevision      = 0;
    bool        invalidateDuringDraw = false;
    marker->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
        paintedRevision = revision;
        SkPaint paint;
        paint.setColor(revision % 2 ? SK_ColorGREEN : SK_ColorBLUE);
        canvas.drawRect(bounds, paint);
        if (std::exchange(invalidateDuringDraw, false)) {
            window->RequestFrame();
        }
    });
    for (const bool requestAnotherFrame : {false, true}) {
        const auto  expected    = requestAnotherFrame ? 2u : 1u;
        const auto  newRevision = revision + 1;
        std::size_t pacedFrames = 0;
        std::size_t cleanTicks  = 0;
        double      anchoredOffset = 0;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            if (!frame.display_paced_ || paintedRevision != newRevision) {
                return;
            }
            ++pacedFrames;
            Require(
                list->GetScrollOffset() == anchoredOffset && anchoredOffset > 1000 &&
                    list->GetRealizedCount() > 0 && list->GetRealizedCount() < 64,
                "present a scrolled, virtualized viewport on the requested tick");
            if (pacedFrames == expected) {
                Require(
                    window->RequestDisplayTick([&](Window::Clock::time_point) {
                        ++cleanTicks;
                        Require(
                            window->RequestDisplayTick(
                                [&](Window::Clock::time_point) { ++cleanTicks; }),
                            "queue the second observation tick");
                    }),
                    "queue a clock-only observation after the last intended frame");
            }
        });
        Require(
            window->RequestVSync([&](Window::Clock::time_point) {
                revision = newRevision;
                list->ScrollTo(10000 * newRevision * 20.0 + .25);
                anchoredOffset = list->GetScrollOffset();
                if (requestAnotherFrame) {
                    firstRecord += suffix.size();
                    anchoredOffset -= suffix.size() * 20;
                    Require(
                        list->UpdateSizedItems(suffix, suffix.size()),
                        "append and expire indexed rows within one display callback");
                }
                // The revision changes the retained canvas content as well as the window.
                const std::shared_ptr<Element> content = marker;
                content->Invalidate();
                content->Invalidate();
                Require(paintedRevision != revision, "Invalidate must wait for native paint");
                window->RequestFrame();
                invalidateDuringDraw = requestAnotherFrame;
            }),
            "schedule list changes from a native display callback");
        Require(pumpUntil([&] { return cleanTicks == 2; }), "observe two subsequent native ticks");
        window->SetFrameSubmissionCallback({});
        Require(
            pacedFrames == expected,
            "expected " + std::to_string(expected) + " display-paced submissions, observed " +
                std::to_string(pacedFrames));
    }

    std::size_t                              ticks          = 0;
    std::size_t                              deadlineFrames = 0;
    std::optional<Window::Clock::time_point> requested;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (requested && frame.display_paced_ && frame.draw_started_ >= *requested) {
            Require(ticks == 1, "paint an expired view deadline on the tick that requested it");
            ++deadlineFrames;
        }
    });
    Require(
        window->RequestDisplayTick([&](Window::Clock::time_point time) {
            ++ticks;
            requested = time;
            probe->ScheduleFrame(time);
            Require(
                window->RequestDisplayTick([&](Window::Clock::time_point) { ++ticks; }),
                "queue a clock-only tick after scheduling a due view frame");
        }),
        "schedule a view deadline during a clock-only callback");
    Require(
        pumpUntil([&] { return ticks == 2; }) && deadlineFrames == 1,
        "submit exactly one frame for a deadline requested on a native tick");
    window->SetFrameSubmissionCallback({});
    marker->SetDrawHandler({});
    window->Close();
    std::cout << "Native 50000-row frame coalescing passed\n";
}

/**
 * @brief Play and suspend a delayed round trip on an already mapped native drawable.
 * @param app Application driving the native event loop.
 * @param window Native window accepting display ticks and frame callbacks.
 * @param root Mounted paint subtree receiving the animated opacity.
 */
void CheckNativeAnimationPlayback(Application& app, Window& window, ElementGroup& root) {
    using namespace std::chrono_literals;
    const AnimationOptions options{
        .duration_   = 240ms,
        .delay_      = 225ms,
        .easing_     = Easing{},
        .iterations_ = 2,
        .alternate_  = true};
    const auto pumpUntil = [&](const auto& ready) {
        const auto deadline = Window::Clock::now() + 3s;
        while (!ready() && Window::Clock::now() < deadline && app.Pump(20ms)) {
        }
        return ready();
    };
    const auto start     = Window::Clock::now();
    int        sampled   = 0;
    int        completed = 0;
    double     peak      = 0;
    double     position  = 0;
    bool       descended = false;
    Require(root.SetOpacity(.25f), "set the initial native animation opacity");
    const auto id = root.Animate(
        options,
        [&](Element& target, double progress) {
            Require(
                Window::Clock::now() >= start + options.delay_,
                "paint only after the configured delay");
            ++sampled;
            descended |= progress + .05 < peak;
            peak     = std::max(peak, progress);
            position = progress;
            static_cast<void>(target.SetOpacity(static_cast<float>(.25 + .5 * progress)));
        },
        [&](Element&) { ++completed; });
    Require(id != 0 && sampled == 0, "schedule an animation with a native start deadline");
    bool paused = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (frame.display_paced_ && !paused && position > 0 && position < .75 && !descended) {
            paused = root.PauseAnimation(id);
        }
    });
    Require(pumpUntil([&] { return paused; }), "pause after a partial sample has been submitted");
    window.SetFrameSubmissionCallback({});
    const auto frozenSamples = sampled;
    const auto frozenOpacity = root.GetOpacity();
    int        ticks         = 0;
    Require(
        window.RequestDisplayTick([&](Window::Clock::time_point) {
            ++ticks;
            Require(
                window.RequestDisplayTick([&](Window::Clock::time_point) { ++ticks; }),
                "observe a second native clock tick while the animation is paused");
        }),
        "observe native clock ticks without resuming a track");
    Require(
        pumpUntil([&] { return ticks == 2; }) && sampled == frozenSamples &&
            root.GetOpacity() == frozenOpacity && completed == 0,
        "retain the submitted opacity while native display ticks continue");

    Require(
        root.ResumeAnimation(id) && pumpUntil([&] { return completed == 1; }) && descended &&
            peak > .65 && root.GetOpacity() == .25f && !root.CancelAnimation(id),
        "resume the round trip through both directions and complete exactly once");

    const auto note = std::make_shared<Element>();
    Require(
        root.AddChild(note) && note->SetSize({30, 20}), "mount a second native timeline target");
    auto timeline = CreateTimeline(root);
    timeline.Label("entrance")
        .Add(root, {.opacity_ = .75f}, {.duration_ = 240ms, .easing_ = Easing{}}, "entrance")
        .Add(
            *note,
            {.transform_ = SkMatrix::Translate(80, 0), .from_transform_ = SkMatrix::Translate(-20, 0)},
            {.duration_ = 200ms, .easing_ = Easing{}},
            "<<+=90");
    bool overlapping = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        const auto shift = note->GetTransform().getTranslateX();
        overlapping |= frame.display_paced_ && root.GetOpacity() > .25f &&
                       root.GetOpacity() < .75f && shift > 0 && shift < 80;
    });
    const auto handle = timeline.Play([&](Element&) { ++completed; });
    Require(
        handle && pumpUntil([&] { return completed == 2; }) && overlapping &&
            root.GetOpacity() == .75f && note->GetTransform() == SkMatrix::Translate(80, 0),
        "submit overlapping timeline clips on the same native frames and settle both targets");

    Element* targets[] = {&root, note.get()};
    bool     staggered = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        staggered |= frame.display_paced_ && root.GetOpacity() == .75f &&
                     note->GetOpacity() > .5f && note->GetOpacity() < 1.f;
    });
    const auto batch = Animate(
        root,
        targets,
        {.opacity_ = .5f},
        {.duration_ = 220ms, .easing_ = Easing{}},
        {160ms, Stagger::Origin::LAST},
        [&](Element&) { ++completed; });
    Require(
        batch && pumpUntil([&] { return completed == 3; }) && staggered &&
            root.GetOpacity() == .5f && note->GetOpacity() == .5f,
        "start from the last target and hold the first until its offset on the native clock");

    auto separated = CreateTimeline(root);
    separated.Add(root, {.opacity_ = .75f}, {.duration_ = 100ms}, 70ms)
        .Add(*note, {.opacity_ = .8f}, {.duration_ = 100ms}, 450ms);
    bool changedBetweenClips  = false;
    bool retainedBetweenClips = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (!frame.display_paced_) {
            return;
        }
        if (!changedBetweenClips && root.GetOpacity() == .75f && note->GetOpacity() == .5f) {
            changedBetweenClips = root.SetOpacity(.35f) && note->SetOpacity(.65f);
        } else if (changedBetweenClips && root.GetOpacity() == .35f && note->GetOpacity() == .65f) {
            retainedBetweenClips = true;
        }
    });
    const auto separatePlayback = separated.Play([&](Element&) { ++completed; });
    Require(
        separatePlayback && pumpUntil([&] { return completed == 4; }) && retainedBetweenClips &&
            root.GetOpacity() == .35f && note->GetOpacity() == .8f,
        "release the finished target and leave the upcoming target unchanged until it starts");

    const auto seekable = Animate(
        root,
        {.opacity_ = .5f, .from_opacity_ = 0.f},
        {.duration_ = 400ms, .delay_ = 90ms, .easing_ = Easing{}, .autoplay_ = false},
        [&](Element&) { ++completed; });
    bool submittedAfterSeek = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        submittedAfterSeek |=
            frame.display_paced_ && root.GetOpacity() > .25f && root.GetOpacity() < .5f;
    });
    Require(
        seekable.Seek(200ms) && root.GetOpacity() == .25f && seekable.Play() &&
            pumpUntil([&] { return submittedAfterSeek; }),
        "continue on native frames from the previewed halfway position");
    auto       restartPaint = Window::Clock::time_point{};
    const auto restartTime  = Window::Clock::now();
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (frame.display_paced_ && root.GetOpacity() > 0 &&
            restartPaint == Window::Clock::time_point{}) {
            restartPaint = Window::Clock::now();
        }
    });
    Require(
        seekable.Restart() && root.GetOpacity() == 0 && pumpUntil([&] { return completed == 5; }) &&
            restartPaint >= restartTime + 90ms && root.GetOpacity() == .5f,
        "restart active playback from zero and honor its delay on native frames");

    bool submittedPeak = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        submittedPeak |= frame.display_paced_ && root.GetOpacity() > .8f;
    });
    const auto pulse = Animate(
        root,
        {.opacity_ = .5f, .keyframes_ = {{.offset_ = .5, .opacity_ = 1.f}}},
        {.duration_ = 300ms, .easing_ = Easing{}},
        [&](Element&) { ++completed; });
    Require(
        pulse && pumpUntil([&] { return completed == 6; }) && submittedPeak &&
            root.GetOpacity() == .5f,
        "submit an intermediate keyframe pose and settle on the native display clock");
    window.SetFrameSubmissionCallback({});

    const auto moving = Animate(
        *note, {.transform_ = SkMatrix::Translate(300, 0)},
        {.duration_ = 650ms, .easing_ = Easing{}}, [&](Element&) { ++completed; });
    AnimationHandle returning;
    float interrupted = 0;
    float destination = 0;
    bool carried = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (!frame.display_paced_) {
            return;
        }
        const auto translation = note->GetTransform().getTranslateX();
        if (!returning && completed == 6 && translation >= 130 && translation < 220) {
            interrupted = translation;
            destination = interrupted - 25;
            returning = Animate(
                *note, {.transform_ = SkMatrix::Translate(destination, 0)},
                {.duration_ = 720ms, .easing_ = Easing::InteractiveSpring()},
                [&](Element&) { ++completed; });
            Require(returning && !moving && note->GetTransform().getTranslateX() == interrupted,
                    "replace the native transform track without displacing the submitted pose");
        } else if (interrupted != 0) {
            carried |= translation > interrupted + 2;
        }
    });
    Require(moving && pumpUntil([&] { return completed == 7; }) && carried &&
                interrupted != 0 && !returning && note->GetTransform().getTranslateX() == destination,
            "continue past the interruption before turning and settling the new target on VSync");
    window.SetFrameSubmissionCallback({});
}

/**
 * @brief Observe a focus transition and an interrupted reversal on the real display clock.
 * @param app Application owning the native event loop.
 * @param window Mapped window with a working VSync source.
 * @param host Element host to use temporarily for the transition fixture.
 * @param restore Original root to reattach before returning.
 */
void CheckNativeStateTransitions(
    Application&                    app,
    Window&                         window,
    ElementHost&                    host,
    const std::shared_ptr<Element>& restore) {
    using namespace std::chrono_literals;
    std::string error;
    auto        root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"xml(<Flex><View id="target" width="80" height="40" focusable="true"
                    transition="350ms linear" normal-background="#24405C"
                    focus-background="#5284BF" focus-opacity="0.25" disabled-opacity="1"
                    focus-transform="translateX(160px)" /></Flex>)xml",
        {},
        error));
    const auto  view = root ? root->FindViewById("target") : nullptr;
    Require(view && host.SetRoot(root), error);
    const auto pumpUntil = [&](const auto& ready) {
        const auto deadline = Window::Clock::now() + 3s;
        while (!ready() && Window::Clock::now() < deadline && app.Pump(20ms)) {
        }
        return ready();
    };

    bool mapped = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission&) { mapped = true; });
    Require(pumpUntil([&] { return mapped; }), "present the transition fixture before focusing");
    const auto box = view->GetBounds();
    Require(
        view->RequestFocus() && view->GetOpacity() == 1,
        "start the focus transition at the displayed opacity");

    bool  reversed      = false;
    bool  settled       = false;
    float lastOpacity   = 1;
    int   idleFrames    = 0;
    int   observedTicks = 0;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (!frame.display_paced_) {
            return;
        }
        if (settled) {
            ++idleFrames;
            return;
        }
        const auto sample = view->GetOpacity();
        const auto matrix = view->GetTransform();
        const auto shift  = matrix.getTranslateX();
        Require(
            view->GetBounds() == box &&
                host.PickElement({box.centerX() + shift, box.centerY()}) == view &&
                std::abs(shift - (1.f - sample) * (160.f / .75f)) < .01f,
            "use one animation sample for opacity, transform and picking without Yoga layout");
        if (shift > 2) {
            Require(
                host.PickElement({box.left() + 1, box.centerY()}) != view,
                "remove the former hit region as the animated matrix moves");
        }
        if (!reversed) {
            Require(sample <= lastOpacity, "focus fade advances toward its target");
            lastOpacity = sample;
            if (sample > 0.25f && sample < 0.9f) {
                view->SetEnabled(false);
                Require(
                    view->GetOpacity() == sample && view->GetTransform() == matrix &&
                        view->GetState() == ElementState::DISABLED,
                    "reverse from the submitted opacity and position while input updates "
                    "immediately");
                reversed = true;
            }
            return;
        }
        Require(sample >= lastOpacity, "the disabled-state reversal continues from that frame");
        lastOpacity = sample;
        if (sample == 1) {
            settled = true;
            Require(
                window.RequestDisplayTick([&](Window::Clock::time_point) {
                    ++observedTicks;
                    Require(
                        window.RequestDisplayTick(
                            [&](Window::Clock::time_point) { ++observedTicks; }),
                        "observe a second display tick after the transition ends");
                }),
                "observe display ticks independently of transition repainting");
        }
    });
    Require(
        pumpUntil([&] { return observedTicks == 2; }), "interpolate, reverse and settle on VSync");
    Require(reversed && settled && idleFrames == 0, "settled transitions stop requesting frames");
    window.SetFrameSubmissionCallback({});

    view->SetEnabled(true);
    const auto springStart = Window::Clock::now();
    Require(
        !view->SetAttribute("transition", "400ms spring(0.55, 0)") &&
            view->SetAttribute("transition", "400ms spring(0.55, 2)") && view->RequestFocus(),
        "start a spring transition through the same attribute path used by XML and themes");
    float peakDisplacement = 0;
    float lastDisplacement = 0;
    auto  lastFrameTime    = Window::Clock::duration::zero();
    bool  springSettled    = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (frame.display_paced_) {
            lastDisplacement = view->GetTransform().getTranslateX();
            peakDisplacement = std::max(peakDisplacement, lastDisplacement);
            // The host samples the transition during the draw.
            lastFrameTime = frame.draw_finished_ - springStart;
            springSettled =
                peakDisplacement > 163 && lastDisplacement == 160 && lastFrameTime >= 400ms;
        }
    });
    const auto presentedSpring = pumpUntil([&] { return springSettled; });
    Require(
        presentedSpring,
        "present spring overshoot and its exact endpoint, peak=" +
            std::to_string(peakDisplacement) + " final=" + std::to_string(lastDisplacement) +
            " elapsed_ms=" +
            std::to_string(std::chrono::duration<double, std::milli>(lastFrameTime).count()));
    window.SetFrameSubmissionCallback({});

    Require(view->SetAttribute("transition", "spring") && view->SetStateTransition() &&
                view->SetAttribute("transition", "720ms spring"),
            "configure the interaction preset from XML or C++");
    view->SetEnabled(false);
    float interrupted = 0;
    bool keptMomentum = false;
    bool finished = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (!frame.display_paced_) {
            return;
        }
        const auto shift = view->GetTransform().getTranslateX();
        if (interrupted == 0 && shift < 125 && shift > 60) {
            interrupted = shift;
            view->SetEnabled(true);
            Require(view->RequestFocus() && view->GetTransform().getTranslateX() == interrupted,
                    "retarget twice between display ticks without shifting the displayed pose");
        } else if (interrupted != 0) {
            keptMomentum |= shift < interrupted - 2;
            finished = shift == 160;
        }
    });
    Require(pumpUntil([&] { return finished; }) && keptMomentum,
            "continue toward the old destination briefly before returning to the new destination");
    window.SetFrameSubmissionCallback({});
    CheckNativeAnimationPlayback(app, window, *root);

    // Exercise the real button paint path: the normal border is implicit and
    // pressed-color used to cover the transition sample with the final colour.
    auto button = std::make_shared<Button>();
    Require(button->SetAttribute("button-color", "#202020") &&
                button->SetAttribute("pressed-color", "#E0E0E0") &&
                button->SetAttribute("border-width", "1px") &&
                button->SetAttribute("border-color", "#202020") &&
                button->SetAttribute("pressed-border-color", "#E0E0E0") &&
                button->SetAttribute("transition", "360ms ease-out") && host.SetRoot(button),
            "attach a native pressed transition");
    Require(pumpUntil([&] { return !button->GetBounds().isEmpty(); }), "layout the button");
    const auto size = button->GetBounds();
    auto raster = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(64, 40));
    Require(static_cast<bool>(raster), "allocate a paint probe");
    const auto sample = [&] {
        auto& canvas = *raster->getCanvas();
        canvas.clear(SK_ColorWHITE);
        button->Paint(canvas);
        SkPixmap pixels;
        Require(raster->peekPixels(&pixels), "read transition paint");
        return std::pair{SkColorGetR(pixels.getColor(32, 16)), SkColorGetR(pixels.getColor(32, 0))};
    };
    host.OnPointer({PointerEvent::Type::DOWN, 32, 16});
    Require(button->GetState() == ElementState::PRESSED && sample().first == 32,
            "change input state without jumping to the final pressed fill");
    Require(pumpUntil([&] {
        const auto [fill, edge] = sample();
        return fill > 46 && fill < 224 && edge > 32 && edge < 224;
    }), "interpolate both the pressed fill and the implicit border");
    const auto mid = sample();
    host.OnPointer({PointerEvent::Type::UP, 32, 16});
    Require(sample() == mid, "reverse from the displayed fill and edge");
    Require(pumpUntil([&] { return sample().first == 32 && sample().second == 32; }) &&
                button->GetBounds() == size, "settle without a layout shift");
    Require(host.SetRoot(restore), "restore the native input fixture after exercising transitions");
}

/**
 * @brief Exercise ordinary and nested modal windows through the native event loop.
 * @param app Application owning the test windows.
 * @param window Initially unblocked owner window.
 * @param tool Other dependent window that should be blocked with its owner.
 */
void CheckWindowModality(
    Application& app,
    const std::shared_ptr<Window>& window,
    const std::shared_ptr<Window>& tool) {
    using namespace std::chrono_literals;
#if defined(__APPLE__)
    const bool restoreFocus = window->HasNativeKeyboardFocus();
#endif
    Require(!app.OpenWindow({.modal_ = true}), "reject a modal window without an owner");
    auto dialog = app.OpenWindow({
        .title_ = "NXR UI modal check",
        .width_ = 230,
        .height_ = 138,
        .modal_ = true,
        .owner_ = window,
        .render_mode_ = RenderMode::CPU,
    });
    Require(!window->IsModal() && !tool->IsModal() && dialog && dialog->IsModal() &&
                dialog->GetRole() == WindowRole::TOOL && !dialog->IsInputBlocked(),
            "open an ordinary window with owner-modal input policy");
    Require(window->IsInputBlocked() && tool->IsInputBlocked(), "block the owner's other windows");
#if defined(__APPLE__)
    Require(CheckAppKitModalInput(app, true),
            "AppKit hits the blocked owner and consumes the click before native controls");
#elif defined(_WIN32)
    Require(CheckWin32ModalInput(true), "Win32 blocks owner mouse activation and caption actions");
#endif
    Require(
        !window->RequestClose() && !tool->RequestClose(), "block native close behind the modal");
    Require(!app.OpenWindow({.modal_ = true, .owner_ = window}), "reject a second sibling modal");
    auto nested =
        app.OpenWindow({.title_ = "NXR UI nested check", .modal_ = true, .owner_ = dialog});
    Require(nested && nested->IsModal() && dialog->IsInputBlocked() && !nested->IsInputBlocked(),
            "open a nested modal without re-enabling the original owner");
    Require(nested->RequestClose() && app.Pump(0ms), "close the nested dialog");
    Require(!dialog->IsInputBlocked() && window->IsInputBlocked(), "restore the outer dialog");
    Require(dialog->RequestClose() && app.Pump(0ms), "close the owner-modal dialog");
    Require(!window->IsInputBlocked() && !tool->IsInputBlocked(), "restore the owner's input");
    CheckDialogs(app, window);
#if defined(_WIN32)
    Require(CheckWin32ModalInput(false), "Win32 re-enables native owner input after the modal");
#endif
#if defined(__APPLE__)
    Require(CheckAppKitModalInput(app, false), "AppKit restores native pointer input after the modal");
    if (restoreFocus) {
        const auto deadline = Window::Clock::now() + 800ms;
        while (!window->HasNativeKeyboardFocus() && Window::Clock::now() < deadline &&
               app.Pump(16ms)) {
        }
        Require(window->HasNativeKeyboardFocus(), "restore AppKit keyboard focus to the modal owner");
        const auto background = app.OpenWindow({
            .title_ = "NXR inactive modal check",
            .modal_ = true,
            .owner_ = window,
            .render_mode_ = RenderMode::CPU,
        });
        const auto independent = app.OpenWindow({
            .title_ = "NXR independent modal check",
            .render_mode_ = RenderMode::CPU,
        });
        Require(background && independent, "open an independent window above a modal branch");
        const auto activationDeadline = Window::Clock::now() + 800ms;
        while ((!independent->HasNativeKeyboardFocus() || background->HasNativeKeyboardFocus()) &&
               Window::Clock::now() < activationDeadline && app.Pump(16ms)) {
        }
        Require(independent->HasNativeKeyboardFocus() && !background->HasNativeKeyboardFocus(),
                "keep unrelated windows interactive while an owner is modal-blocked");
        Require(background->RequestClose() && app.Pump(0ms) &&
                    independent->HasNativeKeyboardFocus() && !window->IsInputBlocked(),
                "closing an inactive modal leaves the unrelated window focused");
        independent->Close();
    }
#endif
}

/**
 * @brief Open native windows and verify display timing, IME and ownership.
 * @param kind Requested desktop backend.
 */
void CheckNative(BackendKind kind) {
    using namespace std::chrono_literals;
    auto app = Application::Create(kind);
    Require(static_cast<bool>(app) && !app->GetScreens().empty(), "open native desktop");
    Require(
        !app->OpenWindow({.min_width_ = 200, .max_width_ = 100}),
        "reject contradictory native window size limits");
    auto window = app->OpenWindow({
        .title_       = "NXR UI integration check",
        .width_       = 380,
        .height_      = 300,
        .resizable_   = false,
        .borderless_  = true,
        .draggable_   = false,
        .min_width_   = 400,
        .render_mode_ = RenderMode::CPU,
    });
    Require(static_cast<bool>(window), "create native window");
    const bool checkStandaloneVSync = app->GetBackend() == BackendKind::WAYLAND;
    if (checkStandaloneVSync) {
        // An explicit tick must work even without a frame callback attached to the first buffer.
        window->SetVSyncEnabled(false);
    }
    auto field     = std::make_shared<TextField>();
    auto host      = ElementHost::Attach(window, field);
    bool tick      = false;
    bool timedOut  = false;
    bool submitted = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        Require(
            frame.metrics_.pixel_width_ > 0 && frame.metrics_.pixel_height_ > 0 &&
                frame.draw_started_ <= frame.draw_finished_ &&
                frame.draw_finished_ <= frame.submitted_ &&
                frame.gpu_readback_ == Window::Clock::duration::zero(),
            "report only successful drawable submissions with ordered timings");
        if (frame.display_paced_) {
            Require(
                frame.display_tick_ &&
                    frame.display_tick_->requested_ <= frame.display_tick_->received_ &&
                    frame.display_tick_->received_ <= frame.draw_started_,
                "record ordered timing for the observed native tick");
            if (app->GetBackend() == BackendKind::X11) {
                Require(
                    frame.display_tick_->sequence_ && frame.display_tick_->native_time_us_,
                    "report the X11 server counter and event timestamp");
            } else if (app->GetBackend() == BackendKind::WAYLAND) {
                Require(frame.display_tick_->native_time_us_.has_value(),
                        "report the compositor's Wayland frame timestamp");
            }
            submitted = true;
            window->SetFrameSubmissionCallback({});
        }
    });
    Require(
        window->HasVSync() && window->RequestVSync([&](Window::Clock::time_point) { tick = true; }),
        "request native display tick");
    const auto timeout = app->StartTimer(2s, false, [&] {
        timedOut = true;
        window->Close();
    });
    Require(timeout != 0, "schedule UI timer");
#if defined(__APPLE__)
    // Acquiring focus can pump the first paced frame. Register its timing observer first.
    Require(FocusAppKitIntegrationWindow(*app), "focus the AppKit integration window");
#endif
    while ((!tick || !submitted) && !timedOut && app->Pump(2s)) {
    }
    app->CancelTimer(timeout);
    Require(
        tick && submitted && !timedOut, "deliver a native display tick and submit the paced frame");
    window->SetVSyncEnabled(false);
    std::size_t clockTicks = 0;
    Require(
        window->RequestDisplayTick([&](Window::Clock::time_point) {
            ++clockTicks;
            Require(
                window->RequestDisplayTick([&](Window::Clock::time_point) { ++clockTicks; }),
                "queue a second clock-only callback from the first");
        }),
        "request a native display tick without a repaint");
    const auto clockDeadline = Window::Clock::now() + 2s;
    while (clockTicks < 2 && Window::Clock::now() < clockDeadline && app->Pump(20ms)) {
    }
    // This native desktop can expose the window independently of either tick. The private
    // Wayland compositor separately checks that a clock-only request emits no buffer.
    Require(clockTicks == 2, "deliver both chained clock-only callbacks");
    window->SetVSyncEnabled(true);
#if defined(__APPLE__)
    // Exercise keyboard input before the longer display-driven transition suite.
    Require(field->RequestFocus(), "focus the hosted AppKit editor");
    Require(CheckAppKitCursorUpdate(*window, {20, 20}, CursorKind::TEXT),
            "resolve native AppKit text cursor tracking");
    Require(CheckAppKitIme(*app, *field), "AppKit native IME integration");
    Require(CheckAppKitEmojiCaret(*field), "AppKit places the caret after emoji before painting");
    Require(CheckAppKitCaret(*app, *field), "AppKit caret blinks and restarts after input");
    auto spin = std::make_shared<DoubleSpinBox>();
    Require(
        host->SetRoot(spin) && spin->SetRange(-1, 1) &&
            spin->GetChildren().front()->RequestFocus() && CheckAppKitSpinBox(*spin),
        "AppKit native numeric preedit, commit and stepping");
    auto split = std::make_shared<SplitView>();
    Require(
        split->AddChild(std::make_shared<SplitPane>()) &&
            split->AddChild(std::make_shared<SplitPane>()) && host->SetRoot(split),
        "host a native splitter");
    const auto viewport = window->GetMetrics();
    split->Layout(SkSize::Make(
        viewport.pixel_width_ / viewport.scale_, viewport.pixel_height_ / viewport.scale_));
    const auto divider = split->GetDividerBounds(0);
    Require(CheckAppKitCursorUpdate(*window, divider.center(), CursorKind::COL_RESIZE) &&
                CheckAppKitCursorUpdate(*window, {20, 20}, CursorKind::ARROW),
            "apply and release the native AppKit splitter cursor");
    Require(
        split->RequestFocus() && CheckAppKitSplitKeyboard(*split), "AppKit native splitter arrow");
#endif
    CheckNativeStateTransitions(*app, *window, *host, field);
    const auto metrics = window->GetMetrics();
    Require(
        static_cast<int>(metrics.pixel_width_ / metrics.scale_) >= 399,
        "native window applies the requested minimum client width");
    auto tool = app->OpenWindow({
        .title_       = "NXR UI utility check",
        .width_       = 220,
        .height_      = 160,
        .tool_window_ = true,
        .owner_       = window,
    });
    Require(tool && tool->GetOwner() == window, "create an owned native tool window");
#if defined(__APPLE__)
    Require(CheckAppKitWindowStyles(), "native AppKit borderless and utility styles");
    Require(CheckAppKitClipboard(), "private native pasteboard round-trip");
#endif
    CheckWindowModality(*app, window, tool);
#if defined(__APPLE__)
    Require(CheckAppKitLiveResize(*app), "reflow and present during AppKit event tracking");
    std::string_view popupFailure;
    const bool popupPassed = CheckAppKitToolPopup(*app, popupFailure);
    Require(popupPassed, popupFailure);
    Require(CheckAppKitWindowActions(*app), "apply AppKit window actions and stacking");
#elif defined(_WIN32)
    Require(CheckWin32Paint(*app), "layout and submit only through the Win32 paint procedure");
    Require(CheckWin32Input(*app), "isolate Win32 input across focus changes");
    Require(CheckWin32Pointer(*app), "apply Win32 wheel settings and native pointer handoff");
    Require(CheckWin32WindowActions(*app), "apply Win32 window actions and stacking");
    Require(CheckWin32Accessibility(*app), "expose the scene through Win32 UI Automation");
#elif defined(__linux__)
    if (app->GetBackend() == BackendKind::WAYLAND) {
        Require(!window->SetAlwaysOnTop(true), "Wayland leaves persistent ordering to its shell");
    }
#endif
    CheckNativeGpuTiles(*app);
    window->Close();
    Require(tool->IsClosed(), "closing an owner invalidates its tool window");
    app->Run();
}

}
}

/**
 * @brief Run the requested UI test cases.
 * @param argc Process argument count.
 * @param argv Process arguments.
 * @return Zero if all checks pass.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--charts") {
        XOS::UI::CheckChartsInteraction();
        return XOS::UI::CheckCharts(nullptr) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-charts") {
        return XOS::UI::BenchmarkCharts() ? 0 : 1;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-charts") {
        using namespace XOS::UI;
        const std::string_view mode    = argc > 2 ? argv[2] : "gpu";
        const std::string_view backend = argc == 4 ? argv[3] : "";
        if (argc > 4 || (mode != "cpu" && mode != "gpu") ||
            (argc == 4 && backend != "x11" && backend != "wayland")) {
            std::cerr << "Usage: ui_tests --native-charts [cpu|gpu [x11|wayland]]\n";
            return 1;
        }
        const auto kind = backend == "x11"       ? BackendKind::X11
                          : backend == "wayland" ? BackendKind::WAYLAND
                                                 : BackendKind::AUTOMATIC;
        return CheckNativeCharts(kind, mode == "gpu" ? RenderMode::GPU : RenderMode::CPU) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--tree-view") {
        XOS::UI::CheckTreeInteraction();
        XOS::UI::CheckTreeMultiInteraction();
        return XOS::UI::CheckTreeView() ? 0 : 1;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-tree-view") {
        using namespace XOS::UI;
        const std::string_view mode = argc > 2 ? argv[2] : "";
        const std::string_view backend = argc == 4 ? argv[3] : "";
        if (argc > 4 || (mode != "cpu" && mode != "gpu") ||
            (argc == 4 && backend != "x11" && backend != "wayland")) {
            std::cerr << "Usage: ui_tests --native-tree-view cpu|gpu [x11|wayland]\n";
            return 1;
        }
        const auto kind = backend == "x11" ? BackendKind::X11
                        : backend == "wayland" ? BackendKind::WAYLAND : BackendKind::AUTOMATIC;
        return CheckNativeTreeView(kind, mode == "gpu" ? RenderMode::GPU : RenderMode::CPU) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--carousel") {
        XOS::UI::CheckCarousel();
        XOS::UI::CheckLargeCarousel();
        std::cout << "Carousel checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--color-picker") {
        XOS::UI::CheckColorPicker();
        XOS::UI::CheckColorPickerEditing();
        XOS::UI::CheckLocalizedColorPicker();
        std::cout << "Color picker interaction checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--file-picker") {
        XOS::UI::CheckFilePicker();
        std::cout << "File picker interaction checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-dialogs") {
        using namespace XOS::UI;
        auto app = Application::Create(BackendKind::AUTOMATIC);
        Require(static_cast<bool>(app), "open the default desktop");
        for (auto mode : {RenderMode::CPU, RenderMode::GPU}) {
            auto owner = app->OpenWindow({.title_ = "Dialog owner", .width_ = 420, .height_ = 220,
                                          .render_mode_ = mode});
            Require(owner && app->Pump(std::chrono::milliseconds(20)), "open a dialog owner");
            CheckDialogs(*app, owner);
            owner->Close();
        }
        std::cout << "Native dialogs passed\n";
        return 0;
    }
    if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--native-file-picker") {
        using namespace XOS::UI;
        const std::string_view backend = argc == 3 ? argv[2] : "";
        Require(backend.empty() || backend == "x11" || backend == "wayland",
                "select the default, X11 or Wayland backend");
        CheckNativeFilePicker(backend == "x11" ? BackendKind::X11
                            : backend == "wayland" ? BackendKind::WAYLAND
                                                   : BackendKind::AUTOMATIC);
        std::cout << "Native file and color picker checks passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-gif") {
        using namespace XOS::UI;
        const std::string_view backend = argc == 3 ? argv[2] : "";
        if (argc > 3 || (argc == 3 && backend != "x11" && backend != "wayland")) {
            std::cerr << "Usage: ui_tests --native-gif [x11|wayland]\n";
            return 1;
        }
        const auto kind = backend == "x11" ? BackendKind::X11
                        : backend == "wayland" ? BackendKind::WAYLAND : BackendKind::AUTOMATIC;
        Require(CheckNativeGifView(kind), "play GIF frames on the native repaint loop");
        std::cout << "Native GIF playback checks passed\n";
        return 0;
    }
    if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--native-window-checks") {
        using XOS::UI::BackendKind;
        const std::string_view backend = argc == 3 ? argv[2] : "";
        XOS::UI::Require(backend.empty() || backend == "x11" || backend == "wayland",
                         "select the default, X11 or Wayland backend");
        XOS::UI::CheckNative(backend == "x11"       ? BackendKind::X11
                             : backend == "wayland" ? BackendKind::WAYLAND
                                                    : BackendKind::AUTOMATIC);
        std::cout << "Native window and modality checks passed\n";
        return 0;
    }
    if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--benchmark-rich-editor") {
        const auto size = argc == 3 ? std::string_view(argv[2]) : std::string_view{};
        const auto rows = size == "100k" ? XOS::UI::Benchmark::kRichStressHundredThousandRows :
                          size == "1m" ? XOS::UI::Benchmark::kRichStressMillionRows : 10000;
        XOS::UI::BenchmarkRichEditor(std::cout, rows);
        return 0;
    }
#if defined(__linux__)
    if (argc == 2 && std::string_view(argv[1]) == "--linux-event-poll") {
        XOS::UI::Require(XOS::UI::CheckLinuxEventPoll(), "poll desktop and GLib sources safely");
        std::cout << "Linux desktop poll checks passed\n";
        return 0;
    }
#endif
    if (argc > 1 && std::string_view(argv[1]) == "--native-web-view") {
        return XOS::UI::RunNativeWebViewChecks(argc - 1, argv + 1);
    }
#if defined(__APPLE__)
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-command-menu") {
        const auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(app && XOS::UI::CheckAppKitCommandMenu(), "install and remove AppKit commands");
        std::cout << "AppKit native command menu passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-scroll-routing") {
        const auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(app && XOS::UI::CheckAppKitScrollRouting(*app), "route AppKit momentum");
        std::cout << "AppKit native scroll routing passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-accessibility") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(app && XOS::UI::CheckAppKitAccessibility(*app), "expose the drawn AppKit controls");
        std::cout << "AppKit native accessibility checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-ime-sessions") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(static_cast<bool>(app), "open AppKit desktop");
        XOS::UI::Require(XOS::UI::CheckAppKitImeSessions(*app), "isolate AppKit editor sessions");
        std::cout << "AppKit native IME sessions passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-appkit-input-context") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(app && XOS::UI::CheckAppKitLargeInputQueries(*app, std::cout),
                         "preserve the long document's native input context");
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-appkit-web-view") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(app && XOS::UI::CheckAppKitWebView(*app), "compose a native WebView with Skia");
        std::cout << "AppKit mixed WebView checks passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-appkit-popup") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(static_cast<bool>(app), "open AppKit desktop");
        std::string_view failure;
        const bool passed = XOS::UI::CheckAppKitToolPopup(*app, failure);
        XOS::UI::Require(passed, failure);
        std::cout << "AppKit native dropdown checks passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-appkit-clock") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(static_cast<bool>(app), "open AppKit desktop");
        XOS::UI::Require(
            XOS::UI::CheckAppKitNonKeyDisplayClock(*app), "pace a visible non-key AppKit window");
        std::cout << "AppKit non-key native display clock passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-modals") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(static_cast<bool>(app), "open AppKit desktop");
        auto underneath = app->OpenWindow({
            .title_ = "NXR modal hit-test backdrop",
            .width_ = 420,
            .height_ = 300,
            .render_mode_ = XOS::UI::RenderMode::CPU,
        });
        auto owner = app->OpenWindow({
            .title_ = "NXR UI integration check",
            .width_ = 380,
            .height_ = 270,
            .render_mode_ = XOS::UI::RenderMode::CPU,
        });
        auto tool = app->OpenWindow({
            .title_ = "NXR UI utility check",
            .width_ = 220,
            .height_ = 160,
            .tool_window_ = true,
            .owner_ = owner,
            .render_mode_ = XOS::UI::RenderMode::CPU,
        });
        XOS::UI::Require(underneath && owner && tool && XOS::UI::FocusAppKitIntegrationWindow(*app),
                         "establish native focus before opening a modal");
        XOS::UI::CheckWindowModality(*app, owner, tool);
        std::cout << "AppKit native modal windows passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-appkit-window") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(static_cast<bool>(app), "open AppKit desktop");
        XOS::UI::Require(XOS::UI::CheckAppKitWindowActions(*app), "apply AppKit window actions");
        XOS::UI::Require(XOS::UI::CheckAppKitMenuCascade(*app), "place and activate a native menu cascade");
        std::cout << "AppKit window actions passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-appkit-resize") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(static_cast<bool>(app), "open AppKit desktop");
        XOS::UI::Require(
            XOS::UI::CheckAppKitLiveResize(*app), "reflow and present during AppKit event tracking");
        std::cout << "AppKit raster and live resize checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-maximize") {
        using namespace XOS::UI;
        auto app = Application::Create(BackendKind::APPKIT);
        Require(static_cast<bool>(app), "open AppKit desktop");
        Require(CheckAppKitMaximizedFrame(*app, RenderMode::CPU), "cover a maximized CPU window");
        Require(CheckAppKitMaximizedFrame(*app, RenderMode::GPU), "cover a maximized Metal window");
        std::cout << "AppKit maximize and restore coverage passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-layered") {
        using namespace XOS::UI;
        auto app = Application::Create(BackendKind::APPKIT);
        Require(app && CheckAppKitLayeredRenderers(*app), "submit transparent CPU and Metal frames");
        std::cout << "AppKit per-window transparent renderers passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-visual-effects") {
        using namespace XOS::UI;
        auto app = Application::Create(BackendKind::APPKIT);
        Require(app && CheckAppKitVisualEffects(*app), "install AppKit background materials for CPU and Metal");
        std::cout << "AppKit native background materials passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-appkit-file-drop") {
        using namespace XOS::UI;
        auto app = Application::Create(BackendKind::APPKIT);
        Require(app && CheckAppKitFileDrop(*app), "accept AppKit file drops only after opt-in");
        std::cout << "AppKit file drop opt-in passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-appkit-metal-recovery") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::APPKIT);
        XOS::UI::Require(static_cast<bool>(app), "open AppKit desktop");
        XOS::UI::Require(
            XOS::UI::CheckAppKitMetalRecovery(*app), "recover and present after Metal failure");
        std::cout << "AppKit Metal drawable and renderer recovery passed\n";
        return 0;
    }
#endif
#if defined(__linux__)
    if (argc == 4 && std::string_view(argv[1]) == "--native-egl-recovery") {
        const std::string_view backend = argv[2];
        const std::string_view phase   = argv[3];
        XOS::UI::Require(backend == "wayland" || backend == "x11", "select Wayland or X11");
        XOS::UI::Require(
            phase == "swap-initial" || phase == "swap-mapped" || phase == "bind-mapped",
            "select an EGL failure phase");
        XOS::UI::Require(
            XOS::UI::CheckEglRecovery(
                backend == "wayland" ? XOS::UI::BackendKind::WAYLAND : XOS::UI::BackendKind::X11,
                phase),
            "continue native frames after an EGL failure");
        std::cout << backend << " EGL recovery passed " << phase << '\n';
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-x11-resize-burst") {
        XOS::UI::Require(XOS::UI::CheckX11ResizeBurst(), "submit one latest-size X11 frame");
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-x11-dpi") {
        XOS::UI::Require(XOS::UI::CheckX11DpiChange(), "apply X11 DPI changes to live windows");
        std::cout << "X11 live DPI changes passed\n";
        return 0;
    }
    if (argc > 1 && (std::string_view(argv[1]) == "--native-x11-unavailable-vsync" ||
                     std::string_view(argv[1]) == "--native-x11-present-rejection")) {
        const bool reject = std::string_view(argv[1]) == "--native-x11-present-rejection";
        XOS::UI::Require(
            XOS::UI::CheckX11UnavailablePresentClock(reject), "recover after X11 Present failure");
        std::cout
            << (reject ? "X11 Present rejection and remap recovery passed\n"
                       : "X11 unavailable VSync checks passed\n");
        return 0;
    }
    if (argc >= 2 && std::string_view(argv[1]) == "--native-wayland-configure") {
        const std::string_view renderer = argc >= 3 ? argv[2] : "cpu";
        XOS::UI::Require(renderer == "cpu" || renderer == "gpu", "select CPU or GPU resize drawing");
        bool layered    = false;
        bool fractional = false;
        for (int index = 3; index < argc; ++index) {
            const std::string_view option(argv[index]);
            XOS::UI::Require(
                option == "--layered" || option == "--fractional",
                "select optional --layered or --fractional for the Wayland configure fixture");
            layered |= option == "--layered";
            fractional |= option == "--fractional";
        }
        XOS::UI::Require(
            XOS::UI::CheckWaylandConfigure(
                renderer == "gpu" ? XOS::UI::RenderMode::GPU : XOS::UI::RenderMode::CPU,
                layered,
                fractional),
            "submit the latest Wayland geometry");
        std::cout << "Wayland configure, buffer release and native callback checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-wayland-layered") {
        XOS::UI::Require(
            XOS::UI::CheckWaylandLayeredRenderers(), "submit transparent Wayland CPU and GPU frames");
        std::cout << "Wayland per-window transparent renderers passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-x11-layered") {
        XOS::UI::Require(XOS::UI::CheckX11LayeredPixels(), "submit premultiplied X11 CPU and GPU pixels");
        std::cout << "X11 per-window transparent renderers passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-x11-window") {
        XOS::UI::Require(XOS::UI::CheckX11WindowActions(), "apply X11 window actions and stacking");
        XOS::UI::Require(XOS::UI::CheckX11ClientFrameResize(), "resize X11 client decorations");
        XOS::UI::Require(XOS::UI::CheckX11PresentReentrancy(), "retire windows during X11 Present");
        XOS::UI::Require(
            XOS::UI::CheckX11PresentedPixels(), "present oriented GPU pixels after resize");
        std::cout << "X11 window actions, nested dispatch and presented pixels passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-x11-input") {
        XOS::UI::Require(
            XOS::UI::CheckX11Input(), "deliver X11 keyboard and composition events");
        std::cout << "X11 keyboard and composition checks passed\n";
        return 0;
    }
    if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--native-x11-scroll") {
        const auto mode = argc == 3 ? std::string_view(argv[2]) : std::string_view{};
        XOS::UI::Require(
            mode.empty() || mode == "precise" || mode == "touchpad", "select scroll mode");
        XOS::UI::Require(XOS::UI::CheckX11Scroll(mode), "deliver each native scroll once");
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-wayland-input") {
        XOS::UI::Require(
            XOS::UI::CheckWaylandInput(), "deliver Wayland keyboard and composition events");
        std::cout << "Wayland keyboard and composition checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-wayland-ime") {
        XOS::UI::Require(XOS::UI::CheckWaylandIme(), "apply native Wayland input method transactions");
        std::cout << "Wayland IME transaction, undo and focus checks passed\n";
        return 0;
    }
#endif
#if defined(_WIN32)
    if (argc == 2 && std::string_view(argv[1]) == "--native-win32-accessibility") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::WINDOWS);
        XOS::UI::Require(
            app && XOS::UI::CheckWin32Accessibility(*app),
            "expose the Win32 UI Automation fragment");
        std::cout << "Win32 UI Automation checks passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-win32-layered") {
        using namespace XOS::UI;
        const auto renderer = argc == 3 ? std::string_view(argv[2]) : "";
        if (renderer != "cpu" && renderer != "gpu") {
            std::cerr << "Usage: ui_tests --native-win32-layered cpu|gpu\n";
            return 1;
        }
        const auto app = Application::Create(BackendKind::WINDOWS);
        const auto mode = renderer == "gpu" ? RenderMode::GPU : RenderMode::CPU;
        Require(app && CheckWin32LayeredPaint(*app, mode),
                "resize and submit a transparent window in the requested mode");
        std::cout << "Win32 transparent window check passed (" << renderer << ")\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-win32-coverage") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::WINDOWS);
        XOS::UI::Require(app && XOS::UI::CheckWin32ResizeCoverage(*app),
                         "cover client edges while a resized frame is still being drawn");
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--native-win32-window") {
        auto app = XOS::UI::Application::Create(XOS::UI::BackendKind::WINDOWS);
        XOS::UI::Require(static_cast<bool>(app), "open Win32 desktop");
        XOS::UI::Require(XOS::UI::CheckWin32Paint(*app), "layout and submit through WM_PAINT");
        XOS::UI::Require(
            XOS::UI::CheckWin32Input(*app), "isolate Win32 input across focus changes");
        XOS::UI::Require(
            XOS::UI::CheckWin32Pointer(*app),
            "apply Win32 wheel settings and native pointer handoff");
        XOS::UI::Require(XOS::UI::CheckWin32WindowActions(*app), "apply Win32 stacking and state");
        XOS::UI::Require(XOS::UI::CheckWin32Backdrops(*app), "apply Win32 DWM window materials");
        std::cout << "Win32 window and input checks passed\n";
        return 0;
    }
#endif
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-markdown-parser") {
        std::string source;
        source.reserve(500000);
        for (int index = 0; index < 100000; ++index) {
            source.append("&amp;");
        }
        const auto start = XOS::UI::Window::Clock::now();
        const auto runs = XOS::UI::Detail::ParseMarkdown(source, {}, {});
        const auto duration = std::chrono::duration<double, std::milli>(XOS::UI::Window::Clock::now() - start);
        XOS::UI::Require(runs && runs->size() == 2 && runs->front().text_.size() == 100000,
                         "merge 100,000 decoded entities into one shaped text run");
        std::cout << "Markdown parser, " << source.size() << " bytes (ms)  " << duration.count()
                  << ", " << runs->size() << " output runs\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-markdown-edit") {
        XOS::UI::CheckMarkdownEditPerformance(std::cout);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-markdown-preview") {
        const auto app = XOS::UI::Application::Create();
        XOS::UI::Require(static_cast<bool>(app), "open a native desktop session for live Markdown");
        XOS::UI::CheckNativeMarkdownPreview(*app);
        std::cout << "Native Markdown preview checks passed\n";
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--benchmark-dense") {
        const bool extended = argc == 3 && std::string_view(argv[2]) == "50000";
        return (argc == 2 || extended) && XOS::UI::CheckDensePaint(std::cout, extended) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-picking") {
        XOS::UI::CheckDensePicking(std::cout);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-theme-switch") {
        XOS::UI::CheckThemeSwitchPerformance(std::cout);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-editor-selection") {
        XOS::UI::CheckEditorSelectionBenchmark(std::cout);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-editor-history") {
        XOS::UI::CheckEditorHistoryBenchmark(std::cout);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-editor-scroll") {
        const auto app = XOS::UI::Application::Create();
        XOS::UI::Require(
            app && XOS::UI::CheckNativeEditorScroll(*app),
            "advance editor inertia on native display ticks");
        std::cout << "Native editor scrolling passed\n";
        return 0;
    }
    if (argc >= 2 && std::string_view(argv[1]) == "--native-large-editor") {
        auto             mode = XOS::UI::RenderMode::GPU;
        std::string_view document;
        for (int index = 2; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "cpu") {
                mode = XOS::UI::RenderMode::CPU;
            } else if (argument == "single-paragraph") {
                document = argument;
            } else {
                return 1;
            }
        }
        const auto app = XOS::UI::Application::Create();
        XOS::UI::Require(
            app && XOS::UI::CheckNativeLargeEditor(*app, mode, document),
            "submit the five-million-character editor on native display ticks");
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--benchmark-sublime-editor") {
        const bool cpp      = argc >= 3 && std::string_view(argv[2]) == "--cpp";
        const bool extended = cpp && argc == 4 && std::string_view(argv[3]) == "--5m";
        if (argc != 2 && !(cpp && argc == 3) && !extended) {
            return 1;
        }
        XOS::UI::CheckSublimeEditorPerformance(std::cout, cpp, extended);
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--benchmark-large-editor") {
        std::string_view mode;
        auto             lines = XOS::UI::Benchmark::kLargeEditorLines;
        for (int index = 2; index < argc; ++index) {
            const std::string_view argument(argv[index]);
            if (argument == "--5m") {
                lines = XOS::UI::Benchmark::kExtendedEditorLines;
            } else if (argument == "single-paragraph" || argument == "mixed-paragraph") {
                mode = argument;
            } else {
                return 1;
            }
        }
        XOS::UI::CheckLargeEditor(std::cout, mode, lines);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-bounded-input-context") {
        XOS::UI::CheckLargeSurroundingContext(std::cout);
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--benchmark-dense-native") {
        using namespace XOS::UI;
        const std::string_view size     = argc > 2 ? argv[2] : "50000";
        const std::string_view renderer = argc > 3 ? argv[3] : "gpu";
        const std::string_view scene    = argc > 4 ? argv[4] : "custom";
        if (argc > 5 || (size != "20000" && size != "50000") ||
            (renderer != "cpu" && renderer != "gpu") ||
            (scene != "custom" && scene != "fills" && scene != "damage" &&
             scene != "secondary-damage" && scene != "shared-tiles" &&
             scene != "animated-fills" && scene != "independent-fades")) {
            std::cerr << "Usage: ui_tests --benchmark-dense-native [20000|50000] [gpu|cpu] "
                         "[custom|fills|damage|secondary-damage|shared-tiles|animated-fills|independent-fades]\n";
            return 1;
        }
        auto app = Application::Create();
        if (!app) {
            std::cerr << "Could not open the native desktop for the dense benchmark.\n";
            return 1;
        }
        const auto mode = renderer == "gpu" ? RenderMode::GPU : RenderMode::CPU;
        return CheckNativeDensePaint(*app, std::cout, size == "50000", mode, scene) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--show-dense-tiles") {
        using namespace XOS::UI;
        auto app = Application::Create();
        return app && CheckNativeDensePaint(*app, std::cout, true, RenderMode::GPU, "show") ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-tiles") {
        return XOS::UI::CheckTilePaint(std::cout) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-list-heights") {
        return XOS::UI::CheckListHeightPerformance(std::cout) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-web-placement") {
        XOS::UI::BenchmarkWebPlacement();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-animation") {
        XOS::UI::CheckAnimationFrameWork(std::cout);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-frame-dispatch") {
        XOS::UI::CheckSparseFrameDispatch(std::cout);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-animation") {
        using namespace XOS::UI;
        auto app = Application::Create();
        Require(static_cast<bool>(app), "open a desktop session for the animation test");
        auto window = app->OpenWindow({
            .title_       = "UI animation check",
            .width_       = 400,
            .height_      = 300,
            .render_mode_ = RenderMode::CPU,
        });
        Require(static_cast<bool>(window), "open the native animation window");
        auto root = std::make_shared<ElementGroup>();
        auto host = ElementHost::Attach(window, root);
        Require(host && window->HasVSync(), "host animations with a native display clock");
        CheckNativeAnimationPlayback(*app, *window, *root);
        window->Close();
        std::cout << "Native animation checks passed\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark-layout") {
        return XOS::UI::CheckDenseLayout(std::cout) ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--native-gpu") {
        auto app = XOS::UI::Application::Create();
        XOS::UI::Require(static_cast<bool>(app), "open a desktop session for the GPU test");
        XOS::UI::CheckNativeGpuTiles(*app);
        XOS::UI::CheckNativeDrawRetirement(*app);
        std::cout << "Native GPU frame and tiles passed\n";
        return 0;
    }
    if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--native-frame-coalescing") {
        const std::string_view backend = argc == 3 ? argv[2] : "";
        XOS::UI::Require(
            backend.empty() || backend == "x11" || backend == "wayland",
            "select the default, X11 or Wayland backend");
        XOS::UI::CheckNativeFrameCoalescing(
            backend == "x11"       ? XOS::UI::BackendKind::X11
            : backend == "wayland" ? XOS::UI::BackendKind::WAYLAND
                                   : XOS::UI::BackendKind::AUTOMATIC);
        return 0;
    }
    if ((argc == 2 || argc == 3) && (std::string_view(argv[1]) == "--native-window-messages" ||
                                     std::string_view(argv[1]) == "--native-task-loop")) {
        const std::string_view backend = argc == 3 ? argv[2] : "";
        XOS::UI::Require(
            backend.empty() || backend == "x11" || backend == "wayland",
            "select the default, X11 or Wayland backend");
        const auto kind = backend == "x11"       ? XOS::UI::BackendKind::X11
                          : backend == "wayland" ? XOS::UI::BackendKind::WAYLAND
                                                 : XOS::UI::BackendKind::AUTOMATIC;
        if (std::string_view(argv[1]) == "--native-task-loop") {
            XOS::UI::CheckNativeTaskLoop(kind);
            std::cout << "Native Common task loop checks passed\n";
        } else {
            XOS::UI::CheckNativeWindowMessages(kind);
            std::cout << "Native window message checks passed\n";
        }
        return 0;
    }
    XOS::UI::CheckWindowMessages();
    XOS::UI::CheckBuilder();
    XOS::UI::CheckFeedbackAndNavigation();
    XOS::UI::CheckChoiceInput();
    XOS::UI::CheckUnavailableWebView();
    XOS::UI::CheckSceneWebResize();
    XOS::UI::CheckWaylandKeyRepeatSchedule();
    XOS::UI::CheckDisplayClock();
    XOS::UI::CheckWaylandFrameTimestamp();
    XOS::UI::CheckElementTransforms();
    XOS::UI::CheckPointerRouteSnapshot();
    XOS::UI::CheckPointerDefaultActionLifetime();
    const auto stacking = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1024, 1024));
    XOS::UI::Require(static_cast<bool>(stacking), "allocate raster surface for sibling stacking");
    XOS::UI::CheckElementStacking(*stacking);
    XOS::UI::CheckElementStates(*stacking);
    XOS::UI::CheckCustomComponent();
    XOS::UI::CheckThemeAppearance();
    XOS::UI::CheckBoxShadows();
    XOS::UI::CheckFileDropRouting();
    XOS::UI::CheckPhysicalBorder();
    XOS::UI::CheckLiveThemeSession();
    XOS::UI::CheckSemanticNotifications();
    XOS::UI::CheckBorderlessButtons();
    XOS::UI::CheckBorderlessInput();
    XOS::UI::CheckProgressBarOutline();
    XOS::UI::CheckEditorOutline();
    XOS::UI::CheckButtonAppearance();
    XOS::UI::CheckDrawingMutation();
    XOS::UI::CheckList();
    XOS::UI::CheckUniformListPrefixRemoval();
    XOS::UI::Require(XOS::UI::CheckListHeightIndex(), "validate batch height index boundaries");
    XOS::UI::CheckSizedList();
    XOS::UI::CheckSizedListUpdates();
    XOS::UI::CheckListViewportPainting();
    XOS::UI::CheckTreeInteraction();
    XOS::UI::CheckTreeMultiInteraction();
    XOS::UI::Require(XOS::UI::CheckTreeView(), "virtualize and edit a million tree nodes");
    XOS::UI::CheckLabelLinks();
    XOS::UI::CheckAccessibilityUpdates();
    XOS::UI::CheckRuntimeDisplayScale();
    XOS::UI::CheckGeometryDuringSurfaceAllocation();
    XOS::UI::CheckMeasuredList();
    XOS::UI::CheckLayoutDirtiness();
    XOS::UI::CheckYogaFlexLines();
    XOS::UI::CheckYogaStyleEdges();
    XOS::UI::CheckYogaPixelRounding();
    XOS::UI::CheckTileCache();
    {
        const auto canvas = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(64, 48));
        XOS::UI::Require(static_cast<bool>(canvas), "create a raster CanvasView test target");
        XOS::UI::CheckCanvasLayer(*canvas->getCanvas());
        XOS::UI::CheckCanvasBoard(*canvas->getCanvas());
    }
    XOS::UI::CheckCanvasMetrics();
    XOS::UI::Require(XOS::UI::CheckCharts(nullptr), "paint and pick raster charts");
    XOS::UI::CheckChartsInteraction();
    XOS::UI::Require(XOS::UI::CheckAssets(), "resolve named and default UI resources");
    XOS::UI::Require(XOS::UI::CheckGifView(nullptr), "decode local and in-memory GIF frames");
    XOS::UI::CheckButtonHoverFromBaseFill();
    XOS::UI::CheckTiledFocusAppearance();
    XOS::UI::CheckIndependentCorners();
    {
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(120, 84));
        XOS::UI::Require(static_cast<bool>(surface), "allocate the raster backdrop test surface");
        XOS::UI::CheckBackdropBlur(*surface->getCanvas());
    }
    XOS::UI::CheckScrollMotion();
#if defined(_WIN32)
    XOS::UI::Require(XOS::UI::CheckWin32WheelPolicy(), "translate Win32 wheel preferences");
#endif
    XOS::UI::CheckFingerScrollInertia();
    XOS::UI::CheckNativeScrollRouting();
    XOS::UI::CheckCursorStyles();
    XOS::UI::CheckLocalizedLayout();
    XOS::UI::CheckAnimationTimeline();
    XOS::UI::CheckViewAnimations();
    XOS::UI::CheckDirectSpringRetargeting();
    XOS::UI::CheckSparseFrameMutation();
    XOS::UI::CheckAnimationInterface();
    XOS::UI::CheckAnimationKeyframes();
    XOS::UI::CheckCaptionLayout();
    XOS::UI::CheckCaptionArtwork();
    XOS::UI::CheckFrameActions();
    XOS::UI::CheckListReentrancyAndInput();
    XOS::UI::CheckContainers();
    XOS::UI::CheckCompactSlider();
    XOS::UI::CheckComboBox();
    XOS::UI::CheckFocusPreviews();
    XOS::UI::CheckAccessibleMedia();
    XOS::UI::CheckAccessibleRanges();
    XOS::UI::CheckSwitchThumb();
    XOS::UI::CheckSwitchMotion();
    XOS::UI::CheckPopupMotion();
    XOS::UI::CheckScrollbarPaintStates();
    XOS::UI::CheckCalendars();
    XOS::UI::CheckEditableDatePicker();
    XOS::UI::CheckDateRangePicker();
    XOS::UI::CheckAnchoredPopup();
    XOS::UI::CheckStackedView();
    XOS::UI::CheckCarousel();
    XOS::UI::CheckLargeCarousel();
    XOS::UI::CheckSplitView();
    XOS::UI::CheckSpinBox();
    XOS::UI::CheckAssetsAndEditing();
    XOS::UI::CheckEditorWordCommands();
    XOS::UI::CheckEditorHistory();
    XOS::UI::CheckDebugConsole();
    XOS::UI::CheckSublimeEditor();
    XOS::UI::CheckSublimeEditorScrollbar();
    XOS::UI::CheckSublimeEditorCpp();
    XOS::UI::CheckSublimeEditorThemePackage();
    XOS::UI::CheckVisibleTextSelection();
    XOS::UI::CheckTextBlockPreedit();
    XOS::UI::CheckOversizedTextBlockPreedit();
    XOS::UI::CheckLargeEditorGraphemes();
    XOS::UI::CheckTextBlockHardLineEdits();
    XOS::UI::CheckTextBlockVisualLines();
    XOS::UI::CheckAccessibleTextGeometry();
    XOS::UI::CheckIndexedParagraphPainting();
    XOS::UI::CheckEmojiCaret();
    XOS::UI::CheckImmediateCandidateGeometry();
    XOS::UI::CheckEditorVerticalAlignment();
    XOS::UI::CheckSingleLineVerticalAlignment();
    XOS::UI::CheckSingleLineCaretAlignment();
    XOS::UI::CheckReentrantFocus();
    XOS::UI::CheckByteAddressedIme();
    XOS::UI::CheckRichText();
    XOS::UI::CheckFilePicker();
    XOS::UI::CheckColorPicker();
    XOS::UI::CheckColorPickerEditing();
    XOS::UI::CheckLocalizedColorPicker();
    XOS::UI::CheckRichEditor();
    XOS::UI::CheckMarkdownComponents();
    XOS::UI::CheckMarkdownThemePackages();
    XOS::UI::CheckRichParagraphFormats();
    XOS::UI::CheckRichTextBlockLayout();
    XOS::UI::CheckRichTextBlockEdits();
    XOS::UI::CheckClipboardAndDragging();
    XOS::UI::CheckEditorContextMenu();
    XOS::UI::CheckClosePolicy();
    if (argc > 1) {
        const std::string_view mode(argv[1]);
        if (mode == "--native" || mode == "--native-x11" || mode == "--native-wayland") {
            const auto kind = mode == "--native-x11"       ? XOS::UI::BackendKind::X11
                              : mode == "--native-wayland" ? XOS::UI::BackendKind::WAYLAND
                                                           : XOS::UI::BackendKind::AUTOMATIC;
            XOS::UI::CheckNative(kind);
        }
    }
    std::cout << "UI checks passed\n";
    return 0;
}
