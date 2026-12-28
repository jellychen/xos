/**
 * @file vector-transform.cc
 * @brief Compile changes of coordinate system using ordinary SVM arithmetic.
 */

#include "view-compiler.h"

#include <algorithm>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Select the direct matrix for two distinct, validated spaces.
 * @param from Source of the input coordinates.
 * @param to Destination of the output coordinates.
 * @return Symbolic matrix supplied when the renderer records the draw.
 */
ObjectField Conversion(std::string_view from, std::string_view to) noexcept {
    if (from == "WORLD") {
        return to == "OBJECT" ? ObjectField::INVERSE_MODEL : ObjectField::VIEW;
    }
    if (from == "OBJECT") {
        return to == "WORLD" ? ObjectField::MODEL : ObjectField::MODEL_VIEW;
    }
    return to == "WORLD" ? ObjectField::INVERSE_VIEW : ObjectField::INVERSE_MODEL_VIEW;
}

}  // namespace

/**
 * @brief Emit one dot product per output axis and normalize normals when required.
 * @param index Node receiving the vector result in the current graph.
 * @param inputs Vector input and space selectors.
 * @param forward Use the forward direction transform for normals.
 * @throws std::domain_error When a vector source has no live representation.
 */
void ViewCompiler::VectorTransform(std::size_t index, const Inputs& inputs, bool forward) {
    const auto  type   = inputs.Property<std::string>("vectorType", "VECTOR");
    const auto  from   = inputs.Property<std::string>("convertFrom", "WORLD");
    const auto  to     = inputs.Property<std::string>("convertTo", "OBJECT");
    const auto  source = inputs.node_.links_.find("vector");
    SvmChannels vector;
    if (source != inputs.node_.links_.end() && Deferred(source->second)) {
        vector = Read(source->second);
    } else {
        const auto value = inputs.Vector("vector", glm::vec3{0.5f});
        vector           = {value.x, value.y, value.z};
    }

    values_[{index, "vector"}] = Transform(vector, from, to, type, forward);
}

/**
 * @brief Resolve a symbolic matrix without baking instance values into the program.
 * @param vector Components to transform.
 * @param from Source frame.
 * @param to Destination frame.
 * @param type Coordinate domain, including the normal convention.
 * @param forward Select direction-based normal transforms for the raster pass.
 * @return Scalar operands of the transformed vector.
 * @throws std::domain_error On exhausting virtual operands.
 */
SvmChannels ViewCompiler::Transform(
    SvmChannels      vector,
    std::string_view from,
    std::string_view to,
    std::string_view type,
    bool             forward) {
    /*
     * A path normal uses the transpose of the reverse transform. The
     * forward node uses the same linear part as a direction instead.
     * Both read row-major scalar offsets from the shared draw binding.
     */
    const bool normal = type == "NORMAL";
    if (from != to) {
        const bool transpose = normal && !forward;
        const auto matrix    = transpose ? Conversion(to, from) : Conversion(from, to);
        vector               = ApplyMatrix(vector, matrix, transpose, type == "POINT");
    }

    /*
     * The path node passes same-space normals through unchanged. The
     * forward node normalizes even when no matrix was needed.
     */
    if (normal && (forward || from != to)) {
        vector = compiler_.Vector("NORMALIZE", vector, {}, {}, 0.f);
    }
    return vector;
}

/**
 * @brief Measure the height along a normal and return the offset to world space.
 * @param inputs Resolved links and node properties.
 * @param distance Signed distance in the selected frame.
 * @param forward Normalize even explicit world normals for raster shading.
 * @return World-space offset without any object translation.
 * @throws std::domain_error When a linked normal cannot be evaluated at a hit.
 */
SvmChannels ViewCompiler::Displacement(const Inputs& inputs, SvmValue distance, bool forward) {
    /*
     * A missing socket reads the current interpolated shading normal. An
     * authored vector can be constant or produced by an earlier live node.
     */
    const auto& node   = inputs.node_;
    const auto  source = node.links_.find("normal");
    SvmChannels axis;
    if (source != node.links_.end() && Deferred(source->second)) {
        axis = Read(source->second);
    } else if (source != node.links_.end() || node.inputs_.contains("normal")) {
        const auto value = inputs.Vector("normal", glm::vec3{0});
        axis             = {value.x, value.y, value.z};
    } else {
        axis = {
            compiler_.Emit(SvmOp::GEOMETRY, 3.f),
            compiler_.Emit(SvmOp::GEOMETRY, 4.f),
            compiler_.Emit(SvmOp::GEOMETRY, 5.f)};
    }

    /*
     * A normal enters the measurement frame by the path or forward rule.
     * The offset leaves it as a direction, retaining nonuniform scale.
     */
    const auto space  = inputs.Property<std::string>("space", "OBJECT");
    axis              = Transform(axis, "WORLD", space, "NORMAL", forward);
    const auto offset = compiler_.Vector("SCALE", axis, {}, {}, distance);
    return Transform(offset, space, "WORLD", "VECTOR", forward);
}

