/**
 * @file picker.cc
 * @brief Picker for halfedge mesh.
 */

#include "picker.h"

#include "base/math/spatial/aabb/box.h"

namespace XOS::TS::Surface {

/**
 * @brief Initializes the picker from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 */
Picker::Picker(Mesh* mesh) : mesh_(mesh) {
}

/**
 * @brief Selects the surface mesh used by subsequent operations.
 * @param mesh Surface mesh borrowed for the operation.
 */
void Picker::SetMesh(Mesh* mesh) {
    mesh_ = mesh;
}

/**
 * @brief Updates the range.
 * @param start Initial position or index.
 * @param count Number of entries to process.
 */
void Picker::SetRange(uint32_t start, uint32_t count) {
    start_ = start;
    count_ = count;
}

/**
 * @brief Finds the face under the supplied picking ray.
 * @param ray Query ray in model coordinates.
 * @return True if a matching element was found.
 */
bool Picker::PickFace(const XOS::TS::Math3D::Ray& ray) {
    face_min_distance_    = std::numeric_limits<float>::max();
    face_normal_          = {0, 0, 0};
    face_                 = {};
    face_intersect_point_ = {0, 0, 0};

    if (!mesh_ || 0 == count_) {
        return false;
    }

    auto size = mesh_->FacesSize();
    if (0 == size) {
        return false;
    }

    for (decltype(start_) i = start_; i < start_ + count_ && i < size; ++i) {
        Face f(i);
        if (mesh_->IsDeleted(f)) {
            continue;
            ;
        }

        if (!PickFace(ray, f)) {
            continue;
        }

        if (distance_ < face_min_distance_) {
            face_intersect_point_ = v3_0_;
            face_normal_          = v3_1_;
            face_                 = f;
            face_min_distance_    = distance_;
        }
    }

    return face_.IsValid();
}

/**
 * @brief Checks for pick face.
 * @return True if pick face is available.
 */
bool Picker::HasPickFace() const {
    return face_.IsValid();
}

/**
 * @brief Retrieves the face.
 * @return Handle of the requested face.
 */
Face Picker::GetFace() const {
    return face_;
}

/**
 * @brief Measures the distance in model coordinates.
 * @return Distance.
 */
float Picker::GetDistance() const {
    return face_min_distance_;
}

/**
 * @brief Retrieves the intersect point.
 * @return Borrowed intersect point reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& Picker::GetIntersectPoint() const {
    return face_intersect_point_;
}

/**
 * @brief Finds the face under the supplied picking ray.
 * @param ray Query ray in model coordinates.
 * @param face Face to process.
 * @return True if a matching element was found.
 */
bool Picker::PickFace(const XOS::TS::Math3D::Ray& ray, Face& face) {
    XOS::TS::Math3D::AABB::Box box;
    size_t                     verticesCount = 0;
    for (auto h : mesh_->Halfedges(face)) {
        ++verticesCount;
        const auto t = ToGLM(mesh_->GetPosition(mesh_->ToVertex(h)));
        box.UpdateMinMax(t);
    }

    if (verticesCount < 3 || !ray.Intersect(box)) {
        return false;
    }

    if (3 == verticesCount) {
        auto relative = XOS::TS::Math3D::Ray::RELATIVE::Z;
        for (auto h : mesh_->Halfedges(face)) {
            auto s = ToGLM(mesh_->GetPosition(mesh_->FromVertex(h)));
            auto t = ToGLM(mesh_->GetPosition(mesh_->ToVertex(h)));
            if (XOS::TS::Math::Equals(s, t)) {
                continue;
            }

            auto r = ray.CalcRelative(s, t);
            if (XOS::TS::Math3D::Ray::RELATIVE::Z == r) {
                continue;
            } else {
                if (XOS::TS::Math3D::Ray::RELATIVE::Z == relative) {
                    relative = r;
                } else if (relative != r) {
                    return false;
                }
            }
        }
    } else {
        picker_polygon_.Reset();
        for (auto h : mesh_->Halfedges(face)) {
            const auto t = ToGLM(mesh_->GetPosition(mesh_->ToVertex(h)));
            picker_polygon_.PushVertex(t);
        }

        if (!picker_polygon_.Intersect(ray)) {
            return false;
        }
    }

    auto plane = ApproximatePlane(*mesh_, face);
    ray.Intersect(plane, &v3_0_, false);
    v3_1_     = plane.GetNormal();
    distance_ = glm::distance(v3_0_, ray.Origin());
    return true;
}

/**
 * @brief Retrieves the intersect normal.
 * @return Borrowed intersect normal reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& Picker::GetIntersectNormal() const {
    return face_normal_;
}

}
