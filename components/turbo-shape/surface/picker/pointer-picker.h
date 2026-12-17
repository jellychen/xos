/**
 * @file pointer-picker.h
 * @brief Pointer picker for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_POINTER_PICKER_H
#define TS_SURFACE_PICKER_POINTER_PICKER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/spatial/ray.h"
#include "base/math/spatial/point-projection.h"
#include "surface/mesh.h"
#include "surface/utilities.h"

namespace XOS::TS::Surface {

class Occlusion;

/**
 * @brief Pointer picker for halfedge connectivity.
 */
class PointerPicker final : public XOS::TS::Math3D::PointProjection {
    friend class PointerPickerParallel;

public:

    /**
     * @brief Initializes the pointer picker from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    PointerPicker(Mesh* mesh = nullptr);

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
     * @brief Sets the depth source used to discard hidden candidates.
     * @param occlusion Occlusion test settings or null when omitted.
     */
    void SetOcclusion(const Occlusion* occlusion = nullptr);

    /**
     * @brief Records the model-view-projection transform used for picking.
     * @param matrix Transformation matrix.
     */
    void SetMVP(const glm::mat4& matrix);

    /**
     * @brief Sets the clipping interval used by visibility tests.
     * @param near Near clipping distance.
     * @param far Far clipping distance.
     */
    void SetCameraFrustumNearAndFar(float near, float far);

    /**
     * @brief Sets the clipping interval used by visibility tests.
     * @param v2 Third vertex.
     */
    void SetCameraFrustumNearAndFar(const glm::vec2& v2) {
        SetCameraFrustumNearAndFar(v2.x, v2.y);
    }

    /**
     * @brief Records the viewport dimensions used for screen-space picking.
     * @param w Fourth component.
     * @param h Height or step length.
     */
    void SetViewportSize(float w, float h);

    /**
     * @brief Updates the anchor tolerance.
     * @param tolerance Maximum accepted geometric error.
     */
    void SetAnchorTolerance(float tolerance = 10);

    /**
     * @brief Updates the anchor point.
     * @param point Point in model coordinates.
     */
    void SetAnchorPoint(const glm::vec2& point);

    /**
     * @brief Updates the ray.
     * @param ray Query ray in model coordinates.
     */
    void SetRay(const XOS::TS::Math3D::Ray& ray);

    /**
     * @brief Tests whether the pointer picker is point visible.
     * @param point Point in model coordinates.
     * @param zTolerance Z tolerance.
     * @return True when the pointer picker is point visible.
     */
    bool IsPointVisible(const glm::vec3& point, float zTolerance = 0.0001);

    /**
     * @brief Checks whether occluded elements are eligible for selection.
     * @return True when the pointer picker is see through.
     */
    bool IsSeeThrough() const;

    /**
     * @brief Selects whether picking can reach occluded geometry.
     * @param enable Whether the option is enabled.
     */
    void SetEnableSeeThrough(bool enable);

    /**
     * @brief Retrieves the pick vertex of the pointer picker.
     * @return True if a matching element was found.
     */
    bool PickVertex();

    /**
     * @brief Retrieves the pick edge of the pointer picker.
     * @return True if a matching element was found.
     */
    bool PickEdge();

    /**
     * @brief Checks for content.
     * @return True if geometry is available.
     */
    bool HasContent() const;

    /**
     * @brief Retrieves the v of the pointer picker.
     * @return Computed vertex.
     */
    Vertex V() const;

    /**
     * @brief Retrieves the e of the pointer picker.
     * @return Computed edge.
     */
    Edge E() const;

    /**
     * @brief Retrieves the point on edge of the pointer picker.
     * @return Borrowed point on edge reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& PointOnEdge() const;

private:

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
     * @brief Pointer to the occlusion.
     */
    const Occlusion* occlusion_ = nullptr;

    /**
     * @brief Flag controlling see through.
     */
    bool see_through_ = false;

    /**
     * @brief Camear frustum near and far.
     */
    glm::vec2 camear_frustum_near_and_far_ = {0.1, 1000};

    /**
     * @brief Anchor tolerance.
     */
    float anchor_tolerance_ = 10;

    /**
     * @brief Anchor point.
     */
    glm::vec2 anchor_point_ = {0, 0};

    /**
     * @brief Ray.
     */
    XOS::TS::Math3D::Ray ray_;

    /**
     * @brief Vertex associated with this record.
     */
    Vertex vertex_;

    /**
     * @brief Edge associated with this record.
     */
    Edge edge_;

    /**
     * @brief Edge point.
     */
    glm::vec3 edge_point_ = {0, 0, 0};

    /**
     * @brief Distance.
     */
    float distance_ = std::numeric_limits<float>::max();
};

}

#endif
