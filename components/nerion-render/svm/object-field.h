/**
 * @file object-field.h
 * @brief Name the per-placement scalar inputs to the material compiler.
 */

#ifndef NXR_RENDER_SVM_OBJECT_FIELD_H
#define NXR_RENDER_SVM_OBJECT_FIELD_H

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Scalar Object Info components followed by affine matrix bindings.
 */
enum class ObjectField : unsigned {
    /**
     * @brief World origin X.
     */
    X,
    /**
     * @brief World origin Y.
     */
    Y,
    /**
     * @brief World origin Z.
     */
    Z,
    /**
     * @brief Display red.
     */
    RED,
    /**
     * @brief Display green.
     */
    GREEN,
    /**
     * @brief Display blue.
     */
    BLUE,
    /**
     * @brief Display alpha.
     */
    ALPHA,
    /**
     * @brief Object pass index.
     */
    OBJECT_INDEX,
    /**
     * @brief Material pass index.
     */
    MATERIAL_INDEX,
    /**
     * @brief Stable placement variation.
     */
    RANDOM,
    /**
     * @brief Orientation of the instance axes, used to recover UV handedness.
     */
    ORIENTATION,
    /**
     * @brief One-based graph slot of the mesh's primary UV layer, or zero if unmatched.
     */
    UV_LAYER,
    /**
     * @brief Scene radius resolved only for an unconnected zero AO distance.
     */
    OCCLUSION_DISTANCE,
    /**
     * @brief Object coordinates to world coordinates.
     */
    MODEL,
    /**
     * @brief World coordinates to object coordinates.
     */
    INVERSE_MODEL,
    /**
     * @brief World coordinates to positive-Z camera coordinates.
     */
    VIEW,
    /**
     * @brief Positive-Z camera coordinates to world coordinates.
     */
    INVERSE_VIEW,
    /**
     * @brief Object coordinates directly to positive-Z camera coordinates.
     */
    MODEL_VIEW,
    /**
     * @brief Positive-Z camera coordinates directly to object coordinates.
     */
    INVERSE_MODEL_VIEW,
    /**
     * @brief Rest position to the unprojected radial direction around local X.
     */
    RADIAL_X,
    /**
     * @brief Rest position to the unprojected radial direction around local Y.
     */
    RADIAL_Y,
    /**
     * @brief Re-express a transformed UV derivative using the normal transform.
     */
    UV_NORMAL,
    /**
     * @brief Per-axis scale and translation from rest positions to texture coordinates.
     */
    GENERATED,
    /**
     * @brief Named attributes follow the fixed placement data in graph slot order.
     */
    ATTRIBUTE,
    /**
     * @brief Named property that may change for each individual instance.
     */
    INSTANCE_ATTRIBUTE,
    /**
     * @brief Number of bits needed by the demand mask.
     */
    COUNT
};

/**
 * @brief Locate a field in the scalar binding array.
 * @param field Scalar, affine matrix or the end sentinel.
 * @return Offset in floats, reserving three rows of four coefficients per transform.
 */
constexpr unsigned ObjectOffset(ObjectField field) noexcept {
    constexpr unsigned kScalars = static_cast<unsigned>(ObjectField::MODEL);
    const auto         index    = static_cast<unsigned>(field);
    return index < kScalars ? index : kScalars + 12u * (index - kScalars);
}

/**
 * @brief Placement and view data captured independently of the authored scene.
 */
using ObjectValues = std::array<float, ObjectOffset(ObjectField::ATTRIBUTE)>;

/**
 * @brief Four component sources plus alpha bias and scalar conversion.
 */
inline constexpr unsigned kAttributeStride = 6;

/**
 * @brief Select one live field in the graph demand mask.
 * @param field Object Info scalar or complete transform matrix.
 * @return Bit corresponding to that component.
 */
constexpr unsigned ObjectBit(ObjectField field) noexcept {
    return 1u << static_cast<unsigned>(field);
}

/**
 * @brief Matrix slots that depend on the active object or instance.
 */
inline constexpr unsigned kModelFields =
    ObjectBit(ObjectField::MODEL) | ObjectBit(ObjectField::INVERSE_MODEL) |
    ObjectBit(ObjectField::MODEL_VIEW) | ObjectBit(ObjectField::INVERSE_MODEL_VIEW) |
    ObjectBit(ObjectField::RADIAL_X) | ObjectBit(ObjectField::RADIAL_Y) |
    ObjectBit(ObjectField::UV_NORMAL);

/**
 * @brief Only these fields can differ across placements of a single InstancedMesh.
 */
inline constexpr unsigned kPlacementFields =
    ObjectBit(ObjectField::X) | ObjectBit(ObjectField::Y) | ObjectBit(ObjectField::Z) |
    ObjectBit(ObjectField::RANDOM) | ObjectBit(ObjectField::ORIENTATION) | kModelFields |
    ObjectBit(ObjectField::INSTANCE_ATTRIBUTE);

}  // namespace XOS::Nerion::Detail

#endif