/**
 * @brief Convert signed RGB distances to a direction without translating the result.
 * @param inputs Frozen node and resolved upstream samples.
 * @param midlevel Neutral level broadcast to all three components.
 * @param scale Signed distance multiplier.
 * @param forward Normalize the interpolated tangent for forward rendering.
 * @return World-space displacement in scene units.
 * @throws std::domain_error When a spatial source lacks a per-hit representation.
 * @see Blender 5.1.2 kernel/svm/displace.h and gpu_shader_material_vector_displacement.glsl.
 */
SvmChannels ViewCompiler::VectorDisplacement(
    const Inputs& inputs,
    SvmValue      midlevel,
    SvmValue      scale,
    bool          forward) {
    const auto& links  = inputs.node_.links_;
    const auto  source = links.find("vector");
    SvmChannels offset;
    if (source != links.end() && Deferred(source->second)) {
        offset = Read(source->second);
    } else {
        const auto color = inputs.Vector("vector", glm::vec3{0.8f});
        offset           = {color.x, color.y, color.z};
    }
    for (auto& component : offset) {
        const auto delta = compiler_.Emit(SvmOp::SUBTRACT, component, midlevel);
        component        = compiler_.Emit(SvmOp::MULTIPLY, delta, scale);
    }
    const auto space = inputs.Property<std::string>("space", "TANGENT");
    if (space == "WORLD") {
        return offset;
    }
    if (space == "TANGENT") {
        /*
         * The hit stores the deformed tangent in world space. Undo the
         * placement and its handedness before forming an object-space
         * basis. The Y channel measures height, Z follows the UV bitangent.
         */
        const auto field = [&](float id) { return compiler_.Emit(SvmOp::GEOMETRY, id); };
        /*
         * Vector displacement uses the transpose of the model basis to
         * restore normals in both engines. The raster tangent attribute
         * arrived via the normal matrix too. The path attribute retains
         * its original derivative length through linear interpolation.
         */
        const auto normal =
            Transform({field(3), field(4), field(5)}, "WORLD", "OBJECT", "NORMAL", false);
        const auto tangent = Transform(
            {field(27), field(28), field(29)},
            "WORLD",
            "OBJECT",
            forward ? "NORMAL" : "VECTOR",
            false);
        const auto cross         = compiler_.Vector("CROSS_PRODUCT", normal, tangent, {}, 0.f);
        const auto perpendicular = compiler_.Vector("NORMALIZE", cross, {}, {}, 0.f);
        const auto orientation =
            compiler_.Emit(SvmOp::OBJECT_INPUT, static_cast<float>(ObjectField::ORIENTATION));
        const auto  sign    = compiler_.Emit(SvmOp::MULTIPLY, field(30), orientation);
        const auto  lateral = compiler_.Emit(SvmOp::MULTIPLY, offset[2], sign);
        SvmChannels local;
        for (unsigned i = 0; i < 3; ++i) {
            const auto along  = compiler_.Emit(SvmOp::MULTIPLY, offset[0], tangent[i]);
            const auto raised = compiler_.Emit(SvmOp::MULTIPLY_ADD, offset[1], normal[i], along);
            local[i] = compiler_.Emit(SvmOp::MULTIPLY_ADD, lateral, perpendicular[i], raised);
        }
        offset = local;
    }
    return Transform(offset, "OBJECT", "WORLD", "VECTOR", forward);
}

/**
 * @brief Transform rest position to normalized texture space at the hit.
 * @return One affine expression per component, shared across material outputs.
 * @throws std::domain_error When the virtual instruction range is exhausted.
 */
SvmChannels ViewCompiler::Generated() {
    const auto coefficient = [&](unsigned offset) {
        return compiler_.Emit(
            SvmOp::OBJECT_INPUT,
            static_cast<float>(ObjectField::GENERATED),
            static_cast<float>(offset));
    };
    SvmChannels result;
    for (unsigned axis = 0; axis < 3; ++axis) {
        /*
         * The rest stream is shared with radial tangents. One multiply-add
         * suffices even on a zero-extent axis whose scale is zero.
         */
        const auto rest = compiler_.Emit(SvmOp::GEOMETRY, 31.f, static_cast<float>(axis));
        result[axis]    = compiler_.Emit(
            SvmOp::MULTIPLY_ADD, rest, coefficient(2 * axis), coefficient(2 * axis + 1));
    }
    return result;
}

/**
 * @brief Emit an affine transform with coefficients supplied by draw capture.
 * @param vector Three existing operands in XYZ order.
 * @param matrix Uniform matrix slot shared by all consumers on this draw.
 * @param transpose Read the linear part in transposed order for normals.
 * @param point Include the translation column.
 * @return Virtual operands for the transformed components.
 * @throws std::domain_error When the graph exceeds its virtual address range.
 */
