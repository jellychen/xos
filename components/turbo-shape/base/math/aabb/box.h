/**
 * @file box.h
 * @brief Box for geometry primitives.
 */

#ifndef TS_BASE_MATH_AABB_BOX_H
#define TS_BASE_MATH_AABB_BOX_H

#include "base/require.h"
#include "base/math/vector.h"

namespace XOS::TS::Math::AABB {

/**
 * @brief Box for geometry.
 */
class Box final {
    /**
     * @brief Maximum value.
     */
    static constexpr float max_value_ = std::numeric_limits<float>::max();

    /**
     * @brief Minimum value.
     */
    static constexpr float min_value_ = std::numeric_limits<float>::lowest();

public:

    /**
     * @brief Initializes the box with its default state.
     */
    Box() = default;

    /**
     * @brief Initializes the box from the supplied parameters.
     * @param min Min.
     * @param max Max.
     */
    Box(const glm::vec2& min, const glm::vec2& max);

    /**
     * @brief Constructs the box from an existing instance.
     * @param other Instance to copy or compare.
     */
    Box(const Box& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Box& operator=(const Box& other);

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Box& other) const;

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Box& other) const;

    /**
     * @brief Checks whether the box contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Retrieves the min.
     * @return Borrowed min reference, valid while the underlying storage is unchanged.
     */
    const glm::vec2& GetMin() const;

    /**
     * @brief Retrieves the max.
     * @return Borrowed max reference, valid while the underlying storage is unchanged.
     */
    const glm::vec2& GetMax() const;

    /**
     * @brief Stores the supplied box value.
     * @param min Min.
     * @param max Max.
     */
    void Set(const glm::vec2& min, const glm::vec2& max);

    /**
     * @brief Increases backing storage for subsequent insertions.
     * @param point Point in model coordinates.
     */
    void Grow(const glm::vec2& point) {
        UpdateMinMax(point);
    }

    /**
     * @brief Extends the current bounds to include the new sample.
     * @param point Point in model coordinates.
     */
    void UpdateMinMax(const glm::vec2& point);

    /**
     * @brief Retrieves the center.
     * @return Center.
     */
    glm::vec2 GetCenter() const;

    /**
     * @brief Tests membership in the current set or spatial domain.
     * @param point Point in model coordinates.
     * @return True if the specified element is present.
     */
    bool Contains(const glm::vec2& point) const;

    /**
     * @brief Tests membership in the current set or spatial domain.
     * @param box Axis-aligned bounds.
     * @return True if the specified element is present.
     */
    bool Contains(const Box& box) const;

    /**
     * @brief Combines the selected elements into one result.
     * @param box Axis-aligned bounds.
     */
    void Merge(const Box& box);

    /**
     * @brief Increases backing storage for subsequent insertions.
     * @param box Axis-aligned bounds.
     */
    void Grow(const Box& box) {
        return Merge(box);
    }

    /**
     * @brief Tests whether the two geometric domains overlap.
     * @param box Axis-aligned bounds.
     */
    void Intersects(const Box& box);

    /**
     * @brief Tests the supplied geometry for overlap.
     * @param box Axis-aligned bounds.
     * @return True if the requested operation succeeds.
     */
    bool Collision(const Box& box) const;

private:

    /**
     * @brief Min.
     */
    glm::vec2 min_ = {max_value_, max_value_};

    /**
     * @brief Max.
     */
    glm::vec2 max_ = {min_value_, min_value_};
};

}

#endif
