/**
 * @file view.cc
 * @brief Implements common View layout.
 */

#include "view.h"

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Set the rectangle in parent-local logical pixels. Child content is clipped to it.
 * @param bounds Parent-local rectangle in logical pixels.
 */
void View::SetBounds(Rect bounds) {
    if (!bounds.IsValid()) {
        throw std::invalid_argument("View bounds must be finite with nonnegative dimensions");
    }
    bounds_ = bounds;
}

}  // namespace XOS::Nerion
