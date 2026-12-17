/**
 * @file pointer-picker.cc
 * @brief Pointer picker for halfedge mesh.
 */

#include "pointer-picker.h"

#include "base/math/spatial/ray-picker.h"
#include "base/math/spatial/line-segment.h"
#include "occlusion.h"

namespace XOS::TS::Surface {

/**
 * @brief Initializes the pointer picker from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 */
PointerPicker::PointerPicker(Mesh* mesh) : mesh_(mesh) {
}

/**
 * @brief Selects the surface mesh used by subsequent operations.
 * @param mesh Surface mesh borrowed for the operation.
 */
void PointerPicker::SetMesh(Mesh* mesh) {
    mesh_ = mesh;
}

/**
 * @brief Updates the range.
 * @param start Initial position or index.
 * @param count Number of entries to process.
 */
void PointerPicker::SetRange(uint32_t start, uint32_t count) {
    start_ = start;
    count_ = count;
}

/**
 * @brief Sets the depth source used to discard hidden candidates.
 * @param occlusion Occlusion test settings.
 */
void PointerPicker::SetOcclusion(const Occlusion* occlusion) {
    occlusion_ = occlusion;
}

/**
 * @brief Records the model-view-projection transform used for picking.
 * @param matrix Transformation matrix.
 */
void PointerPicker::SetMVP(const glm::mat4& matrix) {
    XOS::TS::Math3D::PointProjection::SetMVP(matrix);
}

/**
 * @brief Sets the clipping interval used by visibility tests.
 * @param near Near clipping distance.
 * @param far Far clipping distance.
 */
void PointerPicker::SetCameraFrustumNearAndFar(float near, float far) {
    camear_frustum_near_and_far_ = glm::vec2(near, far);
}

/**
 * @brief Records the viewport dimensions used for screen-space picking.
 * @param w Fourth component.
 * @param h Height or step length.
 */
void PointerPicker::SetViewportSize(float w, float h) {
    XOS::TS::Math3D::PointProjection::SetViewportSize(w, h);
}

/**
 * @brief Updates the anchor tolerance.
 * @param tolerance Maximum accepted geometric error.
 */
void PointerPicker::SetAnchorTolerance(float tolerance) {
    anchor_tolerance_ = tolerance;
}

/**
 * @brief Updates the anchor point.
 * @param point Point in model coordinates.
 */
void PointerPicker::SetAnchorPoint(const glm::vec2& point) {
    anchor_point_ = point;
}

/**
 * @brief Updates the ray.
 * @param ray Query ray in model coordinates.
 */
void PointerPicker::SetRay(const XOS::TS::Math3D::Ray& ray) {
    ray_ = ray;
}

/**
 * @brief Tests whether the pointer picker is point visible.
 * @param point Point in model coordinates.
 * @param zTolerance Z tolerance.
 * @return True when the pointer picker is point visible.
 */
bool PointerPicker::IsPointVisible(const glm::vec3& point, float zTolerance) {
    if (!occlusion_ || see_through_) {
        return true;
    }
    const auto pn = NDC(point, true);
    const auto zz = pn.z;
    return occlusion_->Pick(pn.x, pn.y) + zTolerance > zz;
}

/**
 * @brief Checks whether occluded elements are eligible for selection.
 * @return True when the pointer picker is see through.
 */
bool PointerPicker::IsSeeThrough() const {
    return see_through_;
}

/**
 * @brief Selects whether picking can reach occluded geometry.
 * @param enable Whether the option is enabled.
 */
void PointerPicker::SetEnableSeeThrough(bool enable) {
    see_through_ = enable;
}

/**
 * @brief Retrieves the pick vertex of the pointer picker.
 * @return True if a matching element was found.
 */
bool PointerPicker::PickVertex() {
    vertex_     = {};
    edge_       = {};
    edge_point_ = {0, 0, 0};
    distance_   = std::numeric_limits<float>::max();

    const auto near = camear_frustum_near_and_far_.x;
    const auto far  = camear_frustum_near_and_far_.y;

    auto size = std::min<size_t>(mesh_->VerticesSize(), start_ + count_);
    for (decltype(start_) i = start_; i < size; ++i) {
        Vertex v(i);
        if (mesh_->IsDeleted(v)) {
            continue;
        }

        const auto p0 = ToGLM(mesh_->GetPosition(v));

        const auto p1       = UIC(p0);
        auto       distance = glm::distance(p1, anchor_point_);
        if (distance > anchor_tolerance_ || distance > distance_) {
            continue;
            ;
        }

        if (occlusion_ && !see_through_) {
            const auto pn = NDC(p0, true);
            const auto zz = pn.z;
            if (occlusion_->Pick(pn.x, pn.y) < zz) {
                continue;
            }
        }

        vertex_   = v;
        distance_ = distance;
    }

    return vertex_.IsValid();
}

/**
 * @brief Retrieves the pick edge of the pointer picker.
 * @return True if a matching element was found.
 */
bool PointerPicker::PickEdge() {
    vertex_     = {};
    edge_       = {};
    edge_point_ = {0, 0, 0};
    distance_   = std::numeric_limits<float>::max();

    const auto near = camear_frustum_near_and_far_.x;
    const auto far  = camear_frustum_near_and_far_.y;

    XOS::TS::Math3D::LineSegment ls;
    XOS::TS::Math3D::RayPicker   rayPicker(ray_);

    auto size = std::min<size_t>(mesh_->EdgesSize(), start_ + count_);
    for (decltype(start_) i = start_; i < size; ++i) {
        Edge e(i);
        if (mesh_->IsDeleted(e)) {
            continue;
            ;
        }

        const auto h = mesh_->GetHalfedge(e, 0);
        const auto s = ToGLM(mesh_->FromVertexPosition(h));
        const auto t = ToGLM(mesh_->ToVertexPosition(h));

        ls.Set(s, t);

        glm::vec3 pointOnSegment;
        if (!rayPicker.Try(ls, nullptr, nullptr, &pointOnSegment)) {
            continue;
        }

        if (occlusion_ && !see_through_) {
            const auto pn = NDC(pointOnSegment, true);
            const auto zz = pn.z;
            if (occlusion_->Pick(pn.x, pn.y) < zz) {
                continue;
            }
        }

        const auto p1       = UIC(pointOnSegment);
        auto       distance = glm::distance(p1, anchor_point_);
        if (distance > anchor_tolerance_ || distance > distance_) {
            continue;
        }

        edge_       = e;
        edge_point_ = pointOnSegment;
        distance_   = distance;
    }

    return edge_.IsValid();
}

/**
 * @brief Checks for content.
 * @return True if geometry is available.
 */
bool PointerPicker::HasContent() const {
    return vertex_.IsValid() || edge_.IsValid();
}

/**
 * @brief Retrieves the v of the pointer picker.
 * @return Computed vertex.
 */
Vertex PointerPicker::V() const {
    return vertex_;
}

/**
 * @brief Retrieves the e of the pointer picker.
 * @return Computed edge.
 */
Edge PointerPicker::E() const {
    return edge_;
}

/**
 * @brief Retrieves the point on edge of the pointer picker.
 * @return Borrowed point on edge reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& PointerPicker::PointOnEdge() const {
    return edge_point_;
}

}
