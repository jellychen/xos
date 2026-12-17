/**
 * @file picker.h
 * @brief Picker for polygon soup.
 */

#ifndef TS_SOUP_PICKER_PICKER_H
#define TS_SOUP_PICKER_PICKER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/spatial/ray.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup picker for polygon soup.
 */
class SoupPicker final : public XOS::TS::Base::Noncopyable {
    friend class SuccinctPickerEdge;

public:

    /**
     * @brief Initializes the soup picker from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    SoupPicker(Soup* soup);

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Retrieves the face.
     * @return Computed int.
     */
    int GetFace() const;

    /**
     * @brief Retrieves the face indices offset.
     * @return Face indices offset.
     */
    size_t GetFaceIndicesOffset() const;

    /**
     * @brief Retrieves the face indices count.
     * @return Number of get face indices in the active range.
     */
    size_t GetFaceIndicesCount() const;

    /**
     * @brief Retrieves the intersect.
     * @return Borrowed intersect reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& GetIntersect() const;

    /**
     * @brief Measures the distance in model coordinates.
     * @return Distance.
     */
    float GetDistance() const;

    /**
     * @brief Finds the face under the supplied picking ray.
     * @param ray Query ray in model coordinates.
     * @param multithreading Whether to schedule independent partitions concurrently.
     * @return True if a matching element was found.
     */
    bool PickFace(const XOS::TS::Math3D::Ray& ray, bool multithreading = false);

    /**
     * @brief Finds the face under the supplied picking ray.
     * @param ray Query ray in model coordinates.
     * @param faceIndex Zero-based polygon index.
     * @param offset Displacement or starting offset.
     * @param count Number of entries to process.
     * @return True if a matching element was found.
     */
    bool PickFace(const XOS::TS::Math3D::Ray& ray, size_t faceIndex, size_t offset, size_t count);

private:

    /**
     * @brief Fits a supporting plane to the supplied vertices.
     * @param offset Displacement or starting offset.
     * @param count Number of entries to process.
     * @return Approximate plane.
     */
    XOS::TS::Math3D::Plane ApproximatePlane(size_t offset, size_t count) const;

    /**
     * @brief Calculates the face normal.
     * @param offset Displacement or starting offset.
     * @param count Number of entries to process.
     * @return Face normal.
     */
    glm::vec3 CalcFaceNormal(size_t offset, size_t count) const;

    /**
     * @brief Calculates the face center.
     * @param offset Displacement or starting offset.
     * @param count Number of entries to process.
     * @return Face center.
     */
    glm::vec3 CalcFaceCenter(size_t offset, size_t count) const;

    /**
     * @brief Tests a query against the specified face boundary.
     * @param ray Query ray in model coordinates.
     * @param offset Displacement or starting offset.
     * @param count Number of entries to process.
     * @return True if the requested operation succeeds.
     */
    bool IntersectFace(const XOS::TS::Math3D::Ray& ray, size_t offset, size_t count);

    /**
     * @brief Polygon soup associated with the current operation.
     */
    Soup* soup_ = nullptr;

    /**
     * @brief Face associated with this record.
     */
    int face_ = -1;

    /**
     * @brief Distance.
     */
    float distance_ = std::numeric_limits<float>::max();

    /**
     * @brief Intersect.
     */
    glm::vec3 intersect_ = {0, 0, 0};

    /**
     * @brief Offset of the face indices.
     */
    size_t face_indices_offset_ = 0;

    /**
     * @brief Number of entries belonging to each face.
     */
    size_t face_indices_count_ = 0;
};

}

#endif
