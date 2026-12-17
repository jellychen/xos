/**
 * @file picker.cc
 * @brief Picker for halfedge mesh.
 */

#include "picker.h"

#include "base/parallel/parallel.h"
#include "base/containers/mem-barrier.h"

namespace XOS::TS::Surface {

/**
 * @brief Minimum element count before work is split between worker threads.
 */
constexpr static size_t kParallelThreshold = 4096;

/**
 * @brief Initializes the picker parallel from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::invalid_argument PickerParallel mesh is invalid.
 */
PickerParallel::PickerParallel(Mesh* mesh) : mesh_(mesh) {
    if (nullptr == mesh_) {
        throw std::invalid_argument("PickerParallel mesh is invalid");
    }
}

/**
 * @brief Updates the ray.
 * @param ray Query ray in model coordinates.
 */
void PickerParallel::SetRay(const XOS::TS::Math3D::Ray& ray) {
    ray_ = ray;
}

/**
 * @brief Tests the current selection query against the supplied geometry.
 * @return True if a matching element was found.
 */
bool PickerParallel::Pick() {
    auto count = mesh_->FacesSize();

#ifndef TS_SERIAL
    if (count <= kParallelThreshold) {
#endif

        Picker picker(mesh_);
        auto   s              = picker.PickFace(ray_);
        face_intersect_point_ = picker.GetIntersectPoint();
        face_normal_          = picker.GetIntersectNormal();
        face_                 = picker.GetFace();
        face_min_distance_    = picker.GetDistance();
        return face_.IsValid();

#ifndef TS_SERIAL
    }

    std::array<Picker, 32> pickers;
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
            slot.PickFace(ray_);

            XOS::TS::Base::MemBarrier::Store();
        });

        jobs.Wait();

        XOS::TS::Base::MemBarrier::Load();
    }

    face_intersect_point_ = {0, 0, 0};
    face_normal_          = {0, 0, 0};
    face_                 = {};
    face_min_distance_    = std::numeric_limits<float>::max();

    for (const auto& s : pickers) {
        if (!s.HasPickFace()) {
            continue;
        }

        if (s.GetDistance() > face_min_distance_) {
            continue;
        }

        face_intersect_point_ = s.GetIntersectPoint();
        face_normal_          = s.GetIntersectNormal();
        face_                 = s.GetFace();
        face_min_distance_    = s.GetDistance();
    }

    return face_.IsValid();

#endif
}

bool PickerParallel::HasPickFace() const {
    return face_.IsValid();
}

Face PickerParallel::GetFace() const {
    return face_;
}

float PickerParallel::GetDistance() const {
    return face_min_distance_;
}

const glm::vec3& PickerParallel::GetIntersectPoint() const {
    return face_intersect_point_;
}

const glm::vec3& PickerParallel::GetIntersectNormal() const {
    return face_normal_;
}

}
