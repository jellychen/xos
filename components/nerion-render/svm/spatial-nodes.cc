/**
 * @file spatial-nodes.cc
 * @brief Lower Vector Rotate, Mapping and Normal nodes to per-hit scalar instructions.
 */

#include "view-compiler.h"

#include <string_view>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Rotate the two components perpendicular to a principal axis.
 * @param compiler Destination instruction stream with literal folding.
 * @param value Vector relative to the pivot, updated in place.
 * @param axis Fixed coordinate, from zero for X through two for Z.
 * @param angle Right-handed rotation in radians.
 * @param inverse Transpose the rotation by reversing the orientation of the plane.
 * @throws std::domain_error If the instruction stream exceeds its address range.
 */
void RotatePlane(
    SvmCompiler& compiler,
    SvmChannels& value,
    unsigned     axis,
    SvmValue     angle,
    bool         inverse) {
    /*
     * Keep the axial component untouched. Save both input coordinates before
     * replacing either lane so the sine and cosine share the same operands.
     */
    const unsigned i      = (axis + (inverse ? 2u : 1u)) % 3u;
    const unsigned j      = (axis + (inverse ? 1u : 2u)) % 3u;
    const auto     x      = value[i];
    const auto     y      = value[j];
    const auto     cosine = compiler.Emit(SvmOp::COSINE, angle);
    const auto     sine   = compiler.Emit(SvmOp::SINE, angle);
    const auto     along  = compiler.Emit(SvmOp::MULTIPLY, x, cosine);
    const auto     across = compiler.Emit(SvmOp::MULTIPLY, y, sine);
    value[i]              = compiler.Emit(SvmOp::SUBTRACT, along, across);
    value[j] =
        compiler.Emit(SvmOp::MULTIPLY_ADD, x, sine, compiler.Emit(SvmOp::MULTIPLY, y, cosine));
}

/**
 * @brief Apply an XYZ Euler basis without constructing a matrix in registers.
 * @param compiler Destination instruction stream.
 * @param value Vector in the input frame, updated in place.
 * @param angles Rotation about each coordinate axis in radians.
 * @param inverse Use the transposed basis for texture coordinates or inverse rotation.
 * @throws std::domain_error If the instruction stream exceeds its address range.
 */
void RotateEuler(
    SvmCompiler&       compiler,
    SvmChannels&       value,
    const SvmChannels& angles,
    bool               inverse) {
    /*
     * The transpose of Rz Ry Rx applies the inverse Z rotation first.
     */
    for (unsigned step = 0; step < 3; ++step) {
        const unsigned axis = inverse ? 2u - step : step;
        RotatePlane(compiler, value, axis, angles[axis], inverse);
    }
}

/**
 * @brief Rotate a point around a free axis using the cross-product form of Rodrigues' formula.
 * @param compiler Destination instruction stream.
 * @param point Original point, updated in place.
 * @param relative Point relative to the rotation center.
 * @param axis Unnormalized rotation axis. A zero vector leaves the point unchanged.
 * @param angle Rotation in radians.
 * @param inverse Reverse the direction of rotation.
 * @throws std::domain_error If the instruction stream exceeds its address range.
 */
void RotateAxis(
    SvmCompiler&       compiler,
    SvmChannels&       point,
    const SvmChannels& relative,
    const SvmChannels& axis,
    SvmValue           angle,
    bool               inverse) {
    /*
     * Protected normalization sends a zero axis to zero. Both corrections
     * then vanish, even if subtracting the pivot lost precision. Reversing
     * each cross product changes only the term proportional to sin(angle).
     */
    const auto unit  = compiler.Vector("NORMALIZE", axis, {}, {}, 0.f);
    const auto cross = [&](const SvmChannels& v) {
        return compiler.Vector("CROSS_PRODUCT", inverse ? v : unit, inverse ? unit : v, {}, 0.f);
    };
    const auto tangent = cross(relative);
    const auto inward  = cross(tangent);
    const auto sine    = compiler.Emit(SvmOp::SINE, angle);
    const auto bend    = compiler.Emit(SvmOp::SUBTRACT, 1.f, compiler.Emit(SvmOp::COSINE, angle));
    for (unsigned i = 0; i < 3; ++i) {
        const auto shifted = compiler.Emit(SvmOp::MULTIPLY_ADD, tangent[i], sine, point[i]);
        point[i]           = compiler.Emit(SvmOp::MULTIPLY_ADD, inward[i], bend, shifted);
    }
}

}

/**
 * @brief Translate active spatial sockets and publish their shared outputs.
 * @param index Dense index of the current node.
 * @param inputs Frozen declaration and resolved values of earlier nodes.
 * @return True for Vector Rotate, Mapping or Normal, false for other operators.
 * @throws std::domain_error For an unavailable operand or an exhausted instruction stream.
 */
