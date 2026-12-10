/**
 * @file view.cc
 * @brief Implements common View layout.
 */

#include "view.h"
#include "view-group.h"

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Transfer the identity and layout of a detached View value.
 * @param other Detached source View.
 */
View::View(View&& other) {
    *this = std::move(other);
}

/**
 * @brief Move a detached View without changing any parent links.
 * @param other Detached source View.
 * @return This instance after its previous state has been replaced.
 */
View& View::operator=(View&& other) {
    if (this == &other) {
        return *this;
    }
    if (parent_ || other.parent_) {
        throw std::invalid_argument("Reparent attached Views through their ViewGroup");
    }
    post_effects_enabled_ = other.post_effects_enabled_;
    visible_              = other.visible_;
    user_data_            = std::move(other.user_data_);
    backing_key_          = std::move(other.backing_key_);
    bounds_               = other.bounds_;
    filters_              = std::move(other.filters_);
    effects_              = std::move(other.effects_);
    return *this;
}

/**
 * @brief Test containment without opening or repainting any View.
 * @param view Candidate View.
 * @return True when it belongs to this subtree or is the subtree itself.
 */
bool View::Contains(const View& view) const noexcept {
    for (auto* ancestor = &view; ancestor; ancestor = ancestor->parent_) {
        if (ancestor == this) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Detach this View through its current group when present.
 */
void View::Remove() noexcept {
    if (auto* group = dynamic_cast<ViewGroup*>(parent_)) {
        group->Remove(*this);
    }
}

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
