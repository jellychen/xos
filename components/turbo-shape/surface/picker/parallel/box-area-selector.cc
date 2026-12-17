/**
 * @file box-area-selector.cc
 * @brief Box area selector for halfedge mesh.
 */

#include "box-area-selector.h"

#include "base/parallel/parallel.h"
#include "base/containers/mem-barrier.h"

namespace XOS::TS::Surface {

constexpr static size_t kParallelThreshold = 4096;

/**
 * @brief Initializes the box area selector parallel from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::invalid_argument BoxAreaSelectorParallel mesh is invalid.
 */
BoxAreaSelectorParallel::BoxAreaSelectorParallel(Mesh* mesh) : mesh_(mesh) {
    if (!mesh_) {
        throw std::invalid_argument("BoxAreaSelectorParallel mesh is invalid");
    }
}

/**
 * @brief Sets the clipping interval used by visibility tests.
 * @param near Near clipping distance.
 * @param far Far clipping distance.
 */
void BoxAreaSelectorParallel::SetCameraFrustumNearAndFar(float near, float far) {
    camear_frustum_near_and_far_.x = near;
    camear_frustum_near_and_far_.y = far;
}

/**
 * @brief Updates the MVP matrix.
 * @param matrix Transformation matrix.
 */
void BoxAreaSelectorParallel::SetMVPMatrix(const glm::mat4& matrix) {
    matrix_ = matrix;
}

/**
 * @brief Updates the box.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 */
void BoxAreaSelectorParallel::SetBox(const glm::vec2& a, const glm::vec2& b) {
    box_min_ = a;
    box_max_ = b;
}

/**
 * @brief Sets the depth source used to discard hidden candidates.
 * @param occlusion Occlusion test settings.
 */
void BoxAreaSelectorParallel::SetOcclusion(const Occlusion* occlusion) {
    occlusion_ = occlusion;
}

/**
 * @brief Checks whether occluded elements are eligible for selection.
 * @return True when the box area selector parallel is see through.
 */
bool BoxAreaSelectorParallel::IsSeeThrough() const {
    return see_through_;
}

/**
 * @brief Selects whether picking can reach occluded geometry.
 * @param enable Whether the option is enabled.
 */
void BoxAreaSelectorParallel::SetEnableSeeThrough(bool enable) {
    see_through_ = enable;
}

std::vector<Vertex> BoxAreaSelectorParallel::PickVertices() {
    size_t count = mesh_->VerticesSize();
    if (count <= 0) {
        return {};
    }

#ifndef TS_SERIAL
    if (count <= kParallelThreshold) {
#endif

        BoxAreaSelector selector(mesh_);
        selector.SetMVPMatrix(matrix_);
        selector.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
        selector.SetBox(box_min_, box_max_);
        selector.SetOcclusion(occlusion_);
        selector.SetEnableSeeThrough(see_through_);
        selector.PickVertices();
        return std::move(selector.v_);

#ifndef TS_SERIAL
    }

    std::array<BoxAreaSelector, 32> selectors;
    int concurrency = std::min<int>(selectors.size(), XOS::TS::Base::Concurrency());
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

            auto& slot = selectors[i];
            slot.SetMesh(mesh_);
            slot.SetRange(s, c);
            slot.SetMVPMatrix(matrix_);
            slot.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
            slot.SetBox(box_min_, box_max_);
            slot.SetOcclusion(occlusion_);
            slot.SetEnableSeeThrough(see_through_);
            slot.PickVertices();

            XOS::TS::Base::MemBarrier::Store();
        });
    }

    jobs.Wait();

    XOS::TS::Base::MemBarrier::Load();

    size_t verticesCount = 0;
    for (const auto& s : selectors) {
        verticesCount += s.v_.size();
    }

    if (verticesCount == 0) {
        return {};
    }

    std::vector<Vertex> vertices;
    vertices.reserve(verticesCount);
    for (const auto& s : selectors) {
        std::copy(s.v_.begin(), s.v_.end(), std::back_inserter(vertices));
    }

    return vertices;

#endif
}

std::vector<Edge> BoxAreaSelectorParallel::PickEdegs() {
    size_t count = mesh_->EdgesSize();
    if (count <= 0) {
        return {};
    }

#ifndef TS_SERIAL
    if (count <= kParallelThreshold) {
#endif

        BoxAreaSelector selector(mesh_);
        selector.SetMVPMatrix(matrix_);
        selector.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
        selector.SetBox(box_min_, box_max_);
        selector.SetOcclusion(occlusion_);
        selector.SetEnableSeeThrough(see_through_);
        selector.PickEdegs();
        return std::move(selector.e_);

#ifndef TS_SERIAL
    }

    std::array<BoxAreaSelector, 32> selectors;
    int concurrency = std::min<int>(selectors.size(), XOS::TS::Base::Concurrency());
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

            auto& slot = selectors[i];
            slot.SetMesh(mesh_);
            slot.SetRange(s, c);
            slot.SetMVPMatrix(matrix_);
            slot.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
            slot.SetBox(box_min_, box_max_);
            slot.SetOcclusion(occlusion_);
            slot.SetEnableSeeThrough(see_through_);
            slot.PickEdegs();

            XOS::TS::Base::MemBarrier::Store();
        });
    }

    jobs.Wait();

    XOS::TS::Base::MemBarrier::Load();

    size_t edgesCount = 0;
    for (const auto& s : selectors) {
        edgesCount += s.e_.size();
    }

    if (edgesCount == 0) {
        return {};
    }

    std::vector<Edge> edges;
    edges.reserve(edgesCount);
    for (const auto& s : selectors) {
        std::copy(s.e_.begin(), s.e_.end(), std::back_inserter(edges));
    }

    return edges;

#endif
}

/**
 * @brief Retrieves the pick faces of the box area selector parallel.
 * @return Pick faces.
 */
std::vector<Face> BoxAreaSelectorParallel::PickFaces() {
    size_t count = mesh_->FacesSize();

#ifndef TS_SERIAL
    if (count <= kParallelThreshold) {
#endif

        BoxAreaSelector selector(mesh_);
        selector.SetMVPMatrix(matrix_);
        selector.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
        selector.SetBox(box_min_, box_max_);
        selector.SetOcclusion(occlusion_);
        selector.SetEnableSeeThrough(see_through_);
        selector.PickFaces();
        return std::move(selector.f_);

#ifndef TS_SERIAL
    }

    std::array<BoxAreaSelector, 32> selectors;
    int concurrency = std::min<int>(selectors.size(), XOS::TS::Base::Concurrency());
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

            auto& slot = selectors[i];
            slot.SetMesh(mesh_);
            slot.SetRange(s, c);
            slot.SetMVPMatrix(matrix_);
            slot.SetCameraFrustumNearAndFar(camear_frustum_near_and_far_);
            slot.SetBox(box_min_, box_max_);
            slot.SetOcclusion(occlusion_);
            slot.SetEnableSeeThrough(see_through_);
            slot.PickFaces();

            XOS::TS::Base::MemBarrier::Store();
        });
    }

    jobs.Wait();

    XOS::TS::Base::MemBarrier::Load();

    size_t facesCount = 0;
    for (const auto& s : selectors) {
        facesCount += s.f_.size();
    }

    if (facesCount == 0) {
        return {};
    }

    std::vector<Face> faces;
    faces.reserve(facesCount);
    for (const auto& s : selectors) {
        std::copy(s.f_.begin(), s.f_.end(), std::back_inserter(faces));
    }

    return faces;

#endif
}

}
