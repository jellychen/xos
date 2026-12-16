/**
 * @file popup.h
 * @brief Exposes a reusable anchored popup for custom desktop controls.
 */

#ifndef NXR_UI_VIEW_INTERACTION_POPUP_H
#define NXR_UI_VIEW_INTERACTION_POPUP_H

#include "platform/render-mode.h"

#include "include/core/SkSize.h"
#include "include/core/SkPoint.h"

#include <memory>
#include <optional>

namespace XOS::UI {

class Element;
class ElementHost;

/**
 * @brief Presents detached popup content by an anchor in the owning view tree.
 * @details Each host has one transient popup. An outside press dismisses the popup and is
 *          consumed. Escape, Tab and loss of native focus or pointer capture also dismiss it.
 */
class Popup final {
public:

    /**
     * @brief Attach a new popup and choose a viewport-clipped position by the anchor.
     * @param anchor Visible element in the main hosted tree, after its first layout.
     * @param content Detached popup root controlled by the host while open.
     * @param preferredSize Logical size. Zero width uses the anchor width. Height must be positive.
     * @param gap Clearance from the anchor in logical pixels.
     * @return True when the host accepted the popup.
     */
    [[nodiscard]] static bool
    Open(Element& anchor, std::shared_ptr<Element> content, SkSize preferredSize, float gap = 0);

    /**
     * @brief Present pointer-operated menu content in a native nonactivating tool window.
     * @param anchor Visible owner in the main tree, which keeps keyboard focus.
     * @param content Detached popup root.
     * @param preferredSize Logical size. Zero width uses the anchor width.
     * @param origin Optional point in the anchor's local coordinates.
     * @param beside True to place a cascading submenu beside its row.
     * @param renderMode Renderer requested by the new window.
     * @param gap Clearance from the anchor in logical pixels, from zero to 64.
     * @return True when opened. Hosts without a native role use their in-window popup.
     */
    [[nodiscard]] static bool OpenToolWindow(
        Element&                 anchor,
        std::shared_ptr<Element> content,
        SkSize                   preferredSize,
        std::optional<SkPoint>   origin     = {},
        bool                     beside     = false,
        RenderMode               renderMode = RenderMode::CPU,
        float                    gap        = 0);

    /**
     * @brief Fade the contents of an open popup over its stationary panel.
     * @param content Newly attached child at its configured resting opacity.
     */
    static void AnimateContent(Element& content);

    /**
     * @brief Reposition and resize the active popup on the next host frame.
     * @param anchor Owner of the active popup.
     * @param preferredSize Requested logical extent. Zero width follows the anchor.
     * @return True when an owned popup accepted a valid size.
     */
    [[nodiscard]] static bool Resize(const Element& anchor, SkSize preferredSize);

    /**
     * @brief Dismiss the popup if this element currently owns it.
     * @param anchor Element that opened the popup.
     */
    static void Close(const Element& anchor);

    /**
     * @brief Determine whether this element owns the current popup.
     * @param anchor Candidate owner in the main view tree.
     * @return True while the popup belongs to the anchor.
     */
    [[nodiscard]] static bool IsOpen(const Element& anchor) noexcept;

private:

    /**
     * @brief Resolve an anchor's owning host without extending its lifetime.
     * @param anchor Candidate owner in the main view tree.
     * @return Borrowed host, or null for a detached or popup-contained anchor.
     */
    [[nodiscard]] static ElementHost* FindHost(const Element& anchor) noexcept;
};

}

#endif
