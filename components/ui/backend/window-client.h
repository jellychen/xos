/**
 * @file window-client.h
 * @brief Receives native window callbacks on the UI thread.
 */

#ifndef NXR_UI_BACKEND_WINDOW_CLIENT_H
#define NXR_UI_BACKEND_WINDOW_CLIENT_H

#include "accessibility-hit.h"
#include "accessibility-node.h"
#include "accessibility-text-line.h"
#include "file-drop-event.h"
#include "text-input-state.h"

#include "include/core/SkPoint.h"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class SkCanvas;

namespace XOS::UI {

class Element;
struct KeyEvent;
struct PointerEvent;
struct TextInputEvent;
struct WindowMetrics;

/**
 * @brief Handles drawing and input for one window through a weak registration.
 */
class WindowClient {
public:

    /**
     * @brief Release a client instance.
     */
    virtual ~WindowClient() = default;

    /**
     * @brief Change a live slider without moving keyboard focus.
     * @return True if the change to accessibility range value was accepted.
     */
    virtual bool SetAccessibilityRangeValue(Element&, double) {
        return false;
    }

    /**
     * @brief Release reconstructible raster caches while the window is not in use.
     */
    virtual void OnReleaseTileCaches() noexcept {
    }

    /**
     * @brief Detach native child content before the owning window is destroyed.
     */
    virtual void OnWindowClosing() noexcept {
    }

    /**
     * @brief Draw the current frame.
     * @param canvas Borrowed Skia canvas in logical pixels, valid for this call.
     * @param metrics Current drawable dimensions and scale.
     */
    virtual void Draw(SkCanvas& canvas, WindowMetrics metrics) = 0;

    /**
     * @brief Check whether a native keyboard focus change needs a client frame.
     * @return True by default for clients with focus-dependent drawing or native child updates.
     */
    [[nodiscard]] virtual bool NeedsPaintOnKeyboardFocusChange() const noexcept {
        return true;
    }

    /**
     * @brief Whether moving an unchanged client requires updating screen-relative content.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] virtual bool NeedsPaintOnWindowMove() const noexcept {
        return true;
    }

    /**
     * @brief Invalidate retained focus drawing after native activation or modal input changes.
     */
    virtual void OnWindowKeyboardActivityChanged() noexcept {
    }

    /**
     * @brief Dispatch a primary-pointer action to this client.
     * @param event Input in window coordinates.
     */
    virtual void OnPointer(PointerEvent event) = 0;

    /**
     * @brief Query opt-in right and middle button dragging before dispatch.
     * @param position Logical client point.
     * @return True only for a receiver that accepts auxiliary pointer capture.
     */
    [[nodiscard]] virtual bool CanStartAuxiliaryDrag(SkPoint position) const {
        static_cast<void>(position);
        return false;
    }

    /**
     * @brief Check whether a drag can land on an opted-in component at a window point.
     * @param position Client position in logical pixels.
     * @return True for a valid target.
     */
    [[nodiscard]] virtual bool CanDropFiles(SkPoint position) const {
        static_cast<void>(position);
        return false;
    }

    /**
     * @brief Deliver a completed native drop of local paths.
     * @param event Owned paths and their client position.
     * @return True when the target received the drop.
     */
    virtual bool OnFileDrop(FileDropEvent event) {
        static_cast<void>(event);
        return false;
    }

    /**
     * @brief Forget the last hover position while preserving an active pointer grab.
     */
    virtual void OnPointerLeave() {
    }

    /**
     * @brief Inspect the current client layout without dispatching input.
     * @param position Logical client point.
     * @return Shared deepest component at the point, or empty for clients without a tree.
     */
    [[nodiscard]] virtual std::shared_ptr<Element> PickElement(SkPoint position) const {
        static_cast<void>(position);
        return {};
    }

    /**
     * @brief Dispatch an input method event or keyboard command.
     * @param event Portable text event.
     * @return True if the client consumed it.
     */
    virtual bool OnTextInput(const TextInputEvent& event) {
        static_cast<void>(event);
        return false;
    }

    /**
     * @brief Offer a key to the active component before applying desktop editing commands.
     * @param event Borrowed native key identity.
     * @return True when the component handled the key.
     */
    virtual bool OnKeyInput(const KeyEvent& event) {
        static_cast<void>(event);
        return false;
    }

    /**
     * @brief Retire temporary composition when the native input session ends.
     */
    virtual void CancelTextComposition() noexcept {
    }

    /**
     * @brief Get the currently focused native text context.
     * @return Current editing context or a disabled snapshot.
     */
    [[nodiscard]] virtual TextInputState GetTextInputState() const {
        return {};
    }

    /**
     * @brief Ask for the parts of the input context required by a native operation.
     * @param query Requested text and candidate geometry.
     * @return Editing context. Clients with only a full-state provider may return it.
     */
    [[nodiscard]] virtual TextInputState QueryTextInputState(TextInputQuery query) const {
        static_cast<void>(query);
        return GetTextInputState();
    }

    /**
     * @brief Enumerate visible semantic controls on demand.
     * @return Strong references for the duration of enumeration by the native adapter.
     */
    [[nodiscard]] virtual std::vector<std::shared_ptr<Element>> GetAccessibleElements() const {
        return {};
    }

