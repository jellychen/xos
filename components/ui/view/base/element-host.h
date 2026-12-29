/**
 * @file element-host.h
 * @brief Connects a view tree to the native window client.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_HOST_H
#define NXR_UI_VIEW_BASE_ELEMENT_HOST_H

#include "../animation/frame-clock.h"
#include "../../backend/tool-popup-placement.h"
#include "../../backend/window-client.h"
#include "element-draw-timing.h"
#include "element.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace XOS::UI {

class Application;
class ThemeSession;
class Bindings;
class DragDrop;
class WebView;
struct WindowOptions;

namespace Detail {
struct AnchoredPopupState;
}

/**
 * @brief Owns a root view, renders its Yoga layout, and routes window pointer input.
 */
class ElementHost final : public WindowClient, public std::enable_shared_from_this<ElementHost> {
public:

    /**
     * @brief Attach a detached root to a live window.
     * @param window Shared native window.
     * @param root Shared view whose layout and drawing are driven by this host.
     * @return Owned host to keep alive while the UI is attached, or null for invalid input.
     */
    [[nodiscard]] static std::shared_ptr<ElementHost> Attach(
        std::shared_ptr<Window>  window,
        std::shared_ptr<Element> root);

    /**
     * @brief Open a native window and keep the detached view tree alive until it closes.
     * @param app Application which owns the new window.
     * @param options Initial native window settings.
     * @param root Detached view tree to display.
     * @param onClosed Optional notification after native teardown and owner input restoration.
     * @return Shared scene, or null if the root or native window is unavailable.
     * @details Application shutdown releases the scene without invoking the notification.
     */
    [[nodiscard]] static std::shared_ptr<ElementHost> OpenWindow(
        Application&             app,
        const WindowOptions&     options,
        std::shared_ptr<Element> root,
        std::function<void()>    onClosed = {});

    /**
     * @brief Get the native window attached to this scene.
     * @return Shared window, which may already be closed.
     */
    [[nodiscard]] std::shared_ptr<Window> GetWindow() const noexcept;

    /**
     * @brief Get the scene's current root element.
     * @return Shared root element.
     */
    [[nodiscard]] std::shared_ptr<Element> GetRoot() const noexcept;

    /**
     * @brief Retain the theme session used to build this scene.
     * @param theme Session whose live bindings already contain the scene's layout.
     */
    void SetThemeSession(std::shared_ptr<ThemeSession> theme) noexcept;

    /**
     * @brief Access this scene's live theme session, when one is attached.
     * @return Shared theme session, or null for a scene built without one.
     */
    [[nodiscard]] std::shared_ptr<ThemeSession> GetThemeSession() const noexcept;

    /**
     * @brief Look up an ID in the current tree, including its root.
     * @param id Case-sensitive element ID without the XML prefix.
     * @return Shared element, or null when no element currently has that ID.
     */
    [[nodiscard]] std::shared_ptr<Element> Find(std::string_view id) const;

    /**
     * @brief Look up an ID and require the result to have the requested component type.
     * @tparam T Expected component type.
     * @param id Case-sensitive element ID without the XML prefix.
     * @return Shared typed element, or null for a missing or mismatched ID.
     */
    template <typename T>
    [[nodiscard]] std::shared_ptr<T> Find(std::string_view id) const {
        return std::dynamic_pointer_cast<T>(Find(id));
    }

    /**
     * @brief Detach the view tree from native drawing and input.
     */
    ~ElementHost() override;

    /**
     * @brief Request an update to the native window's content.
     */
    void Invalidate() noexcept;

    /**
     * @brief Layout, advance and draw the root in window-local coordinates.
     * @param canvas Borrowed Skia drawing target.
     * @param metrics Native area and scale.
     */
    void Draw(SkCanvas& canvas, WindowMetrics metrics) override;

    /**
     * @brief Enable or disable CPU-side stage timestamps for future draws on the UI thread.
     * @param enabled True to collect timings, false to discard the last sample and stop sampling.
     */
    void SetDrawTimingEnabled(bool enabled) noexcept;

    /**
     * @brief Read the timing of the last completed draw since collection was enabled.
     * @return Borrowed until the next draw or setting change, or null before a complete sample.
     */
    [[nodiscard]] const ElementDrawTiming* GetLastDrawTiming() const noexcept;

