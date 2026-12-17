/**
 * @file box-area-selector.cc
 * @brief Box area selector for halfedge mesh.
 */

#include "box-area-selector.h"

#include "occlusion.h"

namespace XOS::TS::Surface {

#ifndef _DEPTH

#endif

/**
 * @brief Initializes the box area selector from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 */
BoxAreaSelector::BoxAreaSelector(Mesh* mesh) : mesh_(mesh) {
}

/**
 * @brief Selects the surface mesh used by subsequent operations.
 * @param mesh Surface mesh borrowed for the operation.
 */
void BoxAreaSelector::SetMesh(Mesh* mesh) {
    mesh_ = mesh;
}

/**
 * @brief Updates the range.
 * @param start Initial position or index.
 * @param count Number of entries to process.
 */
void BoxAreaSelector::SetRange(uint32_t start, uint32_t count) {
    start_ = start;
    count_ = count;
}

/**
 * @brief Updates the MVP matrix.
 * @param matrix Transformation matrix.
 */
void BoxAreaSelector::SetMVPMatrix(const glm::mat4& matrix) {
    matrix_ = matrix;
}

/**
 * @brief Sets the clipping interval used by visibility tests.
 * @param near Near clipping distance.
 * @param far Far clipping distance.
 */
void BoxAreaSelector::SetCameraFrustumNearAndFar(float near, float far) {
    camear_frustum_near_and_far_ = glm::vec2(near, far);
}

/**
 * @brief Updates the box.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 */
void BoxAreaSelector::SetBox(const glm::vec2& a, const glm::vec2& b) {
    box_min_.x = std::min<float>(a.x, b.x);
    box_min_.y = std::min<float>(a.y, b.y);
    box_max_.x = std::max<float>(a.x, b.x);
    box_max_.y = std::max<float>(a.y, b.y);
}

/**
 * @brief Sets the depth source used to discard hidden candidates.
 * @param occlusion Occlusion test settings.
 */
void BoxAreaSelector::SetOcclusion(const Occlusion* occlusion) {
    occlusion_ = occlusion;
}

/**
 * @brief Checks whether occluded elements are eligible for selection.
 * @return True when the box area selector is see through.
 */
bool BoxAreaSelector::IsSeeThrough() const {
    return see_through_;
}

/**
 * @brief Selects whether picking can reach occluded geometry.
 * @param enable Whether the option is enabled.
 */
void BoxAreaSelector::SetEnableSeeThrough(bool enable) {
    see_through_ = enable;
}

/**
 * @brief Retrieves the pick vertices of the box area selector.
 * @return Borrowed pick vertices reference, valid while the underlying storage is unchanged.
 */
const std::vector<Vertex>& BoxAreaSelector::PickVertices() {
    v_.clear();

    auto size = std::min<size_t>(mesh_->VerticesSize(), start_ + count_);
    for (decltype(start_) i = start_; i < size; ++i) {
        Vertex v(i);
        if (mesh_->IsDeleted(v)) {
            continue;
        }

        if (IsSelected(ToGLM(mesh_->GetPosition(v)))) {
            v_.emplace_back(v);
        }
    }

    return v_;
}

/**
 * @brief Retrieves the pick edegs of the box area selector.
 * @return Borrowed pick edegs reference, valid while the underlying storage is unchanged.
 */
const std::vector<Edge>& BoxAreaSelector::PickEdegs() {
    e_.clear();

    auto size = std::min<size_t>(mesh_->EdgesSize(), start_ + count_);
    for (decltype(start_) i = start_; i < size; ++i) {
        Edge e(i);
        if (mesh_->IsDeleted(e)) {
            continue;
        }

        const auto h  = mesh_->GetHalfedge(e, 0);
        const auto p0 = ToGLM(mesh_->GetPosition(mesh_->Target(h)));
        if (IsSelected(p0)) {
            e_.emplace_back(e);
            continue;
        }

        const auto p1 = ToGLM(mesh_->GetPosition(mesh_->Source(h)));
        if (IsSelected(p1)) {
            e_.emplace_back(e);
            continue;
        }

        if (IsSelected((p0 + p1) * 0.5f)) {
            e_.emplace_back(e);
            continue;
        }
    }

    return e_;
}

/**
 * @brief Retrieves the pick faces of the box area selector.
 * @return Borrowed pick faces reference, valid while the underlying storage is unchanged.
 */
const std::vector<Face>& BoxAreaSelector::PickFaces() {
    f_.clear();

    auto size = std::min<size_t>(mesh_->FacesSize(), start_ + count_);
    for (decltype(start_) i = start_; i < size; ++i) {
        Face f(i);
        if (mesh_->IsDeleted(f)) {
            continue;
        }

        if (!occlusion_ || see_through_) {
            auto pn = ToNDC(ToGLM(FaceCenter(*mesh_, f)));
            if (IsInBoxNDC(glm::vec2(pn.x, pn.y))) {
                f_.emplace_back(f);
            }
            continue;
        }

        {
            glm::vec3 center = {0, 0, 0};
            size_t    count  = 0;
            bool      added  = false;

            for (const auto& v : mesh_->Vertices(f)) {
                auto p = ToGLM(mesh_->GetPosition(v));
                if (IsSelected(p)) {
                    f_.emplace_back(f);
                    added = true;
                    break;
                } else {
                    center += p;
                    count++;
                }
            }

            if (!added) {
                center *= (1.0f / count);
                if (IsSelected(center)) {
                    f_.emplace_back(f);
                    continue;
                }
            }
        }
    }

    return f_;
}

/**
 * @brief Converts the input to ndc.
 * @param point Point in model coordinates.
 * @return Computed vec3.
 */
glm::vec3 BoxAreaSelector::ToNDC(const glm::vec3& point) const {
    auto p0 = glm::vec4(point, 1.0);
    auto p1 = matrix_ * p0;
    auto s0 = 1.0f / p1.w;
    auto x  = p1.x * s0;
    auto y  = p1.y * s0;
    auto z  = p1.z * s0;
    return glm::vec3(x, y, z);
}

/**
 * @brief Tests whether the box area selector is selected.
 * @param position Position in model coordinates.
 * @return True when the box area selector is selected.
 */
bool BoxAreaSelector::IsSelected(const glm::vec3& position) const {
    auto p0 = glm::vec4(position, 1.0);
    auto p1 = matrix_ * p0;
    auto x  = p1.x / p1.w;
    auto y  = p1.y / p1.w;
    auto z  = p1.z / p1.w;

    if (x > box_max_.x || x < box_min_.x || y > box_max_.y || y < box_min_.y) {
        return false;
    }

    if (!occlusion_ || see_through_) {
        return true;
    }

    const auto near = camear_frustum_near_and_far_.x;
    const auto far  = camear_frustum_near_and_far_.y;

    return (z + 1.0f) * 0.5f <= occlusion_->Pick(x, y);
}

/**
 * @brief Tests whether the box area selector is in box ndc.
 * @param position Position in model coordinates.
 * @return True when the box area selector is in box ndc.
 */
bool BoxAreaSelector::IsInBoxNDC(const glm::vec2& position) const {
    const auto& x = position.x;
    const auto& y = position.y;

    if (x > box_max_.x || x < box_min_.x || y > box_max_.y || y < box_min_.y) {
        return false;
    }

    return true;
}

/**
 * @brief Tests whether the box area selector is not obstructed ndc.
 * @param position Position in model coordinates.
 * @return True when the box area selector is not obstructed ndc.
 */
bool BoxAreaSelector::IsNotObstructedNDC(const glm::vec3& position) const {
    if (!occlusion_ || see_through_) {
        return true;
    }

    const auto& x = position.x;
    const auto& y = position.y;
    const auto& z = position.z;

    const auto near = camear_frustum_near_and_far_.x;
    const auto far  = camear_frustum_near_and_far_.y;

    return (z + 1.0f) * 0.5f <= occlusion_->Pick(x, y);
}

/**
 * @brief Tests whether the box area selector is selected ndc.
 * @param position Position in model coordinates.
 * @return True when the box area selector is selected ndc.
 */
bool BoxAreaSelector::IsSelectedNDC(const glm::vec3& position) const {
    const auto& x = position.x;
    const auto& y = position.y;
    const auto& z = position.z;

    if (x > box_max_.x || x < box_min_.x || y > box_max_.y || y < box_min_.y) {
        return false;
    }

    if (!occlusion_ || see_through_) {
        return true;
    }

    const auto near = camear_frustum_near_and_far_.x;
    const auto far  = camear_frustum_near_and_far_.y;

    return (z + 1.0f) * 0.5f <= occlusion_->Pick(x, y);
}

}
