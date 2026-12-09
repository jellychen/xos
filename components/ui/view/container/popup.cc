/**
 * @file popup.cc
 * @brief Routes anchored popups through the viewport and event host that owns the anchor.
 */

#include "popup.h"

#include "view/base/element-host.h"

#include <utility>

namespace XOS::UI {

/**
 * @brief Find the host of the anchor's main tree.
 * @param anchor Candidate owner.
 * @return Borrowed host if the anchor is in the main tree.
 */
ElementHost* Popup::FindHost(const Element& anchor) noexcept {
    auto* root = &anchor;
    while (root->parent_) {
        root = root->parent_;
    }
    auto* host = root->host_;
    return host && host->root_.get() == root ? host : nullptr;
}

/**
 * @brief Present detached content by its anchor in the current window.
 * @param anchor Laid-out view which owns the popup.
 * @param content Detached subtree.
 * @param preferredSize Requested width and height in logical pixels.
 * @return True if accepted by the anchor's host.
 */
bool Popup::Open(Element& anchor, std::shared_ptr<Element> content, SkSize preferredSize) {
    auto* host = FindHost(anchor);
    return host && host->OpenPopup(anchor, std::move(content), preferredSize, false);
}

/**
 * @brief Request a nonactivating native auxiliary window through the anchor's host.
 * @param anchor Main-tree control that retains keyboard focus.
 * @param content Detached content to display in the dropdown.
 * @param preferredSize Requested logical popup extent.
 * @param origin Optional pointer or anchor-local position.
 * @param beside True for a cascading submenu alongside the anchor.
 * @param renderMode Renderer requested by the popup window.
 * @return True if the content was attached.
 */
bool Popup::OpenToolWindow(
    Element&                 anchor,
    std::shared_ptr<Element> content,
    SkSize                   preferredSize,
    std::optional<SkPoint>   origin,
    bool                     beside,
    RenderMode               renderMode) {
    const auto host = FindHost(anchor);
    return host && host->OpenPopup(
                       anchor, std::move(content), preferredSize, true, origin, beside, renderMode);
}

/**
 * @brief Update the preferred size while retaining popup content and focus.
 * @param anchor Current popup owner.
 * @param preferredSize New logical popup extent.
 * @return True when the owning host accepted the size.
 */
bool Popup::Resize(const Element& anchor, SkSize preferredSize) {
    auto* host = FindHost(anchor);
    return host && host->ResizePopup(anchor, preferredSize);
}

/**
 * @brief Dismiss an anchored popup while preserving other owners' popups.
 * @param anchor View which opened the popup.
 */
void Popup::Close(const Element& anchor) {
    if (auto* host = FindHost(anchor); host && host->OwnsPopup(anchor)) {
        host->ClosePopup();
    }
}

/**
 * @brief Check ownership of the active popup.
 * @param anchor Candidate owner.
 * @return True when the popup remains attached to this anchor.
 */
bool Popup::IsOpen(const Element& anchor) noexcept {
    const auto* host = FindHost(anchor);
    return host && host->OwnsPopup(anchor);
}

}
