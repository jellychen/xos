/**
 * @file picker.h
 * @brief Picker for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_PARALLEL_PICKER_H
#define TS_SURFACE_PICKER_PARALLEL_PICKER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "surface/utilities.h"
#include "surface/picker/picker.h"

namespace XOS::TS::Surface {

/**
 * @brief Picker parallel for halfedge connectivity.
 */
class PickerParallel final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the picker parallel from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    PickerParallel(Mesh* mesh);

    /**
     * @brief Updates the ray.
     * @param ray Query ray in model coordinates.
     */
    void SetRay(const XOS::TS::Math3D::Ray& ray);

    /**
     * @brief Tests the current selection query against the supplied geometry.
     * @return True if a matching element was found.
     */
    bool Pick();

    /**
     * @brief Checks for pick face.
     * @return True if pick face is available.
     */
    bool HasPickFace() const;

    /**
     * @brief Retrieves the face.
     * @return Handle of the requested face.
     */
    Face GetFace() const;

    /**
     * @brief Measures the distance in model coordinates.
     * @return Distance.
     */
    float GetDistance() const;

    /**
     * @brief Retrieves the intersect point.
     * @return Borrowed intersect point reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& GetIntersectPoint() const;

    /**
     * @brief Retrieves the intersect normal.
     * @return Borrowed intersect normal reference, valid while the underlying storage is
     *     unchanged.
     */
    const glm::vec3& GetIntersectNormal() const;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;

    /**
     * @brief Ray.
     */
    XOS::TS::Math3D::Ray ray_;

    /**
     * @brief Face intersect point.
     */
    glm::vec3 face_intersect_point_;

    /**
     * @brief Face normal.
     */
    glm::vec3 face_normal_;

    /**
     * @brief Face associated with this record.
     */
    Face face_;

    /**
     * @brief Face min distance.
     */
    float face_min_distance_ = std::numeric_limits<float>::max();
};

}

#endif