    /**
     * @brief Pick the frontmost element at a position in this host's client area.
     * @param position Logical client coordinates from the upper-left corner.
     * @return Shared deepest hit in the latest laid out tree, or empty outside the scene.
     */
    [[nodiscard]] std::shared_ptr<Element> PickElement(SkPoint position) const override;

    /**
     * @brief Route input to the frontmost visible hit and bubble through its ancestors.
     * @param event Pointer event in logical window coordinates.
     */
    void OnPointer(PointerEvent event) override;

    /**
     * @brief Check the frontmost target before starting an auxiliary drag.
     * @param position Logical client point.
     * @return True when no other gesture or popup owns the pointer.
     */
    [[nodiscard]] bool CanStartAuxiliaryDrag(SkPoint position) const override;

    /**
     * @brief Check whether an enabled component opted in at the frontmost hit.
     * @param position Logical window point.
     * @return True when there is an eligible target or ancestor.
     */
    [[nodiscard]] bool CanDropFiles(SkPoint position) const override;

    /**
     * @brief Route file paths through capture, target and bubble on the selected drop zone.
     * @param event Owned file paths and their client point.
     * @return True when delivery was accepted by the target's event route.
     */
    bool OnFileDrop(FileDropEvent event) override;

    /**
     * @brief Discard the pointer position when the cursor leaves the native client area.
     */
    void OnPointerLeave() override;

    /**
     * @brief Replace the current root with a detached view tree.
     * @param root New root, which must have no parent or host.
     * @return True on successful replacement.
     */
    bool SetRoot(std::shared_ptr<Element> root);

    /**
     * @brief Route a keyboard command or composition event to the focused view.
     * @param event Portable edit or command.
     * @return True when the event was handled.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Route a native key to the valid focused component.
     * @param event Key before desktop editing-command translation.
     * @return True if consumed.
     */
    bool OnKeyInput(const KeyEvent& event) override;

    /**
     * @brief Register scene shortcuts for keys left unhandled by the focused control.
     * @param handler Optional callback. Return true to consume the key before text translation.
     */
    void SetShortcutHandler(std::function<bool(const KeyEvent&)> handler);

    /**
     * @brief Commands run only after focused keys and the application shortcut hook decline.
     * @param bindings Bindings for bindings.
     */
    void SetBindings(std::shared_ptr<Bindings> bindings) {
        bindings_ = std::move(bindings);
    }

    /**
     * @brief Cancel a held shortcut when key-up will go to another window.
     * @param handler Optional focus-loss callback.
     */
    void SetShortcutCancelHandler(std::function<void()> handler);

    /**
     * @brief Check for scene content that observes native keyboard focus.
     * @return True when a focused element, popup or browser needs to process the change.
     */
    [[nodiscard]] bool NeedsPaintOnKeyboardFocusChange() const noexcept override;

    /**
     * @brief Only native children, anchored popups and active editors track desktop moves.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool NeedsPaintOnWindowMove() const noexcept override;

    /**
     * @brief Retire cached pixels that depend on the active window's keyboard focus.
     */
    void OnWindowKeyboardActivityChanged() noexcept override;

    /**
     * @brief Check native activation and owner-modal input policy.
     * @return True when this host can receive keyboard input.
     */
    [[nodiscard]] bool HasActiveWindow() const noexcept;

    /**
     * @brief Clear native composition in the focused view without dispatching a user edit.
     */
    void CancelTextComposition() noexcept override;

    /**
     * @brief Describe the focused text editing context in native client coordinates.
     * @return Active or disabled context.
     */
    [[nodiscard]] TextInputState GetTextInputState() const override;

    /**
     * @brief Read the required editor context and translate candidate geometry if requested.
     * @param query Requested text and candidate geometry.
     * @return Current editor snapshot in native client coordinates.
     */
    [[nodiscard]] TextInputState QueryTextInputState(TextInputQuery query) const override;

    /**
     * @brief Collect semantic controls in the visible layout and in-window popup.
     * @return Live controls in their layout order.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Element>> GetAccessibleElements() const override;

    /**
     * @brief Pick the frontmost semantic node, respecting the scene's clips and stacking.
     * @param position Logical window point.
     * @return Accessible element and optional virtual row under that point.
     */
    [[nodiscard]] AccessibilityHit HitTestAccessibility(SkPoint position) const override;

