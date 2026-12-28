/**
 * @file v.cc
 * @brief Pair a label with a value control of independent width.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Pair a label with a value control of independent width.
 * @param key Catalog key or literal text.
 * @param content Child declaration transferred into this container.
 * @return A detached declaration owned by the caller.
 */
Node PropertyCell(Key key, Node&& content) {
    return Row(8).Height(31).Children(
        Label(key, kBodySize, Tone("#c9c9cf", "#3e4754"))
            .Attr("text-overflow", "ellipsis")
            .Grow(1)
            .Attr("flex-basis", 0),
        std::move(content));
}

}
