/**
 * @file transform.cc
 * @brief Composes rotation order, pre/post rotations and authoring pivots.
 */

#include "transform.h"
#include "graph.h"

#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Translate a standalone affine matrix.
 * @param value Source value used by the conversion or output written by the reader.
 * @return Translation matrix for the input vector.
 */
glm::mat4 Translate(glm::vec3 value) {
    return glm::translate(glm::mat4{1}, value);
}

}  // namespace

/**
 * @brief Read the three numeric components of an authored property.
 * @param object Parsed FBX object whose authored properties are inspected.
 * @param name Authoring name used to look up the property or target.
 * @param fallback Value used when the authored field is absent or unusable.
 * @return Authored three-component vector, with fallback components when absent.
 */
glm::vec3 Vector(const Element& object, std::string_view name, glm::vec3 fallback) {
    const auto* field = Property(object, name);
    if (!field || field->values_.size() < 3) {
        return fallback;
    }
    const auto first = field->values_.size() - 3;
    return {field->Number(first), field->Number(first + 1), field->Number(first + 2)};
}

/**
 * @brief Construct an FBX extrinsic Euler rotation from degrees and RotationOrder.
 * @param degrees Euler angles in degrees.
 * @param order FBX Euler rotation order.
 * @return Matrix for the requested FBX Euler angles and rotation order.
 */
glm::mat4 Rotation(glm::vec3 degrees, int order) {
    constexpr std::array<std::array<unsigned, 3>, 6> axisOrder{
        {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}, {1, 0, 2}, {2, 0, 1}, {2, 1, 0}}
    };
    // Spherical rotation is uncommon and is not equivalent to an Euler sequence.
    if (order < 0 || static_cast<std::size_t>(order) >= axisOrder.size()) {
        throw std::invalid_argument("Unsupported FBX Euler rotation order");
    }
    const auto radians = glm::radians(degrees);
    glm::mat4  rotation{1};
    for (const auto axis : axisOrder[order]) {
        glm::vec3 basis{};
        basis[axis] = 1;
        rotation    = glm::rotate(glm::mat4{1}, radians[axis], basis) * rotation;
    }
    return rotation;
}

/**
 * @brief Cache TRS defaults and compose the constant parts of the FBX pivot chain.
 * @param model Original FBX model.
 * @return Parameters used for every sample of the model's local transform.
 */
TransformSource ReadTransformSource(const Element& model) {
    const auto rotationPivot = Vector(model, "RotationPivot");
    const auto scalePivot    = Vector(model, "ScalingPivot");
    return {
        Vector(model, "Lcl Translation"),
        Vector(model, "Lcl Rotation"),
        Vector(model, "Lcl Scaling", {1, 1, 1}),
        static_cast<int>(Number(model, "RotationOrder", 0)),
        glm::mat3{Rotation(Vector(model, "PreRotation"), 0)},
        glm::transpose(glm::mat3{Rotation(Vector(model, "PostRotation"), 0)}),
        Vector(model, "RotationOffset") + rotationPivot,
        -rotationPivot + Vector(model, "ScalingOffset") + scalePivot,
        scalePivot};
}

/**
 * @brief Apply the animated Euler orientation between the constant joint orientations.
 * @param source Cached transform properties of the model.
 * @param rotation Euler angles in degrees.
 * @return Composed local rotation basis.
 */
glm::mat3 LocalRotation(const TransformSource& source, glm::vec3 rotation) {
    return source.pre_ * glm::mat3{Rotation(rotation, source.order_)} * source.inverse_post_;
}

/**
 * @brief Transform the origin through the authored scale and rotation pivots.
 * @param source Cached transform properties of the model.
 * @param translation Editable local translation.
 * @param rotation Local rotation basis.
 * @param scale Editable signed scale.
 * @return Composed local position.
 */
glm::vec3 LocalTranslation(
    const TransformSource& source,
    glm::vec3              translation,
    const glm::mat3&       rotation,
    glm::vec3              scale) {
    return translation + source.outer_offset_ +
           rotation * (source.inner_offset_ - scale * source.scale_pivot_);
}

/**
 * @brief Compose the base local transform from the same affine factors used for animation.
 * @param source Cached transform properties of the model.
 * @return Local node matrix in source coordinates.
 */
glm::mat4 LocalMatrix(const TransformSource& source) {
    const auto basis  = LocalRotation(source, source.rotation_);
    auto       matrix = glm::scale(glm::mat4{basis}, source.scale_);
    matrix[3] = glm::vec4{LocalTranslation(source, source.translation_, basis, source.scale_), 1};
    return matrix;
}

/**
 * @brief Return the mesh-only transform that does not affect the model's children.
 * @param model FBX model whose attachments or authored transforms are used.
 * @return Geometry-space matrix applied to attached meshes only.
 */
glm::mat4 GeometricMatrix(const Element& model) {
    return Translate(Vector(model, "GeometricTranslation")) *
           Rotation(
               Vector(model, "GeometricRotation"),
               static_cast<int>(Number(model, "RotationOrder", 0))) *
           glm::scale(glm::mat4{1}, Vector(model, "GeometricScaling", {1, 1, 1}));
}

/**
 * @brief Return an NXR column-major matrix with no dependence on GLM alignment options.
 * @param matrix Matrix whose components are copied to the output representation.
 * @return Sixteen floating-point components in column-major order.
 */
std::array<float, 16> MatrixArray(const glm::mat4& matrix) {
    std::array<float, 16> values{};
    std::copy_n(glm::value_ptr(matrix), values.size(), values.begin());
    return values;
}

}  // namespace XOS::Nerion::Detail::fbx