    /**
     * @brief Locate a semantic element without enumerating unrelated controls.
     * @param position Logical client point.
     * @return Accessible element and optional logical row, or an empty hit.
     */
    [[nodiscard]] virtual AccessibilityHit HitTestAccessibility(SkPoint position) const {
        const auto elements = GetAccessibleElements();
        for (auto it = elements.rbegin(); it != elements.rend(); ++it) {
            if (const auto node = QueryAccessibilityNode(**it, AccessibilityQuery::METADATA);
                node && node->bounds_.contains(position.x(), position.y())) {
                return {.element_ = *it};
            }
        }
        return {};
    }

    /**
     * @brief Resolve current semantic properties of a previously identified control.
     * @param element Borrowed candidate element.
     * @return Current node, or empty for a stale or nonsemantic candidate.
     */
    [[nodiscard]] virtual std::optional<AccessibilityNode> GetAccessibilityNode(
        const Element& element) const {
        static_cast<void>(element);
        return {};
    }

    /**
     * @brief Read current semantics with the requested editable-text serialization scope.
     * @param element Borrowed candidate element.
     * @param query Properties needed by the adapter.
     * @return Live properties. Clients with only a full provider may return all properties.
     */
    [[nodiscard]] virtual std::optional<AccessibilityNode> QueryAccessibilityNode(
        const Element&     element,
        AccessibilityQuery query) const {
        static_cast<void>(query);
        return GetAccessibilityNode(element);
    }

    /**
     * @brief Fetch part of a public editor's committed value.
     * @param element Borrowed candidate editor.
     * @param first First UTF-16 code unit to read.
     * @param count UTF-16 length of the requested span.
     * @return Owned text, or no value if the range or control is unavailable.
     */
    [[nodiscard]] virtual std::optional<std::u16string>
    GetAccessibilityTextRange(const Element& element, std::size_t first, std::size_t count) const {
        static_cast<void>(element);
        static_cast<void>(first);
        static_cast<void>(count);
        return {};
    }

    /**
     * @brief Locate a range of public committed text in the visible client area.
     * @param element Borrowed candidate editor.
     * @param first First UTF-16 code unit in the range.
     * @param count UTF-16 length, or zero for an insertion point.
     * @return Window-local logical bounds, or no value for an unavailable range.
     */
    [[nodiscard]] virtual std::optional<SkRect>
    GetAccessibilityTextBounds(const Element& element, std::size_t first, std::size_t count) const {
        static_cast<void>(element);
        static_cast<void>(first);
        static_cast<void>(count);
        return {};
    }

    /**
     * @brief Locate a visual line using the editor's current wrapping.
     * @param element Borrowed candidate editor.
     * @param query Whether to resolve a line number or a UTF-16 offset.
     * @param position Zero-based value for the requested query.
     * @return Visual line with its committed text range when available.
     */
    [[nodiscard]] virtual std::optional<AccessibilityTextLine> GetAccessibilityTextLine(
        const Element&             element,
        AccessibilityTextLineQuery query,
        std::size_t                position) const {
        static_cast<void>(element);
        static_cast<void>(query);
        static_cast<void>(position);
        return {};
    }

    /**
     * @brief Set a live public editor's selection.
     * @param element Borrowed candidate editor.
     * @param first First UTF-16 code unit in the requested selection.
     * @param count UTF-16 selection length.
     * @return True when the selection was accepted.
     */
    virtual bool
    SetAccessibilityTextSelection(Element& element, std::size_t first, std::size_t count) {
        static_cast<void>(element);
        static_cast<void>(first);
        static_cast<void>(count);
        return false;
    }

    /**
     * @brief Read one row belonging to a live semantic list.
     * @param list Owning element previously exposed to the adapter.
     * @param row Logical row handle from its list descriptor.
     * @return Row properties, or empty for a stale handle.
     */
    [[nodiscard]] virtual std::optional<AccessibilityNode> GetAccessibilityRow(
        const Element&     list,
        AccessibilityRowId row) const {
        static_cast<void>(list);
        static_cast<void>(row);
        return {};
    }

    /**
     * @brief Dispatch an action to the live model behind a semantic list.
     * @param list Owning element previously exposed to the adapter.
     * @param row Logical row handle from its list descriptor.
     * @param action Requested action.
     * @return True when the logical row handled the action.
     */
    virtual bool PerformAccessibilityRowAction(
        Element&            list,
        AccessibilityRowId  row,
        AccessibilityAction action) {
        static_cast<void>(list);
        static_cast<void>(row);
        static_cast<void>(action);
        return false;
    }

    /**
     * @brief Identify the currently focused semantic control.
     * @return Shared focused control, or empty without accessible keyboard focus.
     */
    [[nodiscard]] virtual std::shared_ptr<Element> GetAccessibleFocus() const {
        return {};
    }

    /**
     * @brief Perform a user-requested action on a live semantic control.
     * @param element Control named by the native accessibility adapter.
     * @param action Requested action.
     * @param text Replacement text for SET_TEXT.
     * @return True when the control handled the action.
     */
    virtual bool PerformAccessibilityAction(
        Element&            element,
        AccessibilityAction action,
        std::u16string_view text) {
        static_cast<void>(element);
        static_cast<void>(action);
        static_cast<void>(text);
        return false;
    }
};

}

#endif
