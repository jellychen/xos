/**
 * @file rect.cc
 * @brief Rect for geometry primitives.
 */

#include "rect.h"

namespace XOS::TS::Math {

/**
 * @brief Combines the selected elements into one result.
 * @param rect Rect.
 */
void Rect::Merge(const Rect& rect) {
    x_ = std::min(x_, rect.x_);
    y_ = std::min(y_, rect.y_);
    w_ = std::max(x_ + w_, rect.x_ + rect.w_) - x_;
    h_ = std::max(y_ + h_, rect.y_ + rect.h_) - y_;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param rect Rect.
 */
void Rect::Intersect(const Rect& rect) {
    x_ = std::max(x_, rect.x_);
    y_ = std::max(y_, rect.y_);
    w_ = std::min(x_ + w_, rect.x_ + rect.w_) - x_;
    h_ = std::min(y_ + h_, rect.y_ + rect.h_) - y_;
}

/**
 * @brief Tests the two geometric ranges for overlap.
 * @param rect Rect.
 * @return True if the requested operation succeeds.
 */
bool Rect::Overlap(const Rect& rect) const {
    if (x_ >= rect.x_ + rect.w_ || y_ >= rect.y_ + rect.h_ || x_ + w_ <= rect.x_ ||
        y_ + h_ <= rect.y_) {
        return false;
    }

    return true;
}

}
