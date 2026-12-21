/**
 * @file attribute.cc
 * @brief Lower a named mesh or uniform attribute to existing portable instructions.
 */

#include "view-compiler.h"
#include "compiled-graph.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep stream selectors and named uniform values independent of the layout key.
 * @param index Output node in the flattened graph.
 * @param inputs Attribute name and source.
 * @param graph Dense binding slots for both render paths.
 * @param forward True when a two-component UV contributes its RGB average.
 * @throws std::domain_error If a binding exceeds the exact float index range.
 * @see Blender 5.1.2 kernel/svm/attribute.h and gpu_shader_material_attribute.glsl.
 */
void ViewCompiler::Attribute(
    std::size_t          index,
    const Inputs&        inputs,
    const CompiledGraph& graph,
    bool                 forward) {
    const std::pair request{
        inputs.Property<std::string>("attributeType", "GEOMETRY"),
        inputs.Property<std::string>("attributeName", {})};
    const auto it   = std::ranges::find(graph.attributes_, request);
    const auto slot = static_cast<std::size_t>(it - graph.attributes_.begin());
    if (it == graph.attributes_.end() || slot >= (1u << 24) / kAttributeStride) {
        throw std::domain_error("Invalid shader attribute binding");
    }
    const bool geometry = request.first == "GEOMETRY";
    const auto field =
        request.first == "INSTANCER" ? ObjectField::INSTANCE_ATTRIBUTE : ObjectField::ATTRIBUTE;
    const auto uniform = [&](unsigned lane) {
        return compiler_.Emit(
            SvmOp::OBJECT_INPUT, float(field), float(slot * kAttributeStride + lane));
    };
    SvmChannels value;
    SvmValue    alpha;
    const bool  position = geometry && request.second == "position";
    if (position) {
        /*
         * A position attribute is local even on a translated or deformed mesh.
         * Reuse the hit and the same placement inverse as Vector Transform.
         */
        const SvmChannels hit{
            compiler_.Emit(SvmOp::GEOMETRY, 0.f),
            compiler_.Emit(SvmOp::GEOMETRY, 1.f),
            compiler_.Emit(SvmOp::GEOMETRY, 2.f)};
        value = Transform(hit, "WORLD", "OBJECT", "POINT", forward);
        alpha = 1.f;
    } else if (geometry) {
        /*
         * Draw capture patches the selector operands. A layer rename can
         * change the source without changing an instruction or register.
         */
        const auto read = [&](unsigned lane) {
            return compiler_.Emit(SvmOp::GEOMETRY, uniform(lane));
        };
        value = {read(0), read(1), read(2)};
        alpha = compiler_.Emit(SvmOp::ADD, read(3), uniform(4));
    } else {
        value = {uniform(0), uniform(1), uniform(2)};
        alpha = uniform(3);
    }
    values_[{index, "color"}]  = value;
    values_[{index, "vector"}] = value;
    values_[{index, "alpha"}].fill(alpha);
    const auto xy     = compiler_.Emit(SvmOp::ADD, value[0], value[1]);
    const auto sum    = compiler_.Emit(SvmOp::ADD, xy, value[2]);
    auto       factor = compiler_.Emit(SvmOp::MULTIPLY, sum, 1.f / 3.f);
    if (!forward && geometry && !position) {
        /*
         * A path UV read is a float2. Its scalar output is U, whereas
         * a color and the raster float4 path use the RGB mean.
         */
        const auto delta = compiler_.Emit(SvmOp::SUBTRACT, value[0], factor);
        factor           = compiler_.Emit(SvmOp::MULTIPLY_ADD, delta, uniform(5), factor);
    }
    values_[{index, "factor"}].fill(factor);
}

}  // namespace XOS::Nerion::Detail
