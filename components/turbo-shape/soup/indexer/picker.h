/**
 * @file picker.h
 * @brief Picker for polygon soup.
 */

#ifndef TS_SOUP_INDEXER_PICKER_H
#define TS_SOUP_INDEXER_PICKER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/spatial/aabb/box.h"
#include "base/math/spatial/aabb/tree.h"
#include "base/math/spatial/ray.h"
#include "soup/picker/picker.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup indexer picker for polygon soup.
 */
class SoupIndexerPicker final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup indexer picker from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    SoupIndexerPicker(Soup* soup);

    /**
     * @brief Builds the soup indexer picker from the current inputs.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Build();

    /**
     * @brief Finds geometry intersected by the picking ray.
     * @param ray Query ray in model coordinates.
     * @return True if the requested operation succeeds.
     */
    bool RayPick(const XOS::TS::Math3D::Ray& ray);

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

private:

    /**
     * @brief Computes a bounding box for the indexed face.
     * @param faceIndex Zero-based polygon index.
     * @return Face box.
     */
    XOS::TS::Math3D::AABB::Box FaceBox(uint32_t faceIndex) const;

    /**
     * @brief Polygon soup associated with the current operation.
     */
    Soup* soup_ = nullptr;

    /**
     * @brief Owned tree storage.
     */
    std::unique_ptr<XOS::TS::Math3D::AABB::Tree> tree_;

    /**
     * @brief Soup picker.
     */
    SoupPicker soup_picker_;
};

}

#endif