bool ViewCompiler::SpatialNodes(std::size_t index, const Inputs& inputs) {
    const auto& node = inputs.node_;
    const auto& type = node.type_;
    if (type != "vectorRotate" && type != "mapping" && type != "normal") {
        return false;
    }

    /*
     * Omit identity operations only for absent sockets. Editing an explicit
     * zero translation or unit scale should keep the same instruction layout.
     */
    const auto present = [&](std::string_view name) {
        return node.links_.contains(name) || node.inputs_.contains(name);
    };
    const auto vector = [&](std::string_view name,
                            glm::vec3        fallback = glm::vec3{0}) -> SvmChannels {
        const auto link = node.links_.find(name);
        if (link != node.links_.end() && Deferred(link->second)) {
            return Read(link->second);
        }
        const auto v = inputs.Vector(name, fallback);
        return {v.x, v.y, v.z};
    };
    if (type == "normal") {
        /*
         * The direction output is independent of the incoming normal.
         * Normalizing both inputs keeps the signed dot product angular.
         */
        const auto direction = inputs.Property("direction", glm::vec3{0, 0, 1});
        const auto n =
            compiler_.Vector("NORMALIZE", {direction.x, direction.y, direction.z}, {}, {}, 0.f);
        const auto incoming =
            compiler_.Vector("NORMALIZE", vector("normal", {0, 0, 1}), {}, {}, 0.f);
        values_[{index, "normal"}] = n;
        values_[{index, "dot"}]    = compiler_.Vector("DOT_PRODUCT", n, incoming, {}, 0.f);
        return true;
    }

    auto point = vector("vector");
    if (type == "mapping") {
        /*
         * Texture coordinates undo the point transform in reverse order.
         * Normals use the inverse transpose, so division precedes rotation.
         * Protected division discards components along collapsed axes.
         */
        const auto mode    = inputs.Property<std::string>("transform", "POINT");
        const bool texture = mode == "TEXTURE";
        const bool normal  = mode == "NORMAL";
        if (texture && present("offset")) {
            point = compiler_.Vector("SUBTRACT", point, vector("offset"), {}, 0.f);
        }
        if (!texture && present("scale")) {
            point =
                compiler_.Vector(normal ? "DIVIDE" : "MULTIPLY", point, vector("scale"), {}, 0.f);
        }
        if (present("rotation")) {
            RotateEuler(compiler_, point, vector("rotation"), texture);
        }
        if (texture && present("scale")) {
            point = compiler_.Vector("DIVIDE", point, vector("scale"), {}, 0.f);
        } else if (normal) {
            point = compiler_.Vector("NORMALIZE", point, {}, {}, 0.f);
        } else if (mode == "POINT" && present("offset")) {
            point = compiler_.Vector("ADD", point, vector("offset"), {}, 0.f);
        }
    } else {
        /*
         * Euler and principal-axis modes ignore stale values on hidden
         * sockets. The default free axis is positive Z.
         */
        const auto mode = inputs.Property<std::string>("rotationType", "AXIS_ANGLE");
        if (!present(mode == "EULER_XYZ" ? "rotation" : "angle")) {
            /*
             * A missing rotation is exactly the identity. Avoid losing the
             * point to cancellation at a distant pivot.
             */
            values_[{index, "vector"}] = point;
            return true;
        }
        const bool inverse  = inputs.Property("invert", false);
        const bool centered = present("center");
        const auto center   = vector("center");
        auto relative = centered ? compiler_.Vector("SUBTRACT", point, center, {}, 0.f) : point;
        if (mode == "EULER_XYZ") {
            RotateEuler(compiler_, relative, vector("rotation"), inverse);
        } else {
            const auto     link  = node.links_.find("angle");
            const SvmValue angle = link != node.links_.end() && Deferred(link->second)
                                       ? Scalar(link->second)
                                       : SvmValue{inputs.Scalar("angle", 0.f)};
            if (mode == "AXIS_ANGLE" && present("axis")) {
                RotateAxis(compiler_, point, relative, vector("axis"), angle, inverse);
                values_[{index, "vector"}] = point;
                return true;
            }
            const unsigned axis = mode == "X_AXIS" ? 0u : mode == "Y_AXIS" ? 1u : 2u;
            RotatePlane(compiler_, relative, axis, angle, inverse);
        }
        point = centered ? compiler_.Vector("ADD", relative, center, {}, 0.f) : relative;
    }
    values_[{index, "vector"}] = point;
    return true;
}

}  // namespace XOS::Nerion::Detail