    /**
     * @brief Resolve a visible control's semantic properties and clipped bounds.
     * @param element Candidate previously exposed to native accessibility.
     * @return Current node, or empty after detachment, hiding or clipping.
     */
    [[nodiscard]] std::optional<AccessibilityNode> GetAccessibilityNode(
        const Element& element) const override;

    /**
     * @brief Resolve a visible control without materializing its editable value unless requested.
     * @param element Candidate previously exposed to native accessibility.
     * @param query Properties needed by the adapter.
     * @return Live properties, or no value for a hidden or detached control.
     */
    [[nodiscard]] std::optional<AccessibilityNode> QueryAccessibilityNode(
        const Element&     element,
        AccessibilityQuery query) const override;

    /**
     * @brief Validate the live control before reading a public UTF-16 span.
     * @param element Candidate previously exposed to native accessibility.
     * @param first First UTF-16 code unit to read.
     * @param count UTF-16 length of the span.
     * @return Owned text, or no value for an invalid range or target.
     */
    [[nodiscard]] std::optional<std::u16string> GetAccessibilityTextRange(
        const Element& element,
        std::size_t    first,
        std::size_t    count) const override;

    /**
     * @brief Return current window geometry for a visible committed range.
     * @param element Candidate previously exposed to native accessibility.
     * @param first First UTF-16 code unit in the range.
     * @param count UTF-16 length, or zero for an insertion point.
     * @return Bounds clipped to the editor and its ancestors.
     */
    [[nodiscard]] std::optional<SkRect> GetAccessibilityTextBounds(
        const Element& element,
        std::size_t    first,
        std::size_t    count) const override;

    /**
     * @brief Query the actual wrapped lines of a live public editor.
     * @param element Candidate previously exposed to native accessibility.
     * @param query Whether to resolve a line number or a UTF-16 offset.
     * @param position Zero-based value for the requested query.
     * @return Current line with its committed text range when available.
     */
    [[nodiscard]] std::optional<AccessibilityTextLine> GetAccessibilityTextLine(
        const Element&             element,
        AccessibilityTextLineQuery query,
        std::size_t                position) const override;

    /**
     * @brief Set a validated selection in an enabled editor.
     * @param element Candidate previously exposed to native accessibility.
     * @param first First UTF-16 code unit in the selection.
     * @param count UTF-16 selection length.
     * @return True when the live editor accepted the request.
     */
    bool SetAccessibilityTextSelection(Element& element, std::size_t first, std::size_t count)
        override;

    /**
     * @brief Read a logical row's current attributes and clipped window geometry.
     * @param list Owning accessible element.
     * @param row Logical row handle from its list descriptor.
     * @return Row properties, or empty when the identifier is stale.
     */
    [[nodiscard]] std::optional<AccessibilityNode> GetAccessibilityRow(
        const Element&     list,
        AccessibilityRowId row) const override;

    /**
     * @brief Validate the list's ownership and dispatch a row action to its model.
     * @param list Owning accessible element.
     * @param row Logical row handle from its list descriptor.
     * @param action Requested semantic action.
     * @return True when the logical row handles the action.
     */
    bool PerformAccessibilityRowAction(
        Element&            list,
        AccessibilityRowId  row,
        AccessibilityAction action) override;

    /**
     * @brief Apply to subsequent tooltip activations. Zero shows on the next paint.
     * @param delay Delay for tooltip delay.
     */
    void SetTooltipDelay(std::chrono::milliseconds delay) noexcept;

    /**
     * @brief Check whether the element host is tooltip visible.
     * @return True when the element host is tooltip visible.
     */
    [[nodiscard]] bool IsTooltipVisible() const noexcept {
        return tooltip_visible_;
    }

    /**
     * @brief Logical keyboard target, including while the native window is inactive.
     * @return Shared element, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<Element> GetFocusedElement() const noexcept {
        return focused_.lock();
    }

    /**
     * @brief Find the live control with native keyboard focus.
     * @return Shared element, or empty for inaccessible or missing focus.
     */
    [[nodiscard]] std::shared_ptr<Element> GetAccessibleFocus() const override;

