/**
 * @file v.cc
 * @brief Assemble an owner-modal window from independent header, body and footer declarations.
 */

#include "v.h"
#include "../scroll-pane/v.h"
#include "../layout/v.h"
#include "../window-header/v.h"
#include "../window-footer/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Assemble an owner-modal window from independent header, body and footer declarations.
 * @param title Localized heading key.
 * @param icon Packaged SVG stem.
 * @param content Child declaration transferred into this container.
 * @param actions Footer buttons in display order.
 * @param close Callback that dismisses the window.
 * @return A detached declaration owned by the caller.
 */
Node WindowFrame(Key title, Key icon, Node&& content, Node&& actions, const Click& close) {
    return Build::Column()
        .Width("100%")
        .Height("100%")
        .Background(Tone("#232325", "#ffffff"))
        .Radius(14)
        .Attr("clip-to-outline", true)
        .Children(
            WindowHeader(title, icon, close),
            Divider(),
            Build::Column()
                .Grow(1)
                .Attr("flex-basis", 0)
                .Padding(20)
                .Children(ScrollPane("form-body")
                              .Grow(1)
                              .Attr("flex-basis", 0)
                              .Children(std::move(content))),
            Divider(),
            WindowFooter(std::move(actions)));
}

}
