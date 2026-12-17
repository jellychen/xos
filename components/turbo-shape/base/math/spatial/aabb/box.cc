/**
 * @file box.cc
 * @brief Box for geometry primitives.
 */

#include "box.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Initializes the box from the supplied parameters.
 * @param min Min.
 * @param max Max.
 */
Box::Box(const glm::vec3& min, const glm::vec3& max) {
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
    if (&other != this) {
        min_ = other.min_;
        max_ = other.max_;
    }

    return *this;
}

/**
 * @brief Tests the two values for equality.
 * @param other Value to compare with this instance.
 * @return True if the compared values are equal.
 */
bool Box::operator==(const Box& other) const {
    return XOS::TS::Base::Equal(min_.x, other.min_.x) &&
           XOS::TS::Base::Equal(min_.y, other.min_.y) &&
           XOS::TS::Base::Equal(min_.z, other.min_.z) &&
           XOS::TS::Base::Equal(max_.x, other.max_.x) &&
           XOS::TS::Base::Equal(max_.y, other.max_.y) && XOS::TS::Base::Equal(max_.z, other.max_.z);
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
    /*
     * Than or equal to the maximum x, y, and z coordinates.
     */
    return min_.x >= max_.x || min_.y >= max_.y || min_.z >= max_.z;
}

/**
 * @brief Restores the initial state.
 */
void Box::Reset() {
    min_ = {max_value_, max_value_, max_value_};
    max_ = {min_value_, min_value_, min_value_};
}

/**
 * @brief Retrieves the min.
 * @return Borrowed min reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& Box::GetMin() const {
    return min_;
}

/**
 * @brief Retrieves the max.
 * @return Borrowed max reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& Box::GetMax() const {
    return max_;
}

/**
 * @brief Retrieves the ref min of the box.
 * @return Borrowed ref min reference, valid while the underlying storage is unchanged.
 */
glm::vec3& Box::RefMin() {
    return min_;
}

/**
 * @brief Retrieves the ref max of the box.
 * @return Borrowed ref max reference, valid while the underlying storage is unchanged.
 */
glm::vec3& Box::RefMax() {
    return max_;
}

/**
 * @brief Retrieves the maxdim of the box.
 * @return Maxdim.
 */
int Box::Maxdim() const {
    auto ext = GetExtents();
    if (ext.x >= ext.y && ext.x >= ext.z) {
        return 0;
    }

    if (ext.y >= ext.x && ext.y >= ext.z) {
        return 1;
    }

    if (ext.z >= ext.x && ext.z >= ext.y) {
        return 2;
    }

    return 0;
}

/**
 * @brief Measures total surface area in square model units.
 * @return Surface area.
 */
float Box::SurfaceArea() const {
    auto ext = GetExtents();
    auto x   = ext.x;
    auto y   = ext.y;
    auto z   = ext.z;
    return 2.0f * (x * x + y * y + z * z);
}

/**
 * @brief Stores the supplied box value.
 * @param minimumValue Minimum value.
 * @param maximumValue Maximum value.
 */
void Box::Set(const glm::vec3& minimumValue, const glm::vec3& maximumValue) {
    float xmin = std::min(minimumValue.x, maximumValue.x);
    float xmax = std::max(minimumValue.x, maximumValue.x);
    float ymin = std::min(minimumValue.y, maximumValue.y);
    float ymax = std::max(minimumValue.y, maximumValue.y);
    float zmin = std::min(minimumValue.z, maximumValue.z);
    float zmax = std::max(minimumValue.z, maximumValue.z);

    min_ = glm::vec3(xmin, ymin, zmin);
    max_ = glm::vec3(xmax, ymax, zmax);
}

/**
 * @brief Updates the XYZ.
 * @param xmin Xmin.
 * @param ymin Ymin.
 * @param zmin Zmin.
 * @param xmax Xmax.
 * @param ymax Ymax.
 * @param zmax Zmax.
 */
void Box::SetXYZ(float xmin, float ymin, float zmin, float xmax, float ymax, float zmax) {
    Set(glm::vec3(xmin, ymin, zmin), glm::vec3(xmax, ymax, zmax));
}

/**
 * @brief Extends the current bounds to include the new sample.
 * @param point Point in model coordinates.
 */
void Box::UpdateMinMax(const glm::vec3& point) {
    UpdateMinMax(&point, 1);
}

/**
 * @brief Extends the current bounds to include the new sample.
 * @param points Points in model coordinates.
 * @param count Number of entries to process.
 */