SvmChannels ViewCompiler::ApplyMatrix(
    const SvmChannels& vector,
    ObjectField        matrix,
    bool               transpose,
    bool               point) {
    const auto coefficient = [&](unsigned row, unsigned column) {
        const auto offset = transpose ? column * 4 + row : row * 4 + column;
        return compiler_.Emit(
            SvmOp::OBJECT_INPUT, static_cast<float>(matrix), static_cast<float>(offset));
    };
    SvmChannels output;
    for (unsigned row = 0; row < 3; ++row) {
        /*
         * Points include the translation. Directions and normals never
         * allocate an operand for it. Dead output axes are pruned later.
         */
        auto sum =
            point ? compiler_.Emit(
                        SvmOp::MULTIPLY_ADD, coefficient(row, 0), vector[0], coefficient(row, 3))
                  : compiler_.Emit(SvmOp::MULTIPLY, coefficient(row, 0), vector[0]);
        for (unsigned column = 1; column < 3; ++column) {
            sum =
                compiler_.Emit(SvmOp::MULTIPLY_ADD, coefficient(row, column), vector[column], sum);
        }
        output[row] = sum;
    }
    return output;
}

/**
 * @brief Lower the Tangent node into existing geometry, matrix and vector instructions.
 * @param inputs Direction mode and optional UV layer or radial axis.
 * @param forward Select surface interpolation rules for rasterization.
 * @param uvLayers Graph-local names used to resolve a named primary layer.
 * @return World-space direction, zero at a degenerate projection.
 * @throws std::domain_error When the graph exceeds its virtual address range.
 * @see Blender 5.1.2 kernel/svm/tex_coord.h and gpu_shader_material_tangent.glsl.
 */
SvmChannels
ViewCompiler::Tangent(const Inputs& inputs, bool forward, std::span<const std::string> uvLayers) {
    const auto field = [&](float first) -> SvmChannels {
        return {
            compiler_.Emit(SvmOp::GEOMETRY, first),
            compiler_.Emit(SvmOp::GEOMETRY, first + 1.f),
            compiler_.Emit(SvmOp::GEOMETRY, first + 2.f)};
    };
    const bool  uv = inputs.Property<std::string>("directionType", "RADIAL") == "UV_MAP";
    SvmChannels direction;
    if (uv) {
        /*
         * Both paths transform the local attribute with the normal
         * matrix. Rasterization normalizes the interpolated result directly.
         * Paths project it onto the shading plane below.
         */
        const auto tangent = field(27.f);
        direction          = forward ? compiler_.Vector("NORMALIZE", tangent, {}, {}, 0.f)
                                     : ApplyMatrix(tangent, ObjectField::UV_NORMAL, false, false);
    } else {
        const auto axis = inputs.Property<std::string>("axis", "Z");
        if (axis == "Z") {
            /*
             * Geometry's tangent output already uses the same Z projection.
             * This path keeps the generated vertex stream and instance batching.
             */
            return field(16.f);
        }
        const auto frame = axis == "X" ? ObjectField::RADIAL_X : ObjectField::RADIAL_Y;
        /*
         * The last selector uses the second immediate for its component.
         * Rest coordinates are stable while the hit moves with its skin,
         * morph pose or geometric displacement.
         */
        const SvmChannels rest{
            compiler_.Emit(SvmOp::GEOMETRY, 31.f, 0.f),
            compiler_.Emit(SvmOp::GEOMETRY, 31.f, 1.f),
            compiler_.Emit(SvmOp::GEOMETRY, 31.f, 2.f)};
        direction = ApplyMatrix(rest, frame, false, true);
    }
    if (!uv || !forward) {
        const auto normal = field(3.f);
        const auto cross  = compiler_.Vector("CROSS_PRODUCT", direction, normal, {}, 0.f);
        const auto side   = compiler_.Vector("NORMALIZE", cross, {}, {}, 0.f);
        direction         = compiler_.Vector("CROSS_PRODUCT", normal, side, {}, 0.f);
    }

    /*
     * Resolve names at draw time. Changing meshes or renaming an existing
     * layer changes the operand, never the instruction layout or pipeline.
     */
    const auto name = inputs.Property<std::string>("uvMap", {});
    if (uv && !name.empty()) {
        const auto slot     = float(1 + (std::ranges::find(uvLayers, name) - uvLayers.begin()));
        const auto selected = compiler_.Emit(SvmOp::OBJECT_INPUT, float(ObjectField::UV_LAYER));
        const auto match    = compiler_.Emit(SvmOp::COMPARE, selected, slot);
        for (auto& lane : direction) {
            lane = compiler_.Emit(SvmOp::MULTIPLY, lane, match);
        }
        if (forward) {
            /*
             * The raster attribute loader supplies +X for an absent
             * tangent. A path read of an absent layer stays zero.
             */
            const auto missing = compiler_.Emit(SvmOp::SUBTRACT, 1.f, match);
            direction[0]       = compiler_.Emit(SvmOp::ADD, direction[0], missing);
        }
    }
    return direction;
}

}  // namespace XOS::Nerion::Detail
