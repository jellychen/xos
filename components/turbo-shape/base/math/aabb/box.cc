/**
 * @file box.cc
 * @brief Box for geometry primitives.
 */

#include "box.h"

namespace XOS::TS::Math::AABB {

/**
 * @brief Initializes the box from the supplied parameters.
 * @param min Min.
 * @param max Max.
 */
Box::Box(const glm::vec2& min, const glm::vec2& max) {
    min_ = min;
    max_ = max;
}

/**
 * @brief Constructs the box from an existing instance.
 * @param other Instance to copy or compare.
 */
Box::Box(const Box& other) {
    operator=(other);
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
Box& Box::operator=(const Box& other) {
    if (this == &other) {
        return *this;
    }

    min_ = other.min_;
    max_ = other.max_;
    return *this;
}

/**
 * @brief Tests the two values for equality.
 * @param other Value to compare with this instance.
 * @return True if the compared values are equal.
 */
bool Box::operator==(const Box& other) const {
    if (this == &other) {
        return true;
    }

    return XOS::TS::Math::Equals(min_, other.min_) && XOS::TS::Math::Equals(max_, other.max_);
}

/**
 * @brief Tests whether the two values differ.
 * @param other Value to compare with this instance.
 * @return True if the compared values differ.
 */
bool Box::operator!=(const Box& other) const {
    return !operator==(other);
}

/**
 * @brief Checks whether the box contains no elements.
 * @return True when the active range is empty.
 */
bool Box::Empty() const {
    return min_.x >= max_.x || min_.y >= max_.y;
}

/**
 * @brief Restores the initial state.
 */
void Box::Reset() {
    min_ = {max_value_, max_value_};
    max_ = {min_value_, min_value_};
}

/**
 * @brief Retrieves the min.
 * @return Borrowed min reference, valid while the underlying storage is unchanged.
 */
const glm::vec2& Box::GetMin() const {
    return min_;
}

/**
 * @brief Retrieves the max.
 * @return Borrowed max reference, valid while the underlying storage is unchanged.
 */
const glm::vec2& Box::GetMax() const {
    return max_;
}

/**
 * @brief Stores the supplied box value.
 * @param min Min.
 * @param max Max.
 */
void Box::Set(const glm::vec2& min, const glm::vec2& max) {
    min_ = min;
    max_ = max;
}

/**
 * @brief Extends the current bounds to include the new sample.
 * @param point Point in model coordinates.
 */
void Box::UpdateMinMax(const glm::vec2& point) {
    auto x = point.x;
    auto y = point.y;
    if (x < min_.x) {
        min_.x = x;
    }
    if (x > max_.x) {
        max_.x = x;
    }
    if (y < min_.y) {
        min_.y = y;
    }
    if (y > max_.y) {
        max_.y = y;
    }
}

/**
 * @brief Retrieves the center.
 * @return Center.
 */
glm::vec2 Box::GetCenter() const {
    return glm::vec2(0.5f * (min_.x + max_.x), 0.5f * (min_.y + max_.y));
}

/**
 * @brief Tests membership in the current set or spatial domain.
 * @param point Point in model coordinates.
 * @return True if the specified element is present.
 */
bool Box::Contains(const glm::vec2& point) const {
    if (point.x < min_.x) {
        return false;
    }
    if (point.x > max_.x) {
        return false;
    }
    if (point.y < min_.y) {
        return false;
    }
    if (point.y > max_.y) {
        return false;
    }

    return true;
}

/**
 * @brief Tests membership in the current set or spatial domain.
 * @param box Axis-aligned bounds.
 * @return True if the specified element is present.
 */
bool Box::Contains(const Box& box) const {
    bool isInside = true;

    isInside = isInside && min_.x <= box.min_.x;

    isInside = isInside && min_.y <= box.min_.y;

    isInside = isInside && max_.x >= box.max_.x;

    isInside = isInside && max_.y >= box.max_.y;

    return isInside;
}

/**
 * @brief Combines the selected elements into one result.
 * @param box Axis-aligned bounds.
 */
void Box::Merge(const Box& box) {
    min_.x = std::min(min_.x, box.min_.x);
    min_.y = std::min(min_.y, box.min_.y);
    max_.x = std::max(max_.x, box.max_.x);
    max_.y = std::max(max_.y, box.max_.y);
}

/**
 * @brief Tests whether the two geometric domains overlap.
 * @param box Axis-aligned bounds.
 */
void Box::Intersects(const Box& box) {
    min_ = glm::max(min_, box.min_);
    max_ = glm::min(max_, box.max_);
}

/**
 * @brief Tests the supplied geometry for overlap.
 * @param box Axis-aligned bounds.
 * @return True if the requested operation succeeds.
 */
bool Box::Collision(const Box& box) const {
    if (Empty() || box.Empty()) {
        return false;
    }

    if (max_.x < box.min_.x) {
        return false;
    }
    if (min_.x > box.max_.x) {
        return false;
    }
    if (max_.y < box.min_.y) {
        return false;
    }
    if (min_.y > box.max_.y) {
        return false;
    }

    return false;
}

}