    /**
     * @brief Dispatch focus, activation or an edit to a validated control.
     * @param element Element selected by the platform adapter.
     * @param action Requested accessibility action.
     * @param text UTF-16 replacement for SET_TEXT.
     * @return True when the control handled the action.
     */
    bool PerformAccessibilityAction(
        Element&            element,
        AccessibilityAction action,
        std::u16string_view text) override;

    /**
     * @brief Update the accessibility range value.
     * @param element Element receiving the operation.
     * @param value Accessibility range value to apply.
     * @return True if the change to accessibility range value was accepted.
     */
    bool SetAccessibilityRangeValue(Element& element, double value) override;

private:

    /**
     * @brief Dispatch-local retained path with inline storage for shallow trees.
     */
    class InputPath;

    /**
     * @brief Identifies which source can continue the current scroll sequence.
     */
    enum class ScrollSequence {
        /**
         * @brief There is no active receiver.
         */
        NONE,

        /**
         * @brief A wheel or another source without gesture phases owns the receiver.
         */
        DIRECT,

        /**
         * @brief A client-managed finger gesture can still receive its release.
         */
        FINGER,

        /**
         * @brief A system-managed gesture has begun and may deliver momentum.
         */
        NATIVE,
    };

    /**
     * @brief Select which elements can terminate a geometric hit test.
     */
    enum class HitTestMode {
        /**
         * @brief Input hit test mode for the element host.
         */
        INPUT,

        /**
         * @brief Inspection hit test mode for the element host.
         */
        INSPECTION,

        /**
         * @brief Accessibility hit test mode for the element host.
         */
        ACCESSIBILITY
    };

    friend class Element;
    friend class ElementGroup;
    friend class DragDrop;
    friend class Popup;
    friend class WebView;

    /**
     * @brief Borrow the live application backing this host.
     * @return Application while the window is open, or null for a standalone host.
     */
    [[nodiscard]] Application* GetApplication() const noexcept;

    /**
     * @brief Request a native notification after committing a changed semantic tree.
     */
    void InvalidateAccessibilityTree() noexcept;

    /**
     * @brief Register an actual native browser without traversing ordinary scene elements.
     * @param browser Visible element entering this host.
     */
    void TrackWebView(const std::shared_ptr<WebView>& browser);

    /**
     * @brief Move native browser children after the final layout for this frame.
     * @param canvas Bound window canvas, before recording scene tiles.
     * @param scale Window device scale.
     */
    void SynchronizeWebViews(SkCanvas& canvas, float scale);

    /**
     * @brief Remove native browsers before the native parent disappears.
     */
    void OnWindowClosing() noexcept override;

    /**
     * @brief Release backing storage held by this view during a cache purge.
     */
    void OnReleaseTileCaches() noexcept override;

    /**
     * @brief Attach a detached popup root in this window.
     * @param anchor Visible owner in the main tree.
     * @param content Detached popup root.
     * @param preferredSize Requested logical size before clipping to the viewport.
     * @param useToolWindow Whether the content can use a nonactivating native window.
     * @param origin Optional top-left request anchored to a local logical point.
     * @param beside True to place a native submenu alongside the anchor.
     * @param renderMode Renderer requested when the popup has its own window.
     * @param gap Clear distance between the popup and anchor in logical pixels.
     * @return True once the popup has valid placement.
     */
    bool OpenPopup(
        Element&                 anchor,
        std::shared_ptr<Element> content,
        SkSize                   preferredSize,
        bool                     useToolWindow,
        std::optional<SkPoint>   origin     = {},
        bool                     beside     = false,
        RenderMode               renderMode = RenderMode::CPU,
        float                    gap        = 0);

    /**
     * @brief Route a context-menu request without entering the primary press or drag path.
     * @param event Pointer event in window coordinates.
     */
    void DispatchContextMenu(PointerEvent event);

    /**
     * @brief Schedule new placement for the same attached popup.
     * @param anchor Current popup owner.
     * @param preferredSize New requested extent in logical pixels.
     * @return True when a valid resize was accepted.
     */
    bool ResizePopup(const Element& anchor, SkSize preferredSize);

    /**
     * @brief Detach the popup, cancel its capture and restore focus when appropriate.
     * @param restoreFocus True to restore focus to the anchor from within the popup.
     */
    void ClosePopup(bool restoreFocus = true);

