/**
 * @file box-area-selector.h
 * @brief Box area selector for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_PARALLEL_BOX_AREA_SELECTOR_H
#define TS_SURFACE_PICKER_PARALLEL_BOX_AREA_SELECTOR_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "surface/utilities.h"
#include "surface/picker/occlusion.h"
#include "surface/picker/box-area-selector.h"

namespace XOS::TS::Surface {

/**
 * @brief Box area selector parallel for halfedge connectivity.
 */
class BoxAreaSelectorParallel final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the box area selector parallel from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    BoxAreaSelectorParallel(Mesh* mesh);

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
     * @brief Updates the MVP matrix.
     * @param matrix Transformation matrix.
     */
    void SetMVPMatrix(const glm::mat4& matrix);

    /**
     * @brief Updates the box.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     */
    void SetBox(const glm::vec2& a, const glm::vec2& b);

    /**
     * @brief Sets the depth source used to discard hidden candidates.
     * @param occlusion Occlusion test settings or null when omitted.
     */
    void SetOcclusion(const Occlusion* occlusion = nullptr);

    /**
     * @brief Checks whether occluded elements are eligible for selection.
     * @return True when the box area selector parallel is see through.
     */
    bool IsSeeThrough() const;

    /**
     * @brief Selects whether picking can reach occluded geometry.
     * @param enable Whether the option is enabled.
     */
    void SetEnableSeeThrough(bool enable);

    /**
     * @brief Retrieves the pick vertices of the box area selector parallel.
     * @return Pick vertices.
     */
    std::vector<Vertex> PickVertices();

    /**
     * @brief Retrieves the pick edegs of the box area selector parallel.
     * @return Pick edegs.
     */
    std::vector<Edge> PickEdegs();

    /**
     * @brief Retrieves the pick faces of the box area selector parallel.
     * @return Pick faces.
     */
    std::vector<Face> PickFaces();

private:

    /**
     * @brief Flag controlling see through.
     */
    bool see_through_ = false;

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat4 matrix_;

    /**
     * @brief Camear frustum near and far.
     */
    glm::vec2 camear_frustum_near_and_far_ = {0.1, 1000};

    /**
     * @brief Box min.
     */
    glm::vec2 box_min_ = {0, 0};

    /**
     * @brief Box max.
     */
    glm::vec2 box_max_ = {0, 0};

    /**
     * @brief Pointer to the occlusion.
     */
    const Occlusion* occlusion_ = nullptr;
};

}

#endif
