/**
 * @file box-area-selector.h
 * @brief Box area selector for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_BOX_AREA_SELECTOR_H
#define TS_SURFACE_PICKER_BOX_AREA_SELECTOR_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "surface/utilities.h"

namespace XOS::TS::Surface {

class Occlusion;

/**
 * @brief Box area selector for halfedge connectivity.
 */
class BoxAreaSelector final : public XOS::TS::Base::Noncopyable {
    friend class BoxAreaSelectorParallel;

public:

    /**
     * @brief Initializes the box area selector from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    BoxAreaSelector(Mesh* mesh = nullptr);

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
     * @brief Updates the MVP matrix.
     * @param matrix Transformation matrix.
     */
    void SetMVPMatrix(const glm::mat4& matrix);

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
     * @return True when the box area selector is see through.
     */
    bool IsSeeThrough() const;

    /**
     * @brief Selects whether picking can reach occluded geometry.
     * @param enable Whether the option is enabled.
     */
    void SetEnableSeeThrough(bool enable);

    /**
     * @brief Retrieves the pick vertices of the box area selector.
     * @return Borrowed pick vertices reference, valid while the underlying storage is unchanged.
     */
    const std::vector<Vertex>& PickVertices();

    /**
     * @brief Retrieves the pick edegs of the box area selector.
     * @return Borrowed pick edegs reference, valid while the underlying storage is unchanged.
     */
    const std::vector<Edge>& PickEdegs();

    /**
     * @brief Retrieves the pick faces of the box area selector.
     * @return Borrowed pick faces reference, valid while the underlying storage is unchanged.
     */
    const std::vector<Face>& PickFaces();

private:

    /**
     * @brief Converts the input to ndc.
     * @param point Point in model coordinates.
     * @return Computed vec3.
     */
    glm::vec3 ToNDC(const glm::vec3& point) const;

    /**
     * @brief Tests whether the box area selector is selected.
     * @param position Position in model coordinates.
     * @return True when the box area selector is selected.
     */
    bool IsSelected(const glm::vec3& position) const;

    /**
     * @brief Tests whether the box area selector is in box ndc.
     * @param position Position in model coordinates.
     * @return True when the box area selector is in box ndc.
     */
    bool IsInBoxNDC(const glm::vec2& position) const;

    /**
     * @brief Tests whether the box area selector is not obstructed ndc.
     * @param position Position in model coordinates.
     * @return True when the box area selector is not obstructed ndc.
     */
    bool IsNotObstructedNDC(const glm::vec3& position) const;

    /**
     * @brief Tests whether the box area selector is selected ndc.
     * @param position Position in model coordinates.
     * @return True when the box area selector is selected ndc.
     */
    bool IsSelectedNDC(const glm::vec3& position) const;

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
     * @brief Transform in the current coordinate frame.
     */
    glm::mat4 matrix_ = glm::identity<glm::mat4>();

    /**
     * @brief Camear frustum near and far.
     */
    glm::vec2 camear_frustum_near_and_far_ = {0.1, 1000};

    /**
     * @brief Flag controlling see through.
     */
    bool see_through_ = false;

    /**
     * @brief Contiguous coordinate components.
     */
    std::vector<Vertex> v_;

    /**
     * @brief E in storage order.
     */
    std::vector<Edge> e_;

    /**
     * @brief F in storage order.
     */
    std::vector<Face> f_;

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