    /**
     * @brief Check the active popup's owner.
     * @param anchor View in the main tree.
     * @return True when this view owns the popup.
     */
    [[nodiscard]] bool OwnsPopup(const Element& anchor) const noexcept;

    /**
     * @brief Find the visible portion of the anchor after ancestor clipping.
     * @param anchor Candidate owner.
     * @param nativeBounds Optional output for a positive axis-aligned native viewport.
     * @return Window-local visible bounds or no value when the anchor is outside the view.
     */
    [[nodiscard]] std::optional<SkRect> GetVisibleAnchor(
        const Element& anchor,
        SkRect*        nativeBounds = nullptr) const noexcept;

    /**
     * @brief Describe native menu geometry after laying out the main tree.
     * @param popup Currently opening or visible popup.
     * @return Placement in the owning client area, or no placement after anchor removal.
     */
    [[nodiscard]] std::optional<ToolPopupPlacement> GetToolPopupPlacement(
        const Detail::AnchoredPopupState& popup) const noexcept;

    /**
     * @brief Fit popup geometry beside the current visible anchor.
     * @param popup Popup to place.
     * @return True when the popup has room for content.
     */
    bool PlacePopup(Detail::AnchoredPopupState& popup) const noexcept;

    /**
     * @brief Layout, animate and paint the attached popup above the main tree.
     * @param canvas Borrowed logical window canvas.
     * @param timestamp Frame time shared with the main tree.
     * @return True when popup animation requests another frame.
     */
    bool DrawPopup(SkCanvas& canvas, Window::Clock::time_point timestamp);

    /**
     * @brief Hit test the transient popup before the main tree.
     * @param point Logical position in the window.
     * @param path Optional retained view path with the hit target last.
     * @param mode Selection rule for candidate elements.
     * @return Borrowed target, or null if neither root contains the point.
     */
    Element* HitWindow(
        SkPoint     point,
        InputPath*  path = nullptr,
        HitTestMode mode = HitTestMode::INPUT) const;

    /**
     * @brief Select the nearest opted-in ancestor of the frontmost input hit.
     * @param point Logical client position.
     * @return Borrowed enabled drop destination, or null.
     */
    [[nodiscard]] Element* FindFileDropTarget(SkPoint point) const;

    /**
     * @brief Check a logical point against the current client layout dimensions.
     * @param point Logical window point.
     * @return True when the current client area contains the point.
     */
    [[nodiscard]] bool ContainsClientPoint(SkPoint point) const noexcept;

    /**
     * @brief Verify that a view is detached and eligible to be hosted.
     * @param root Candidate view, or null.
     * @return True when it has neither a parent nor another host.
     */
    [[nodiscard]] static bool IsDetachedRoot(const Element* root) noexcept;

    /**
     * @brief Resolve the current cursor after a property or layout change under the pointer.
     */
    void UpdatePointerCursor();

    /**
     * @brief Apply the nearest explicit cursor or default control cursor in a hit path.
     * @param target Frontmost visible target, or null for the default cursor.
     */
    void UpdatePointerCursor(Element* target);

    /**
     * @brief Update the visual hover flags along the current frontmost hit path.
     * @param target Deepest geometric hit, or null when the pointer leaves the tree.
     */
    void UpdateHoverState(Element* target);

    /**
     * @brief Schedule tooltip display for the current hover target.
     * @param target Destination of the operation.
     * @param keyboard Whether navigation originated from the keyboard.
     */
    void ArmTooltip(Element* target, bool keyboard);

    /**
     * @brief Cancel the pending tooltip and dismiss its visible surface.
     */
    void ClearTooltip() noexcept;

    /**
     * @brief Paint the current tooltip in the host overlay.
     * @param canvas Canvas borrowed for the drawing operation.
     */
    void DrawTooltip(SkCanvas& canvas);

    /**
     * @brief Pointer or focus location used for tooltip placement.
     */
    std::weak_ptr<Element> tooltip_anchor_;

    /**
     * @brief Text element used to paint the active tooltip.
     */
    std::shared_ptr<Element> tooltip_label_;

    /**
     * @brief Earliest time at which the pending tooltip can be shown.
     */
    Window::Clock::time_point tooltip_due_{};

    /**
     * @brief Delay before showing a newly requested tooltip.
     */
    std::chrono::milliseconds tooltip_delay_{480};

