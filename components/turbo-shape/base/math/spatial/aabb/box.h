/**
 * @file box.h
 * @brief Box for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_BOX_H
#define TS_BASE_MATH_SPATIAL_AABB_BOX_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/math/spatial/plane.h"

namespace XOS::TS::Math3D::AABB {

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
    Box(const glm::vec3& min, const glm::vec3& max);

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
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Box* GetPtr() {
        return this;
    }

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
    const glm::vec3& GetMin() const;

    /**
     * @brief Retrieves the max.
     * @return Borrowed max reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& GetMax() const;

    /**
     * @brief Retrieves the ref min of the box.
     * @return Borrowed ref min reference, valid while the underlying storage is unchanged.
     */
    glm::vec3& RefMin();

    /**
     * @brief Retrieves the ref max of the box.
     * @return Borrowed ref max reference, valid while the underlying storage is unchanged.
     */
    glm::vec3& RefMax();

    /**
     * @brief Retrieves the maxdim of the box.
     * @return Maxdim.
     */
    int Maxdim() const;

    /**
     * @brief Measures total surface area in square model units.
     * @return Surface area.
     */
    float SurfaceArea() const;

    /**
     * @brief Stores the supplied box value.
     * @param min Min.
     * @param max Max.
     */
    void Set(const glm::vec3& min, const glm::vec3& max);

    /**
     * @brief Updates the XYZ.
     * @param xmin Xmin.
     * @param ymin Ymin.
     * @param zmin Zmin.
     * @param xmax Xmax.
     * @param ymax Ymax.
     * @param zmax Zmax.
     */
    void SetXYZ(float xmin, float ymin, float zmin, float xmax, float ymax, float zmax);

    /**
     * @brief Increases backing storage for subsequent insertions.
     * @param point Point in model coordinates.
     */
    void Grow(const glm::vec3& point) {
        UpdateMinMax(point);
    }

    /**
     * @brief Extends the current bounds to include the new sample.
     * @param point Point in model coordinates.
     */
    void UpdateMinMax(const glm::vec3& point);

    /**
     * @brief Extends the current bounds to include the new sample.
     * @param points Points in model coordinates.
     * @param count Number of entries to process.
     */
    void UpdateMinMax(const glm::vec3* points, size_t count);

    /**
     * @brief Extends the current bounds to include the new sample.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void UpdateMinMax(float x, float y, float z);

    /**
     * @brief Retrieves the center.
     * @return Center.
     */
    glm::vec3 GetCenter() const;

    /**
     * @brief Retrieves the extents.
     * @return Extents.
     */
    glm::vec3 GetExtents() const;

    /**
     * @brief Retrieves the volume.
     * @return Volume.
     */
    float GetVolume() const;

    /**
     * @brief Retrieves the corners.
     * @param corners Polygon corners in boundary order.
     * @return True if a matching element was found.
     */
    bool GetCorners(glm::vec3 corners[8]) const;

    /**
     * @brief Tests membership in the current set or spatial domain.
     * @param point Point in model coordinates.
     * @return True if the specified element is present.
     */
    bool Contains(const glm::vec3& point) const;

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
     * @brief Merges the replace.
     * @param box0 Box0.
     * @param box1 Box1.
     */
    void MergeReplace(const Box& box0, const Box& box1);

    /**
     * @brief Applies the transform.
     * @param matrix Transformation matrix.
     */
    void ApplyTransform(const glm::mat4& matrix);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     * @return Transform.
     */
    Box Transform(const glm::mat4& matrix) const;

    /**
     * @brief Expands the range to include the supplied geometry.
     * @param percentage Percentage.
     */
    void Expand(float percentage);

    /**
     * @brief Computes the fat result for geometry.
     * @param percentage Percentage.
     * @return Computed box.
     */
    Box Fat(float percentage) const;

    /**
     * @brief Pads thin axes to keep the box usable by intersection tests.
     * @param percentage Percentage.
     */
    void EscapeThin(float percentage = 0.1f);

    /**
     * @brief Pads thin axes to keep the box usable by intersection tests.
     * @param percentage Percentage.
     * @return Escape thin.
     */
    Box EscapeThin(float percentage = 0.1f) const;

    /**
     * @brief Tests the supplied geometry for overlap.
     * @param box Axis-aligned bounds.
     * @return True if the requested operation succeeds.
     */
    bool Collision(const Box& box) const;

    /**
     * @brief Retrieves the plane px of the box.
     * @return Plane px.
     */
    Plane PlanePX() const;

    /**
     * @brief Retrieves the plane nx of the box.
     * @return Plane nx.
     */
    Plane PlaneNX() const;

    /**
     * @brief Retrieves the plane py of the box.
     * @return Plane py.
     */
    Plane PlanePY() const;

    /**
     * @brief Retrieves the plane ny of the box.
     * @return Plane ny.
     */
    Plane PlaneNY() const;

    /**
     * @brief Retrieves the plane pz of the box.
     * @return Plane pz.
     */
    Plane PlanePZ() const;

    /**
     * @brief Retrieves the plane nz of the box.
     * @return Plane nz.
     */
    Plane PlaneNZ() const;

    /**
     * @brief Retrieves the plane.
     * @param index Zero-based element index.
     * @return Plane.
     */
    Plane GetPlane(unsigned int index = 0) const;

    /**
     * @brief Writes diagnostic data for the current geometry.
     */
    void Dump() const;

private:

    /**
     * @brief Min.
     */
    glm::vec3 min_ = {max_value_, max_value_, max_value_};

    /**
     * @brief Max.
     */
    glm::vec3 max_ = {min_value_, min_value_, min_value_};
};

}

#endif
