/**
 * @file appkit-accessibility.h
 * @brief Owns native accessibility objects for a live AppKit drawing view.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_ACCESSIBILITY_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_ACCESSIBILITY_H

#include <memory>

#import <AppKit/AppKit.h>

namespace XOS::UI {
class Element;
class Window;
}

namespace XOS::UI::Detail {

/**
 * @brief Maintains the identity of active Skia controls as seen by the AppKit accessibility tree.
 */
class AppKitAccessibility final {
public:

    /**
     * @brief Enumerate the current synthetic children in reading order.
     * @param window Window whose client supplies accessible elements.
     * @param parent Native view containing the controls.
     * @return Synthetic native children in reading order.
     */
    NSArray* GetChildren(Window& window, NSView* parent);

    /**
     * @brief Find the active synthetic keyboard recipient without enumerating other controls.
     * @param window Window supplying the logical focus.
     * @param parent Native view containing the controls.
     * @return Focused native wrapper, or nil.
     */
    id GetFocus(Window& window, NSView* parent);

    /**
     * @brief Find the topmost synthetic element within the native client area.
     * @param window Window supplying current accessibility geometry.
     * @param parent Native view anchoring the synthetic controls.
     * @param point Logical point in the flipped drawing view.
     * @return Native wrapper for the nearest match, or nil.
     */
    id HitTest(Window& window, NSView* parent, NSPoint point);

private:

    /**
     * @brief Retain or create one native element wrapper.
     * @param window Borrowed window that validates the handle.
     * @param parent Borrowed containing AppKit view.
     * @param element Live element currently exposed by the window.
     * @return Stable wrapper for the element while it remains accessible.
     */
    NSAccessibilityElement*
    GetElement(Window& window, NSView* parent, const std::shared_ptr<Element>& element);

    /**
     * @brief Native wrappers held weakly, keyed by the element address and verified on lookup.
     */
    NSMapTable<NSValue*, NSAccessibilityElement*>* elements_ = nil;
};

}

#endif
