/**
 * @file pointer-picker.cc
 * @brief Pointer picker for halfedge mesh.
 */

#include "pointer-picker.h"

#include "base/parallel/parallel.h"
#include "base/containers/mem-barrier.h"

namespace XOS::TS::Surface {

constexpr static size_t kParallelThreshold = 4096;

/**
 * @brief Initializes the pointer picker parallel from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::invalid_argument PointerPickerParallel mesh is invalid.
 */
PointerPickerParallel::PointerPickerParallel(Mesh* mesh) : mesh_(mesh) {
    if (!mesh) {
        throw std::invalid_argument("PointerPickerParallel mesh is invalid");
    }
}

/**
 * @brief Sets the depth source used to discard hidden candidates.
 * @param occlusion Occlusion test settings.
 */
void PointerPickerParallel::SetOcclusion(const Occlusion* occlusion) {
    occlusion_ = occlusion;
}

/**
 * @brief Records the model-view-projection transform used for picking.
 * @param matrix Transformation matrix.
 */
void PointerPickerParallel::SetMVP(const glm::mat4& matrix) {
    matrix_ = matrix;
}

/**
 * @brief Records the viewport dimensions used for screen-space picking.
 * @param w Fourth component.
 * @param h Height or step length.
 */
void PointerPickerParallel::SetViewportSize(float w, float h) {
    viewport_size_.x = w;
    viewport_size_.y = h;
}

/**
 * @brief Sets the clipping interval used by visibility tests.
 * @param near Near clipping distance.
 * @param far Far clipping distance.
 */
void PointerPickerParallel::SetCameraFrustumNearAndFar(float near, float far) {
    camear_frustum_near_and_far_.x = near;
    camear_frustum_near_and_far_.y = far;
}

/**
 * @brief Updates the anchor tolerance.
 * @param tolerance Maximum accepted geometric error.
 */
void PointerPickerParallel::SetAnchorTolerance(float tolerance) {
    anchor_tolerance_ = tolerance;
}

/**
 * @brief Updates the anchor point.
 * @param point Point in model coordinates.
 */
void PointerPickerParallel::SetAnchorPoint(const glm::vec2& point) {
    anchor_point_ = point;
}

/**
 * @brief Updates the ray.
 * @param ray Query ray in model coordinates.
 */
void PointerPickerParallel::SetRay(const XOS::TS::Math3D::Ray& ray) {
    ray_ = ray;
}

/**
 * @brief Checks whether occluded elements are eligible for selection.
 * @return True when the pointer picker parallel is see through.
 */
bool PointerPickerParallel::IsSeeThrough() const {
    return see_through_;
}

/**
 * @brief Selects whether picking can reach occluded geometry.
 * @param enable Whether the option is enabled.
 */
void PointerPickerParallel::SetEnableSeeThrough(bool enable) {
    see_through_ = enable;
}

/**
 * @brief Tests whether the pointer picker parallel is point visible.
 * @param position Position in model coordinates.
 * @param zTolerance Z tolerance.
 * @return True when the pointer picker parallel is point visible.
 */
bool PointerPickerParallel::IsPointVisible(const glm::vec3& position, float zTolerance) {
    if (!occlusion_ || see_through_) {
        return true;
    }

    glm::vec4 v4;
    v4.x = position.x;
    v4.y = position.y;
    v4.z = position.z;
    v4.w = 1;
    v4   = matrix_ * v4;

    auto x = v4.x / v4.w;
    auto y = v4.y / v4.w;
    auto z = v4.z / v4.w;
    z      = (z + 1.0f) * 0.5f;

    return occlusion_->Pick(x, y) + zTolerance > z;
}

bool PointerPickerParallel::PickVertex() {
    auto count = mesh_->VerticesSize();

    vertex_     = {};
    edge_       = {};
    edge_point_ = {0, 0, 0};
    distance_   = std::numeric_limits<float>::max();

#ifndef TS_SERIAL
    if (count <= kParallelThreshold) {
#endif

        PointerPicker picker(mesh_);
        picker.SetOcclusion(occlusion_);
        picker.SetMVP(matrix_);
        picker.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
        picker.SetViewportSize(viewport_size_.x, viewport_size_.y);
        picker.SetAnchorTolerance(anchor_tolerance_);
        picker.SetAnchorPoint(anchor_point_);
        picker.SetRay(ray_);
        picker.SetEnableSeeThrough(see_through_);
        picker.PickVertex();

        vertex_   = picker.vertex_;
        distance_ = picker.distance_;

        return vertex_.IsValid();

#ifndef TS_SERIAL
    }

    std::array<PointerPicker, 32> pickers;
    int concurrency = std::min<int>(pickers.size(), XOS::TS::Base::Concurrency());
    XOS::TS::Base::TaskGroup jobs;
    auto                     step = (unsigned int)std::ceil(count / (float)concurrency);

    XOS::TS::Base::MemBarrier::Store();

    for (int i = 0; i < concurrency; ++i) {
        unsigned int s = i * step, c = step;
        if (s + c > count) {
            c = count - s;
        }

        jobs.Run([&, i, s, c] {
            XOS::TS::Base::MemBarrier::Load();

            auto& slot = pickers[i];
            slot.SetMesh(mesh_);
            slot.SetRange(s, c);
            slot.SetOcclusion(occlusion_);
            slot.SetMVP(matrix_);
            slot.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
            slot.SetViewportSize(viewport_size_.x, viewport_size_.y);
            slot.SetAnchorTolerance(anchor_tolerance_);
            slot.SetAnchorPoint(anchor_point_);
            slot.SetRay(ray_);
            slot.SetEnableSeeThrough(see_through_);
            slot.PickVertex();

            XOS::TS::Base::MemBarrier::Store();
        });
    }

    jobs.Wait();

    XOS::TS::Base::MemBarrier::Load();

    for (const auto& s : pickers) {
        if (!s.HasContent()) {
            continue;
        }

        if (s.distance_ > distance_) {
            continue;
        }

        vertex_   = s.vertex_;
        distance_ = s.distance_;
    }

    return vertex_.IsValid();

#endif
}

/**
 * @brief Retrieves the pick edge of the pointer picker parallel.
 * @return True if a matching element was found.
 */
bool PointerPickerParallel::PickEdge() {
    auto count = mesh_->EdgesSize();
    if (count <= 0) {
        return false;
    }

    vertex_     = {};
    edge_       = {};
    edge_point_ = {0, 0, 0};
    distance_   = std::numeric_limits<float>::max();

#ifndef TS_SERIAL
    if (count <= kParallelThreshold) {
#endif

        PointerPicker picker(mesh_);
        picker.SetOcclusion(occlusion_);
        picker.SetMVP(matrix_);
        picker.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
        picker.SetViewportSize(viewport_size_.x, viewport_size_.y);
        picker.SetAnchorTolerance(anchor_tolerance_);
        picker.SetAnchorPoint(anchor_point_);
        picker.SetRay(ray_);
        picker.SetEnableSeeThrough(see_through_);
        picker.PickEdge();

        distance_   = picker.distance_;
        edge_       = picker.edge_;
        edge_point_ = picker.edge_point_;

        return edge_.IsValid();

#ifndef TS_SERIAL
    }

    std::array<PointerPicker, 32> pickers;
    int concurrency = std::min<int>(pickers.size(), XOS::TS::Base::Concurrency());
    XOS::TS::Base::TaskGroup jobs;
    auto                     step = (unsigned int)std::ceil(count / (float)concurrency);

    XOS::TS::Base::MemBarrier::Store();

    for (int i = 0; i < concurrency; ++i) {
        unsigned int s = i * step, c = step;
        if (s + c > count) {
            c = count - s;
        }

        jobs.Run([&, i, s, c] {
            XOS::TS::Base::MemBarrier::Load();

            auto& slot = pickers[i];
            slot.SetMesh(mesh_);
            slot.SetRange(s, c);
            slot.SetOcclusion(occlusion_);
            slot.SetMVP(matrix_);
            slot.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
            slot.SetViewportSize(viewport_size_.x, viewport_size_.y);
            slot.SetAnchorTolerance(anchor_tolerance_);
            slot.SetAnchorPoint(anchor_point_);
            slot.SetRay(ray_);
            slot.SetEnableSeeThrough(see_through_);
            slot.PickEdge();

            XOS::TS::Base::MemBarrier::Store();
        });
    }

    jobs.Wait();

    XOS::TS::Base::MemBarrier::Load();

    for (const auto& s : pickers) {
        if (!s.HasContent()) {
            continue;
        }

        if (s.distance_ > distance_) {
            continue;
        }

        distance_   = s.distance_;
        edge_       = s.edge_;
        edge_point_ = s.edge_point_;
    }

    return edge_.IsValid();

#endif
}

bool PointerPickerParallel::HasContent() const {
    return vertex_.IsValid() || edge_.IsValid();
}

Vertex PointerPickerParallel::V() const {
    return vertex_;
}

Edge PointerPickerParallel::E() const {
    return edge_;
}

const glm::vec3& PointerPickerParallel::PointOnEdge() const {
    return edge_point_;
}

}
