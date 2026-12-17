/**
 * @file csg-polygon.cc
 * @brief Lazy transforms preserve source precision through repeated placement and reset.
 */

#include "csg-polygon.h"

#include "csg-polygon-mesh-adapter.h"

namespace XOS::TS {
namespace {

/**
 * @brief Projects a model-space point onto the target geometry.
 * @param matrix Transformation matrix.
 * @param point Point in model coordinates.
 * @return Projected point in the target coordinate frame.
 * @throws std::domain_error Singular homogeneous solid transform.
 */
glm::dvec3 Project(const glm::dmat4& matrix, const glm::dvec3& point) {
    auto result = matrix * glm::dvec4(point, 1.0);
    if (!std::isfinite(result.w) || result.w == 0.0) {
        throw std::domain_error("Singular homogeneous solid transform");
    }

    return glm::dvec3(result) / result.w;
}
}

/**
 * @brief Initializes the CSG polygon with its default state.
 */
CsgPolygon::CsgPolygon() = default;

/**
 * @brief Releases the resources held by this CSG polygon.
 */
CsgPolygon::~CsgPolygon() = default;

/**
 * @brief Transfers the CSG polygon state from another instance.
 * @param other Instance whose contents can be moved.
 */
CsgPolygon::CsgPolygon(CsgPolygon&& other) noexcept {
    *this = std::move(other);
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
CsgPolygon& CsgPolygon::operator=(CsgPolygon&& other) noexcept {
    if (this != &other) {
        boundary_          = std::move(other.boundary_);
        current_transform_ = std::exchange(other.current_transform_, glm::dmat4(1.0));
    }

    return *this;
}

/**
 * @brief Checks whether the CSG polygon contains no elements.
 * @return True when the active range is empty.
 */
bool CsgPolygon::Empty() const noexcept {
    return FacesCount() == 0;
}

/**
 * @brief Counts the stored vertices.
 * @return Number of active vertices.
 */
size_t CsgPolygon::VerticesCount() const noexcept {
    return boundary_ ? boundary_->points_.size() : 0;
}

/**
 * @brief Counts the stored polygons.
 * @return Number of active polygons.
 */
size_t CsgPolygon::FacesCount() const noexcept {
    return boundary_ ? boundary_->Count() : 0;
}

/**
 * @brief Resets the transform.
 */
void CsgPolygon::ResetTransform() {
    current_transform_ = glm::dmat4(1.0);
}

/**
 * @brief Updates the transform.
 * @param mat4 Mat4.
 * @return True on success, false if the input or operation is invalid.
 */
bool CsgPolygon::SetTransform(const glm::mat4& mat4) {
    const double determinant = glm::determinant(glm::dmat4(mat4));
    if (!boundary_ || !std::isfinite(determinant) || determinant == 0) {
        return false;
    }
    current_transform_ = mat4;
    return true;
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param mat4 Mat4.
 * @return True if the requested operation succeeds.
 */
bool CsgPolygon::Transform(const glm::mat4& mat4) {
    const auto next        = glm::dmat4(mat4) * current_transform_;
    const auto determinant = glm::determinant(next);
    if (!boundary_ || !std::isfinite(determinant) || determinant == 0) {
        return false;
    }
    current_transform_ = next;
    return true;
}

/**
 * @brief Updates the transform with parameters.
 * @return True on success, false if the input or operation is invalid.
 */
bool CsgPolygon::SetTransformWithParameters() {
    auto* context = ParametersScoped::Default();
    return context && SetTransform(context->arr_mat4_[0]);
}

/**
 * @brief Transforms the with scoped parameters.
 * @return True if the requested operation succeeds.
 */
bool CsgPolygon::TransformWithScopedParameters() {
    auto* context = ParametersScoped::Default();
    return context && Transform(context->arr_mat4_[0]);
}

/**
 * @brief Retrieves the materialize of the CSG polygon.
 * @return Shared ownership of the resulting boundary.
 */
std::shared_ptr<const Detail::Boundary> CsgPolygon::Materialize() const {
    if (!boundary_ || current_transform_ == glm::dmat4(1.0)) {
        return boundary_;
    }
    auto result = std::make_shared<Detail::Boundary>(*boundary_);
    for (auto& point : result->points_) {
        point = Project(current_transform_, point);
    }
    if (glm::determinant(current_transform_) < 0.0) {
        for (size_t f = 0; f < result->Count(); ++f) {
            std::reverse(
                result->corners_.begin() + result->offsets_[f],
                result->corners_.begin() + result->offsets_[f + 1]);
        }
    }

    return result;
}

/**
 * @brief Emits indexed vertices and polygon loops through the supplied adapter.
 * @param adapter Adapter.
 * @return True if the requested operation succeeds.
 */
bool CsgPolygon::LoopAsMeshSoup(CsgPolygonMeshAdapter* adapter) const {
    if (!adapter || !boundary_) {
        return false;
    }
    const auto data = Materialize();
    adapter->ReserveVertices(data->points_.size());
    for (const auto& p : data->points_) {
        adapter->NewVertex(p.x, p.y, p.z);
    }

    for (size_t f = 0; f < data->Count(); ++f) {
        const auto face = data->Loop(f);
        adapter->NewFace(face.data(), static_cast<unsigned>(face.size()));
    }

    return true;
}
}
