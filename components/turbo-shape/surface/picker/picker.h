/**
 * @file picker.h
 * @brief Picker for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_PICKER_H
#define TS_SURFACE_PICKER_PICKER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/spatial/ray.h"
#include "base/math/spatial/plane.h"
#include "surface/mesh.h"
#include "surface/utilities.h"
#include "picker-polygon.h"

namespace XOS::TS::Surface {

/**
 * @brief Picker for halfedge connectivity.
 */
class Picker final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the picker from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    Picker(Mesh* mesh = nullptr);

    /**
     * @brief Selects the surface mesh used by subsequent operations.
     * @param mesh Surface mesh borrowed for the operation.
     */
    void SetMesh(Mesh* mesh);

    /**
     * @brief Updates the range.
     * @param start Initial position or index.
     * @param count Number of entries to process.
     */
    void SetRange(uint32_t start = 0, uint32_t count = std::numeric_limits<uint32_t>::max());

    /**
     * @brief Finds the face under the supplied picking ray.
     * @param ray Query ray in model coordinates.
     * @return True if a matching element was found.
     */
    bool PickFace(const XOS::TS::Math3D::Ray& ray);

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
     * @brief Finds the face under the supplied picking ray.
     * @param ray Query ray in model coordinates.
     * @param face Face to process.
     * @return True if a matching element was found.
     */
    bool PickFace(const XOS::TS::Math3D::Ray& ray, Face& face);

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;

    /**
     * @brief Initial position or range boundary.
     */
    uint32_t start_ = 0;

    /**
     * @brief Number of stored elements.
     */
    uint32_t count_ = std::numeric_limits<uint32_t>::max();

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

    /**
     * @brief V3 0.
     */
    glm::vec3 v3_0_;

    /**
     * @brief V3 1.
     */
    glm::vec3 v3_1_;

    /**
     * @brief Distance.
     */
    float distance_ = std::numeric_limits<float>::max();

    /**
     * @brief Picker polygon.
     */
    PickerPolygon picker_polygon_;
};

}

#endif