    /**
     * @brief Whether the tooltip was requested by keyboard focus.
     */
    bool tooltip_keyboard_ = false;

    /**
     * @brief Whether the tooltip participates in overlay painting.
     */
    bool tooltip_visible_ = false;

    /**
     * @brief Stop contact or inertia owned by the selected subtree.
     * @param subtree Scope of cancellation, or null for the whole host.
     */
    void CancelScroll(const Element* subtree = nullptr) noexcept;

    /**
     * @brief Retire pointer defaults and captures within an invalidated input scope.
     * @param subtree Affected branch, or null when the entire input scope changes.
     */
    void RetirePointerInput(const Element* subtree = nullptr);

    /**
     * @brief Cancel pointer and scroll input after a branch is hidden or detached.
     * @param subtree Former input branch, with its descendants still linked.
     */
    void RetireSubtreeInput(const Element& subtree);

    /**
     * @brief Clear scroll, capture, focus and popup ownership when their branch is disabled.
     */
    void RetireDisabledInput();

    /**
     * @brief Request the next paint when a view's deferred update is due.
     * @param due Earliest monotonic time for that paint.
     */
    void InvalidateAt(Window::Clock::time_point due) noexcept;

    /**
     * @brief Check whether the host and native window can route keyboard input to a view.
     * @param view Candidate for keyboard input.
     * @return True if the view is the active recipient.
     */
    [[nodiscard]] bool HasActiveKeyboardFocus(const Element& view) const noexcept;

    /**
     * @brief Stack entry for a pointer dispatch that can call back into the view tree.
     */
    struct InputDispatch {
        /**
         * @brief Original default-action path retained by the enclosing pointer dispatch.
         */
        std::span<const std::shared_ptr<Element>> path_;

        /**
         * @brief Enclosing dispatch when a listener causes nested input.
         */
        InputDispatch* previous_;

        /**
         * @brief True once the captured route can no longer perform its default action.
         */
        bool retired_ = false;
    };

    /**
     * @brief Determine whether a subtree is in use by an input action.
     * @param subtree Candidate reusable content.
     * @return True when this host still references input targets inside the subtree.
     */
    [[nodiscard]] bool HasInputInSubtree(const Element& subtree) const noexcept;

    /**
     * @brief Dispatch capture, target and bubble with a retained path.
     * @param event Dispatch-local event.
     * @param host Optional host used to localize a pointer payload.
     * @param hitPath Complete root-to-target path retained by native hit testing, when available.
     * @param subscribed Subscribed.
     */
    static void DispatchEvent(
        ViewEvent&                                event,
        const ElementHost*                        host       = nullptr,
        std::span<const std::shared_ptr<Element>> hitPath    = {},
        bool                                      subscribed = false);

    /**
     * @brief Change the keyboard recipient and update native IME.
     * @param view Visible hosted component or null to clear focus.
     * @param pointer True when a pointer press selected the view.
     * @return True when focus can change.
     */
    bool SetFocus(std::shared_ptr<Element> view, bool pointer = false);

    /**
     * @brief Route a clipboard command through the native window for the focused editor.
     * @param command Copy, cut or paste.
     * @param view Focused text recipient.
     * @return True if the focused input consumed the command.
     */
    bool HandleClipboard(TextCommand command, const std::shared_ptr<Element>& view);

    /**
     * @brief Move through focusable views in Yoga insertion order.
     * @param backwards True to traverse in reverse order.
     * @return True if the tree contains a focusable view.
     */
    bool FocusNext(bool backwards);

    /**
     * @brief Adopt a selected native window and rooted view tree.
     * @param window Shared target window.
     * @param root Root of the hosted tree.
     */
    ElementHost(std::shared_ptr<Window> window, std::shared_ptr<Element> root);

    /**
     * @brief Return the frontmost visible target using the same clip as painting.
     * @param view Subtree to scan.
     * @param point Pointer in the subtree's parent coordinates.
     * @param path Optional retained path for routing input.
     * @param mode Selection rule for candidate elements.
     * @return Borrowed deepest target or null on a miss.
     */
    static Element*
    Hit(const std::shared_ptr<Element>& view, SkPoint point, InputPath* path, HitTestMode mode);

