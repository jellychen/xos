/**
 * @file signal-plan.cc
 * @brief Schedule shared spatial signals for samplers and hit programs.
 */

#include "view-compiler.h"
#include "compiled-graph.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Select live UV expressions independently of texture-only consumers.
 * @param graph Immutable graph sorted by dependencies.
 * @param uses Reachability and mask ownership for this material variant.
 * @return Execution requirements in dense producer order, empty for nonspatial graphs.
 */
std::span<const SignalDomain> ViewCompiler::PlanSignals(
    const CompiledGraph&       graph,
    std::span<const SignalUse> uses) {
    const auto& nodes = graph.nodes_;
    if (nodes.empty() || !nodes.back().spatial_) {
        return {};
    }
    signals_.resize(nodes.size());
    auto& plan = signals_;
    /*
     * Texture Coordinate has two independent domains. Only Generated
     * needs the original mesh bounds. Mark the producer live without
     * moving an unrelated UV consumer out of its native sampler.
     */
    const auto hitInput = [&](const ShaderLink& link) {
        auto& source = plan[link.first];
        if (link.second == "generated" && nodes[link.first].type_ == "coordinates") {
            source.generated_ = true;
            source.live_      = true;
            return true;
        }
        return source.hit_;
    };
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (!uses[i].reachable_) {
            continue;
        }
        const auto& node   = nodes[i];
        const auto& type   = node.type_;
        auto&       output = plan[i];
        output.numeric_ =
            type == "math" || type == "vectorMath" || type == "combine" || type == "separate" ||
            type == "combineColor" || type == "separateColor" || type == "mapRange" ||
            type == "clamp" || type == "mix" || type == "mixColor" || type == "colorRamp" ||
            type == "invert" || type == "brightnessContrast" || type == "luminance" ||
            type == "squeeze" || type == "checker" || type == "gradient" || type == "gamma" ||
            type == "hueSaturation" || type == "floatCurve" || type == "colorCurve" ||
            type == "vectorCurve" || type == "mapping" || type == "vectorRotate" ||
            type == "normal" || type == "skyTexture" || type == "iesTexture";
        output.hit_ = type == "layerWeight" || type == "fresnel" || type == "lightPath" ||
                      type == "lightFalloff" || type == "geometry" || type == "cameraData" ||
                      type == "objectInfo" || type == "vertexColor" || type == "attribute" ||
                      type == "tangent" || type == "wireframe" || type == "vectorTransform" ||
                      type == "displacement" || type == "vectorDisplacement" ||
                      type == "ambientOcclusion" || type == "raycast" || type == "bevel" ||
                      (type == "skyTexture" && !node.inputs_.contains("vector") &&
                       !node.links_.contains("vector"));
        output.checker_ = type == "checker";
        if (type == "image") {
            /*
             * Native views already carry planar mappings. Preserve those
             * bindings unless a path, another sample or a numeric UV field
             * must supply the actual lookup coordinates at the hit.
             */
            output.image_    = true;
            output.analytic_ = true;
            if (const auto vector = node.links_.find("vector"); vector != node.links_.end()) {
                const auto  source   = vector->second.first;
                const auto& producer = nodes[source];
                auto&       input    = plan[source];
                /*
                 * A literal planar transform has a native view. Connected
                 * transform parameters need the complete expression until
                 * their producers have been evaluated.
                 */
                const bool mapped = producer.type_ == "mapping" && producer.links_.size() == 1 &&
                                    Inputs{producer, {}}.PlanarMapping();
                /*
                 * Only path-dependent coordinates force a live read. Pure UV
                 * arithmetic may also feed a procedural field evaluated by
                 * the texture scheduler, independently of the program.
                 */
                output.hit_  = hitInput(vector->second);
                output.live_ = output.hit_;
                output.explicit_uv_ =
                    output.hit_ || (input.analytic_ && producer.spatial_ &&
                                    (input.image_ || (input.numeric_ && !mapped)));
                input.intermediate_ |= output.explicit_uv_;
            }
            continue;
        }
        output.analytic_ = type == "uvMap" || type == "coordinates" || output.numeric_;
        /*
         * Even a pure UV sky should evaluate the solar lobe at the
         * fragment when the destination accepts a register program.
         * Other destinations can still sample the original UV graph.
         */
        output.explicit_uv_ =
            type == "skyTexture" && node.spatial_ && node.links_.contains("vector");
        /*
         * All inputs must be expressible in registers for a pure UV
         * branch to migrate. A hit-dependent branch may still consume
         * a filtered field through a separate material binding.
         */
        for (const auto& [port, link] : node.links_) {
            if (!uses[i].Reads(port)) {
                continue;
            }
            auto& input = plan[link.first];
            /*
             * Multiplying a sampled width by a path signal must not
             * quantize the spatial operand into the packed G8 channel.
             * Keep the sampled expression in the same register program
             * as the multiplier, preserving the image's own filter.
             */
            const bool width = type == "principled" && input.image_ &&
                               (port == "diffuseRoughness" || port == "roughness");
            if (input.numeric_ && input.hit_ && (input.checker_ || input.image_) &&
                !(type == "mixSurface" && port == "factor") &&
                (width || SlotFor(type, port) == ViewResponse::COUNT)) {
                input.intermediate_ = true;
            }
            output.image_ |= output.numeric_ && input.image_;
            output.explicit_uv_ |= output.numeric_ && input.explicit_uv_;
            output.hit_ |= hitInput(link);
            output.checker_ |= input.checker_;
            output.analytic_ &= !nodes[link.first].spatial_ || input.analytic_;
        }
    }

    /*
     * Follow only demanded sockets. Texture branches retain a complete
     * UV evaluator even when a sibling reads the same producer in SVM.
     * A checker used solely as a mask stays in the compact sampler.
     */
    for (auto i = nodes.size(); i-- > 0;) {
        const auto& node = nodes[i];
        if (!uses[i].reachable_ || !node.spatial_) {
            continue;
        }
        const auto& type   = node.type_;
        auto&       output = plan[i];
        if (type == "image") {
            if (output.live_ && output.explicit_uv_) {
                plan[node.links_.at("vector").first].live_ = true;
            }
            continue;
        }
        const bool optical = type == "refraction" || type == "glass" || type == "glossy";
        /*
         * Having a hit-dependent input does not mean every other
         * branch of a closure or composite texture needs registers.
         * Displacement and falloff own their spatial field bindings.
         */
        const bool expression =
            (output.hit_ && output.numeric_) || type == "layerWeight" || type == "fresnel" ||
            type == "wireframe" || type == "ambientOcclusion" || type == "raycast" ||
            type == "bevel" || type == "vectorTransform" || type == "vectorDisplacement";
        for (const auto& [name, link] : node.links_) {
            if (!uses[i].Reads(name)) {
                continue;
            }
            auto& input = plan[link.first];
            /*
             * A scalar roughness map cannot carry a signed RGB destination
             * or direction. Keep all three lanes in the hit program.
             */
            if (type == "rayPortal" && name != "color" && nodes[link.first].spatial_) {
                input.live_         = true;
                input.intermediate_ = true;
                continue;
            }
            /*
             * Keep simple map bindings native. Move the entire numeric
             * chain to the shading point when a closure needs the result
             * of filtering before a nonlinear operation.
             */
            const auto& producer = nodes[link.first];
            /*
             * A Principled diffuse width has its own scalar conversion.
             * Sample the original image at the hit before selecting a
             * component or converting RGB to luminance. This also allows
             * both widths to share a single filtered read.
             */
            if (type == "principled" && name == "diffuseRoughness" && input.image_ &&
                input.analytic_ && producer.spatial_) {
                input.live_ = true;
                continue;
            }
            const bool split =
                !input.explicit_uv_ &&
                (producer.type_ == "separateColor" || producer.type_ == "separate") &&
                producer.links_.size() == 1 &&
                nodes[producer.links_.begin()->second.first].type_ == "image";
            const bool sample = !split &&
                                (input.explicit_uv_ ||
                                 (input.image_ && (input.numeric_ || link.second == "alpha"))) &&
                                (SlotFor(type, name) != ViewResponse::COUNT ||
                                 (type == "mixSurface" && name == "factor"));
            if (!sample && !optical && !expression && !output.live_) {
                continue;
            }
            if (optical && !sample && (producer.type_ == "image" || split)) {
                continue;
            }
            if (!nodes[link.first].spatial_ || !input.analytic_) {
                continue;
            }
            if (optical) {
                if (input.checker_ || (name != "ior" && name != "roughness" && name != "color")) {
                    continue;
                }
            } else if (
                !input.hit_ && !input.explicit_uv_ &&
                ((input.checker_ && uses[i].weight_) ||
                 ((input.checker_ || (input.image_ && link.second == "value")) && output.hit_ &&
                  !output.intermediate_ && SeparableProduct({node, {}})))) {
                /*
                 * Preserve the existing field binding for a final
                 * product of an independent map and a ray multiplier.
                 * Downstream arithmetic needs the entire product live.
                 */
                continue;
            }
            input.live_ = true;
        }
    }
    return plan;
}

}
