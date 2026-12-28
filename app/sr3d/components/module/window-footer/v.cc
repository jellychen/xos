/**
 * @file v.cc
 * @brief Align secondary and primary actions along the bottom edge.
 */

#include "v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Align secondary and primary actions along the bottom edge.
 * @param content Child declaration transferred into this container.
 * @return A detached declaration owned by the caller.
 */
Node WindowFooter(Node&& content) {
    return Row(8).Height(58).Background(Tone("#202022", "#fcfcfd")).PaddingHorizontal(20).Children(
        Space(), std::move(content));
}

}