    /**
     * @brief Resolve the matrix used for this view's rendering and input.
     * @param view Candidate in the current tree.
     * @param requirePresented True to restrict the query to presented content.
     * @return Local-to-window transform when the candidate belongs to this host.
     */
    [[nodiscard]] std::optional<SkMatrix> GetTransformToWindow(
        const Element& view,
        bool           requirePresented = true) const noexcept;

    /**
     * @brief Get the window-space rectangle covered by this presented element.
     * @param element Candidate element to map.
     * @return Transformed bounds, or an empty rectangle for an unavailable element.
     */
    [[nodiscard]] SkRect GetAccessibilityBounds(const Element& element) const noexcept;

    /**
     * @brief Retained native window used for invalidation and frame scheduling.
     */
    std::shared_ptr<Window> window_;

    /**
     * @brief Element tree root retained while the window hosts its UI.
     */
    std::shared_ptr<Element> root_;

    /**
     * @brief Runtime theme retained for the lifetime of an XML scene.
     */
    std::shared_ptr<ThemeSession> theme_session_;

    /**
     * @brief Browser elements registered by their first frame in this window.
     */
    std::vector<std::weak_ptr<WebView>> web_views_;

    /**
     * @brief Current transient popup, retained across possible reentrant callbacks.
     */
    std::shared_ptr<Detail::AnchoredPopupState> popup_;

    /**
     * @brief Logical viewport used for the latest frame and next popup placement.
     */
    SkSize viewport_ = SkSize::Make(0, 0);

    /**
     * @brief Pixel grid of this frame, shared by the root and in-scene popup.
     */
    SkSize layout_scale_ = SkSize::Make(1, 1);

    /**
     * @brief Inherited layout direction for a separate native popup root.
     */
    YGDirection root_direction_ = YGDirectionLTR;

    /**
     * @brief True while layout and animation are preparing a paint for the current root.
     */
    bool preparing_frame_ = false;

    /**
     * @brief View invalidation raised while preparing the current frame.
     */
    bool preparation_invalidated_ = false;

    /**
     * @brief Most recent complete host timing, engaged only during opted-in collection.
     */
    std::optional<ElementDrawTiming> draw_timing_;

    /**
     * @brief Shared sample for the root and popup even when AppKit requests an extra paint.
     */
    Detail::FrameClock frame_clock_;

    /**
     * @brief True when the next release belongs to a discarded primary press.
     */
    bool discard_pointer_release_ = false;

    /**
     * @brief Receiver which consumed the current primary press.
     */
    std::weak_ptr<Element> captured_;

    /**
     * @brief Receiver of the latest accepted scroll, held weakly across frames.
     */
    std::weak_ptr<Element> scroll_target_;

    /**
     * @brief Current scroll sequence, including native contact before its first accepted delta.
     */
    ScrollSequence scroll_sequence_ = ScrollSequence::NONE;

    /**
     * @brief Invalidates an in-flight scroll dispatch when callbacks cancel its sequence.
     */
    std::uint64_t scroll_revision_ = 0;

    /**
     * @brief Current native pointer location for refreshing styles during layout or scrolling.
     */
    std::optional<SkPoint> pointer_position_;

    /**
     * @brief Last hovered path from the deepest element to its root.
     */
    std::vector<std::weak_ptr<Element>> hovered_path_;

    /**
     * @brief Innermost active pointer dispatch, valid only while its path is retained.
     */
    InputDispatch* active_input_ = nullptr;

    /**
     * @brief Latest paste request generation, invalidated by focus transitions.
     */
    std::uint64_t paste_request_ = 0;

    /**
     * @brief Keyboard session generation advanced by focus changes and root replacement.
     */
    std::uint64_t focus_session_ = 0;

    /**
     * @brief Weak keyboard recipient, cleared when detached or hidden.
     */
    std::weak_ptr<Element> focused_;

    /**
     * @brief Optional scene accelerator, retained during dispatch even if the callback is replaced.
     */
    std::shared_ptr<std::function<bool(const KeyEvent&)>> shortcut_handler_;

    /**
     * @brief Registry retained for the lifetime of the hosted tree.
     */
    std::shared_ptr<Bindings> bindings_;

    /**
     * @brief Optional cancellation for held shortcuts only.
     */
    std::shared_ptr<std::function<void()>> shortcut_cancel_;
};

/**
 * @brief Compatibility name for the original window binding type.
 */
using ViewHost = ElementHost;

}

#endif
