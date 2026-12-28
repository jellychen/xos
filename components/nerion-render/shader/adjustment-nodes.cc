/**
 * @file adjustment-nodes.cc
 * @brief Declare editable color and coordinate operations on a material graph.
 */

#include "shader-graph.h"

#include <vector>

namespace XOS::Nerion {

/**
 * @brief Apply a color exponent while preserving signed input channels.
 * @param color Scene-linear color or connected output.
 * @param gamma Power applied to positive channels. Zero returns white.
 * @return Corrected color output.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Gamma(ShaderInput color, ShaderInput gamma) {
    const auto node =
        Add(NodeKind::GAMMA,
            {
                {"color", color.Tint()},
                {"gamma", gamma.value_}
    });
    return {node, "color"};
}

/**
 * @brief Adjust a color in HSV space and blend it with the original.
 * @param color Scene-linear color or connected output.
 * @param hue Hue shift in turns with 0.5 as the neutral value.
 * @param saturation Saturation multiplier.
 * @param value Brightness multiplier.
 * @param factor Amount of the adjusted color.
 * @return Corrected color output.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::HueSaturation(
    ShaderInput color,
    ShaderInput hue,
    ShaderInput saturation,
    ShaderInput value,
    ShaderInput factor) {
    const auto node =
        Add(NodeKind::HUE_SATURATION,
            {
                {     "color",      color.Tint()},
                {       "hue",        hue.value_},
                {"saturation", saturation.value_},
                {     "value",      value.value_},
                {    "factor",     factor.value_}
    });
    return {node, "color"};
}

/**
 * @brief Transform texture coordinates, positions, directions or normals.
 * @param vector Input coordinates or connected field.
 * @param offset Translation for POINT or TEXTURE.
 * @param rotation XYZ angles in radians.
 * @param scale Per-axis or uniform scale.
 * @param transform POINT, TEXTURE, VECTOR or NORMAL.
 * @return Transformed vector.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::Mapping(
    ShaderInput      vector,
    ShaderInput      offset,
    ShaderInput      rotation,
    ShaderInput      scale,
    std::string_view transform) {
    const auto node =
        Add(NodeKind::MAPPING,
            {
                {   "vector",        vector.Vector()},
                {   "offset",        offset.Vector()},
                { "rotation",      rotation.Vector()},
                {    "scale",         scale.Vector()},
                {"transform", std::string{transform}}
    });
    return {node, "vector"};
}

/**
 * @brief Rotate a point around an axis through a pivot.
 * @param vector Point to rotate.
 * @param angle Angle in radians.
 * @param axis Axis direction, defaulting to positive Z.
 * @param center Pivot in the same space as the point.
 * @return Rotated vector.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink
ShaderGraph::Rotate(ShaderInput vector, ShaderInput angle, ShaderInput axis, ShaderInput center) {
    const auto node =
        Add(NodeKind::VECTOR_ROTATE,
            {
                {"vector", vector.Vector()},
                { "angle",    angle.value_},
                {  "axis",   axis.Vector()},
                {"center", center.Vector()}
    });
    return {node, "vector"};
}

/**
 * @brief Rotate a point around a pivot using XYZ Euler angles.
 * @param vector Point to rotate.
 * @param rotation XYZ angles in radians.
 * @param center Pivot in the same space as the point.
 * @param invert Apply the inverse transformation in reverse order.
 * @return Rotated vector.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::RotateEuler(
    ShaderInput vector,
    ShaderInput rotation,
    ShaderInput center,
    bool        invert) {
    const auto node =
        Add(NodeKind::VECTOR_ROTATE,
            {
                {      "vector",   vector.Vector()},
                {"rotationType",       "EULER_XYZ"},
                {    "rotation", rotation.Vector()},
                {      "center",   center.Vector()},
                {      "invert",            invert}
    });
    return {node, "vector"};
}

/**
 * @brief Measure the alignment of a normal with an authored direction.
 * @param normal Normal to compare.
 * @param direction Reference direction in the same space.
 * @return Signed dot product. Use Output with normal to reuse the reference direction.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::NormalDot(ShaderInput normal, glm::vec3 direction) {
    const auto node =
        Add(NodeKind::NORMAL,
            {
                {   "normal", normal.Vector()},
                {"direction",       direction}
    });
    return {node, "dot"};
}

/**
 * @brief Apply a curve with uniform handle settings to a scalar.
 * @param value Source signal.
 * @param points Increasing control points, copied into the node.
 * @param factor Weight of the adjusted signal.
 * @param handle Initial mode at every point.
 * @return Adjusted value output.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::FloatCurve(
    ShaderInput                value,
    std::span<const glm::vec2> points,
    ShaderInput                factor,
    CurveHandle                handle) {
    const auto modes =
        std::vector<CurveHandle>(handle == CurveHandle::VECTOR ? 0 : points.size(), handle);
    const auto node =
        Add(NodeKind::FLOAT_CURVE,
            {
                { "value",  value.value_},
                {"factor", factor.value_}
    });
    /*
     * Publish the link only after all control points are validated.
     * Roll back the pool entry if any channel cannot be initialized.
     */
    try {
        SetCurve(node, 0, points, modes);
    } catch (...) {
        Remove(node);
        throw;
    }
    return {node, "value"};
}

/**
 * @brief Apply a curve with uniform handle settings to the combined RGB channels.
 * @param color Source signal.
 * @param points Increasing control points, copied into the node.
 * @param factor Weight of the adjusted signal.
 * @param handle Initial mode at every point.
 * @return Adjusted color output.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::ColorCurve(
    ShaderInput                color,
    std::span<const glm::vec2> points,
    ShaderInput                factor,
    CurveHandle                handle) {
    const auto modes =
        std::vector<CurveHandle>(handle == CurveHandle::VECTOR ? 0 : points.size(), handle);
    const auto node =
        Add(NodeKind::COLOR_CURVE,
            {
                { "color",  color.Tint()},
                {"factor", factor.value_}
    });
    /*
     * Publish the link only after all control points are validated.
     * Roll back the pool entry if any channel cannot be initialized.
     */
    try {
        SetCurve(node, 3, points, modes);
    } catch (...) {
        Remove(node);
        throw;
    }
    return {node, "color"};
}

/**
 * @brief Apply a curve with uniform handle settings to each XYZ component.
 * @param vector Source signal.
 * @param points Increasing control points, copied into the node.
 * @param factor Weight of the adjusted signal.
 * @param handle Initial mode at every point.
 * @return Adjusted vector output.
 * @throws std::invalid_argument For invalid arguments or incompatible signals.
 * @throws std::out_of_range For a removed or foreign node.
 */
ShaderLink ShaderGraph::VectorCurve(
    ShaderInput                vector,
    std::span<const glm::vec2> points,
    ShaderInput                factor,
    CurveHandle                handle) {
    const auto modes =
        std::vector<CurveHandle>(handle == CurveHandle::VECTOR ? 0 : points.size(), handle);
    const auto node =
        Add(NodeKind::VECTOR_CURVE,
            {
                {"vector", vector.Vector()},
                {"factor",   factor.value_}
    });
    /*
     * Publish the link only after all control points are validated.
     * Roll back the pool entry if any channel cannot be initialized.
     */
    try {
        for (unsigned channel = 0; channel < 3; ++channel) {
            SetCurve(node, channel, points, modes);
        }
    } catch (...) {
        Remove(node);
        throw;
    }
    return {node, "vector"};
}

}
