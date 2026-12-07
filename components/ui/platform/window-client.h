/**
 * @file window-client.h
 * @brief Receives native window callbacks on the UI thread.
 */

#ifndef NXR_UI_PLATFORM_WINDOW_CLIENT_H
#define NXR_UI_PLATFORM_WINDOW_CLIENT_H

#include "accessibility-hit.h"
#include "accessibility-node.h"
#include "text-input-state.h"

#include "include/core/SkPoint.h"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class SkCanvas;

namespace XOS::UI {

class Element;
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
     * @brief Dispatch a primary-pointer action to this client.
     * @param event Input in window coordinates.
     */
    virtual void OnPointer(PointerEvent event) = 0;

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
        const Element& element, AccessibilityQuery query) const {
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
    [[nodiscard]] virtual std::optional<std::u16string> GetAccessibilityTextRange(
        const Element& element, std::size_t first, std::size_t count) const {
        static_cast<void>(element);
        static_cast<void>(first);
        static_cast<void>(count);
        return {};
    }

    /**
     * @brief Read one row belonging to a live semantic list.
     * @param list Owning element previously exposed to the adapter.
     * @param row Logical row handle from its list descriptor.
     * @return Row properties, or empty for a stale handle.
     */
    [[nodiscard]] virtual std::optional<AccessibilityNode> GetAccessibilityRow(
        const Element& list, AccessibilityRowId row) const {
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
        Element& list, AccessibilityRowId row, AccessibilityAction action) {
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
        Element& element, AccessibilityAction action, std::u16string_view text) {
        static_cast<void>(element);
        static_cast<void>(action);
        static_cast<void>(text);
        return false;
    }
};

}

#endif