void Box::UpdateMinMax(const glm::vec3* points, size_t count) {
    if (!points || count <= 0) {
        return;
    }

    for (size_t i = 0; i < count; i++) {
        if (points[i].x < min_.x) {
            min_.x = points[i].x;
        }

        if (points[i].y < min_.y) {
            min_.y = points[i].y;
        }

        if (points[i].z < min_.z) {
            min_.z = points[i].z;
        }

        if (points[i].x > max_.x) {
            max_.x = points[i].x;
        }

        if (points[i].y > max_.y) {
            max_.y = points[i].y;
        }

        if (points[i].z > max_.z) {
            max_.z = points[i].z;
        }
    }
}

/**
 * @brief Extends the current bounds to include the new sample.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void Box::UpdateMinMax(float x, float y, float z) {
    UpdateMinMax(glm::vec3(x, y, z));
}

/**
 * @brief Retrieves the center.
 * @return Center.
 */
glm::vec3 Box::GetCenter() const {
    return (min_ + max_) * .5f;
}

/**
 * @brief Retrieves the extents.
 * @return Extents.
 */
glm::vec3 Box::GetExtents() const {
    return max_ - min_;
}

/**
 * @brief Retrieves the volume.
 * @return Volume.
 */
float Box::GetVolume() const {
    const auto extend = max_ - min_;
    return extend.x * extend.y * extend.z;
}

/**
 * @brief Retrieves the corners.
 * @param corners Polygon corners in boundary order.
 * @return True if a matching element was found.
 */
bool Box::GetCorners(glm::vec3 corners[8]) const {
    assert(corners);

    corners[0] = {min_.x, max_.y, max_.z};
    corners[1] = {min_.x, min_.y, max_.z};
    corners[2] = {max_.x, min_.y, max_.z};
    corners[3] = {max_.x, max_.y, max_.z};
    corners[4] = {min_.x, max_.y, min_.z};
    corners[5] = {min_.x, min_.y, min_.z};
    corners[6] = {max_.x, min_.y, min_.z};
    corners[7] = {max_.x, max_.y, min_.z};

    return true;
}

/**
 * @brief Tests membership in the current set or spatial domain.
 * @param point Point in model coordinates.
 * @return True if the specified element is present.
 */
