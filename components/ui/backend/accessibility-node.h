/**
 * @file accessibility-node.h
 * @brief Describes Skia-drawn controls to native accessibility adapters.
 */

#ifndef NXR_UI_BACKEND_ACCESSIBILITY_NODE_H
#define NXR_UI_BACKEND_ACCESSIBILITY_NODE_H

#include "accessibility-list.h"
#include "accessibility-row-id.h"
#include "accessibility-text.h"

#include "include/core/SkRect.h"

#include <optional>
#include <string>
#include <variant>

namespace XOS::UI {

/**
 * @brief Scope of an accessibility snapshot.
 */
enum class AccessibilityQuery {
    /**
     * @brief Fetch geometry, roles and control state without serialized editable text.
     */
    METADATA,

    /**
     * @brief Include the public editable text value if present.
     */
    FULL,
};

/**
 * @brief Semantic roles independent of the native accessibility API.
 */
enum class AccessibilityRole {
    /**
     * @brief A decorative or layout-only view with no independent semantic node.
     */
    NONE,

    /**
     * @brief Non-editable text.
     */
    LABEL,

    /**
     * @brief A control with a press action.
     */
    BUTTON,

    /**
     * @brief An independent checked or unchecked control.
     */
    CHECK_BOX,

    /**
     * @brief One choice within a mutually exclusive group.
     */
    RADIO_BUTTON,

    /**
     * @brief A single-line text editor.
     */
    TEXT_FIELD,

    /**
     * @brief A text editor that accepts line breaks.
     */
    TEXT_AREA,

    /**
     * @brief A private editor whose contents are never sent to the native adapter.
     */
    PASSWORD_FIELD,

    /**
     * @brief Container exposing a logical list independently of its render tree.
     */
    LIST,

    /**
     * @brief A logical list row, whether or not a row view is currently realized.
     */
    ROW,

    /**
     * @brief A hyperlink that can open an external destination.
     */
    LINK,

    /**
     * @brief An adjustable normalized value.
     */
    SLIDER,

    /**
     * @brief A read-only normalized completion value.
     */
    PROGRESS_BAR,

    /**
     * @brief A non-editable choice with an expandable list.
     */
    COMBO_BOX,

    /**
     * @brief A named image. Decorative images are omitted.
     */
    IMAGE,

    /**
     * @brief A standalone named scrollbar with a normalized position.
     */
    SCROLL_BAR,
};

/**
 * @brief Check whether the target is editable range.
 * @param role Semantic role exposed to the platform.
 * @return True for an editable numeric range.
 */
constexpr bool IsEditableRange(AccessibilityRole role) noexcept {
    return role == AccessibilityRole::SLIDER || role == AccessibilityRole::SCROLL_BAR;
}

/**
 * @brief User actions offered by a native accessibility client.
 */
enum class AccessibilityAction {
    /**
     * @brief Invoke the control's existing semantic activation handler.
     */
    PRESS,

    /**
     * @brief Move logical keyboard focus to this control.
     */
    FOCUS,

    /**
     * @brief Replace the committed value of a non-private editable text control.
     */
    SET_TEXT,

    /**
     * @brief Bring a logical row into its list's viewport.
     */
    SCROLL_TO_VISIBLE,

    /**
     * @brief Idempotent popup or outline commands. Never commit the highlighted option.
     */
    EXPAND,

    /**
     * @brief Collapse accessibility action for the accessibility node.
     */
    COLLAPSE,
};

/**
 * @brief Current semantic data and geometry for one visible control.
 */
struct AccessibilityNode {
    /**
     * @brief Semantic role selected by the component.
     */
    AccessibilityRole role_ = AccessibilityRole::NONE;

    /**
     * @brief Clipped bounds in logical window coordinates, with a top-left origin.
     */
    SkRect bounds_ = SkRect::MakeEmpty();

    /**
     * @brief Accessible name in UTF-8, distinct from an editor's current value.
     */
    std::string name_;

    /**
     * @brief Optional UTF-8 text, checked state or normalized range value. A password has no value
     * here.
     */
    std::variant<std::monostate, bool, std::string, double> value_;

    /**
     * @brief Whether the control is currently available for interaction.
     */
    bool enabled_ = true;

    /**
     * @brief Whether the control currently owns the window's keyboard focus.
     */
    bool focused_ = false;

    /**
     * @brief Logical children and visible range when this element represents a list.
     */
    std::optional<AccessibilityList> list_;

    /**
     * @brief Whether a logical row has an application activation handler.
     */
    bool row_pressable_ = false;

    /**
     * @brief Length and selection of a public editable value, including an empty value.
     */
    std::optional<AccessibilityText> text_;

    /**
     * @brief Requested serialization scope passed to the component's description hook.
     */
    AccessibilityQuery query_ = AccessibilityQuery::FULL;

    /**
     * @brief Whether the native adapter may move keyboard focus to this control.
     */
    bool focusable_ = false;

    /**
     * @brief Whether a choice list is open or an outline branch is expanded.
     */
    bool expanded_ = false;

    /**
     * @brief Zero for a root, absent for flat rows. Leaf rows carry a level too.
     */
    std::optional<std::uint32_t> row_level_;

    /**
     * @brief Whether assistive technology may request expansion of this row.
     */
    bool row_expandable_ = false;
};

}

#endif
