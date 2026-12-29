/**
 * @file anchored-popup-state.h
 * @brief Holds a single active popup's view lifetime and viewport geometry.
 */

#ifndef NXR_UI_VIEW_BASE_ANCHORED_POPUP_STATE_H
#define NXR_UI_VIEW_BASE_ANCHORED_POPUP_STATE_H

#include "../../backend/text-input-event.h"
#include "include/core/SkRect.h"
#include "include/core/SkSize.h"

#include <memory>
#include <optional>

namespace XOS::UI {

class Element;
class ElementHost;

namespace Detail {

/**
 * @brief Nonactivating command surfaces keep native focus in the owner.
 */
class PopupCommandTarget {
public:

    /**
     * @brief Release the resources retained by the popup command target instance.
     */
    virtual ~PopupCommandTarget() = default;

    /**
     * @brief Route a keyboard command while focus remains in the popup owner.
     * @param command Command associated with this action.
     * @return True when the popup consumed the command.
     */
    virtual bool HandlePopupCommand(TextCommand command) = 0;
};

/**
 * @brief Temporary second root retained independently of the main layout tree.
 */
struct AnchoredPopupState {
    /**
     * @brief Owner in the main tree, which may be hidden or removed while open.
     */
    std::weak_ptr<Element> anchor_;

    /**
     * @brief Popup content retained until dismissal.
     */
    std::shared_ptr<Element> content_;

    /**
     * @brief Separate native window host when the menu has its own surface.
     */
    std::shared_ptr<ElementHost> native_host_;

    /**
     * @brief Preferred logical popup size before placement and viewport clipping.
     */
    SkSize preferred_size_;

    /**
     * @brief Optional popup origin relative to the anchor's local coordinates.
     */
    std::optional<SkPoint> origin_;

    /**
     * @brief Whether this popup opens laterally beside a menu row.
     */
    bool beside_ = false;

    /**
     * @brief Clearance from either edge along the placement axis in logical pixels.
     */
    float gap_ = 0;

    /**
     * @brief Current clipping and layout rectangle in window coordinates.
     */
    SkRect frame_ = SkRect::MakeEmpty();

    /**
     * @brief Current transform from popup-root parent coordinates to window coordinates.
     */
    SkPoint offset_ = SkPoint::Make(0, 0);

    /**
     * @brief True once the owning native window had keyboard focus while this popup was open.
     */
    bool had_keyboard_focus_ = false;
};

}
}

#endif