bool Box::Contains(const glm::vec3& point) const {
    if (point.x < min_.x) {
        return false;
    }

    if (point.y < min_.y) {
        return false;
    }

    if (point.z < min_.z) {
        return false;
    }

    if (point.x > max_.x) {
        return false;
    }

    if (point.y > max_.y) {
        return false;
    }

    if (point.z > max_.z) {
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

    isInside = isInside && min_.z <= box.min_.z;

    isInside = isInside && max_.x >= box.max_.x;

    isInside = isInside && max_.y >= box.max_.y;

    isInside = isInside && max_.z >= box.max_.z;

    return isInside;
}

/**
 * @brief Combines the selected elements into one result.
 * @param box Axis-aligned bounds.
 */
void Box::Merge(const Box& box) {
    /*
     * Min_ is the smallest of the two.
     */
    min_.x = std::min(min_.x, box.min_.x);
    min_.y = std::min(min_.y, box.min_.y);
    min_.z = std::min(min_.z, box.min_.z);

    /*
     * Max_ is the largest of the two.
     */
    max_.x = std::max(max_.x, box.max_.x);
    max_.y = std::max(max_.y, box.max_.y);
    max_.z = std::max(max_.z, box.max_.z);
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
 * @brief Merges the replace.
 * @param box0 Box0.
 * @param box1 Box1.
 */
void Box::MergeReplace(const Box& box0, const Box& box1) {
    /*
     * Min_ is the smallest of the two boxes.
     */
    min_.x = std::min(box0.min_.x, box1.min_.x);
    min_.y = std::min(box0.min_.y, box1.min_.y);
    min_.z = std::min(box0.min_.z, box1.min_.z);

    /*
     * Max_ is the largest of the two boxes.
     */
    max_.x = std::max(box0.max_.x, box1.max_.x);
    max_.y = std::max(box0.max_.y, box1.max_.y);
    max_.z = std::max(box0.max_.z, box1.max_.z);
}

/**
 * @brief Applies the transform.
 * @param matrix Transformation matrix.
 */
void Box::ApplyTransform(const glm::mat4& matrix) {
    glm::vec3 corners[8];
    GetCorners(corners);

    /*
     * Transform each corner.
     */
    for (int i = 0; i < 8; ++i) {
        corners[i] = XOS::TS::Math::Transform(matrix, corners[i], true);
    }

    /*
     * Reset the box.
     */
    Reset();

    /*
     * Update the min and max.
     */
    UpdateMinMax(corners, 8);
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 * @return Transform.
 */
Box Box::Transform(const glm::mat4& matrix) const {
    /*
     * Transform the box using the given matrix.
     */
    auto box = *this;
    box.ApplyTransform(matrix);

    return box;
}

/**
 * @brief Tests the supplied geometry for overlap.
 * @param box Axis-aligned bounds.
 * @return True if the requested operation succeeds.
 */
bool Box::Collision(const Box& box) const {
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
    if (max_.z < box.min_.z) {
        return false;
    }
    if (min_.z > box.max_.z) {
        return false;
    }

    return true;
}

/**
 * @brief Retrieves the plane px of the box.
 * @return Plane px.
 */
Plane Box::PlanePX() const {
    return Plane({+1, 0, 0}, max_.x);
}

/**
 * @brief Retrieves the plane nx of the box.
 * @return Plane nx.
 */
Plane Box::PlaneNX() const {
    return Plane({-1, 0, 0}, -min_.x);
}

/**
 * @brief Retrieves the plane py of the box.
 * @return Plane py.
 */
Plane Box::PlanePY() const {
    return Plane({0, +1, 0}, max_.y);
}

/**
 * @brief Retrieves the plane ny of the box.
 * @return Plane ny.
 */
Plane Box::PlaneNY() const {
    return Plane({0, -1, 0}, -min_.y);
}

/**
 * @brief Retrieves the plane pz of the box.
 * @return Plane pz.
 */
Plane Box::PlanePZ() const {
    return Plane({0, 0, +1}, max_.z);
}

/**
 * @brief Retrieves the plane nz of the box.
 * @return Plane nz.
 */
Plane Box::PlaneNZ() const {
    return Plane({0, 0, -1}, -min_.z);
}

/**
 * @brief Retrieves the plane.
 * @param index Zero-based element index.
 * @return Plane.
 * @throws std::out_of_range Index out of range.
 */
Plane Box::GetPlane(unsigned int index) const {
    switch (index) {
    case 0: return PlanePX();
    case 1: return PlaneNX();
    case 2: return PlanePY();
    case 3: return PlaneNY();
    case 4: return PlanePZ();
    case 5: return PlaneNZ();
    }

    throw std::out_of_range("index out of range");
}

/**
 * @brief Expands the range to include the supplied geometry.
 * @param percentage Percentage.
 */
void Box::Expand(float percentage) {
    auto extend = (max_ - min_) * percentage * 0.5f;

    /*
     * Subtract the extend from the min and max extents.
     */
    min_ -= extend;
    max_ += extend;
}

/**
 * @brief Computes the fat result for geometry.
 * @param percentage Percentage.
 * @return Computed box.
 */
Box Box::Fat(float percentage) const {
    auto box = *this;

    /*
     * Apply the fat effect to the box.
     */
    box.Expand(percentage);

    return box;
}

/**
 * @brief Pads thin axes to keep the box usable by intersection tests.
 * @param percentage Percentage.
 */
void Box::EscapeThin(float percentage) {
    bool shortestExtend = std::numeric_limits<float>::max();
    bool needEscape     = false;

    if (XOS::TS::Base::Equal(min_.x, max_.x)) {
        needEscape = true;
    } else {
        const auto l = max_.x - min_.x;
        if (l < shortestExtend) {
            shortestExtend = l;
        }
    }

    if (XOS::TS::Base::Equal(min_.y, max_.y)) {
        needEscape = true;
    } else {
        const auto l = max_.y - min_.y;
        if (l < shortestExtend) {
            shortestExtend = l;
        }
    }

    if (XOS::TS::Base::Equal(min_.z, max_.z)) {
        needEscape = true;
    } else {
        const auto l = max_.z - min_.z;
        if (l < shortestExtend) {
            shortestExtend = l;
        }
    }

    if (needEscape) {
        shortestExtend *= percentage;

        if (XOS::TS::Base::Equal(min_.x, max_.x)) {
            min_.x -= shortestExtend;
            max_.x += shortestExtend;
        }

        if (XOS::TS::Base::Equal(min_.y, max_.y)) {
            min_.y -= shortestExtend;
            max_.y += shortestExtend;
        }

        if (XOS::TS::Base::Equal(min_.z, max_.z)) {
            min_.z -= shortestExtend;
            max_.z += shortestExtend;
        }
    }
}

/**
 * @brief Pads thin axes to keep the box usable by intersection tests.
 * @param percentage Percentage.
 * @return Escape thin.
 */
Box Box::EscapeThin(float percentage) const {
    auto box = *this;
    box.EscapeThin(percentage);
    return box;
}

/**
 * @brief Writes diagnostic data for the current geometry.
 */
void Box::Dump() const {
    printf("min %f %f %f ", min_.x, min_.y, min_.z);
    printf("max %f %f %f ", max_.x, max_.y, max_.z);
    printf("\n");
}

}
