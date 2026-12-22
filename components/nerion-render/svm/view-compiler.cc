/**
 * @file view-compiler.cc
 * @brief Preserve incidence and segment length when compiling material inputs.
 */

#include "view-compiler.h"
#include "compiled-graph.h"
#include "nodes/expression.h"

#include <glm/geometric.hpp>

#include <algorithm>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Identify the runtime destination of a ray-dependent signal.
 * @param type Material closure name.
 * @param port Input on that closure.
 * @return Binding slot with matching units.
 * @throws std::domain_error If a texture or a different closure is required.
 */
ViewResponse::Slot Destination(std::string_view type, std::string_view port) {
    if (type == "emission" && (port == "color" || port == "strength")) {
        return ViewResponse::EMISSION;
    }
    if (type == "principled") {
        if (port == "baseColor") {
            return ViewResponse::BASE;
        }
        if (port == "emissionColor" || port == "emissionStrength") {
            return ViewResponse::EMISSION;
        }
        if (port == "metalness") {
            return ViewResponse::METALNESS;
        }
    }
    if (type == "toon" && (port == "size" || port == "smooth")) {
        return port == "size" ? ViewResponse::ROUGHNESS : ViewResponse::METALNESS;
    }
    if (type == "refraction" && port == "ior") {
        return ViewResponse::METALNESS;
    }
    if (type == "metallic" && port == "baseColor") {
        return ViewResponse::BASE;
    }
    if ((type == "glossy" || type == "diffuse" || type == "toon" || type == "translucent" ||
         type == "glass" || type == "refraction") &&
        port == "color") {
        return ViewResponse::BASE;
    }
    if ((type == "principled" || type == "glass" || type == "refraction" || type == "glossy" ||
         type == "metallic") &&
        port == "roughness") {
        return ViewResponse::ROUGHNESS;
    }
    throw std::domain_error("view-dependent input " + std::string{type} + "." + std::string{port});
}

}

/**
 * @brief Test for either a compact binding or an already translated expression.
 * @param link Full producer socket identity.
 * @return True for a value that needs a shading context.
 */
bool ViewCompiler::Deferred(const ShaderLink& link) const {
    return terms_.contains(link) || values_.contains(link) || paths_.contains(link.first);
}

/**
 * @brief Expand affine endpoints and cache them for arithmetic consumers.
 * @param link Previously recognized source.
 * @return Expression for each channel, with scalars broadcast across RGB.
 * @throws std::domain_error For an unavailable shading input.
 */
SvmChannels ViewCompiler::Read(const ShaderLink& link) {
    if (const auto known = values_.find(link); known != values_.end()) {
        return known->second;
    }
    if (paths_.contains(link.first)) {
        /*
         * The first eight slots select bit positions in the incoming ray mask.
         * Maintain this order independently of the sorted JSON object keys.
         */
        static constexpr std::array<std::string_view, 15> kSockets{
            "isCameraRay",
            "isShadowRay",
            "isDiffuseRay",
            "isGlossyRay",
            "isSingularRay",
            "isReflectionRay",
            "isTransmissionRay",
            "isVolumeScatterRay",
            "rayLength",
            "rayDepth",
            "diffuseDepth",
            "glossyDepth",
            "transparentDepth",
            "transmissionDepth",
            "portalDepth"};
        const auto found = std::ranges::find(kSockets, link.second);
        if (found == kSockets.end()) {
            throw std::domain_error("unknown light path output " + link.second);
        }
        const auto signal =
            compiler_.Emit(SvmOp::LIGHT_PATH, static_cast<float>(found - kSockets.begin()));
        return values_.emplace(link, SvmChannels{signal, signal, signal}).first->second;
    }
    if (strengths_.contains(link.first)) {
        throw std::domain_error("spatial light falloff in material arithmetic");
    }
    return values_.emplace(link, Expand(terms_.at(link))).first->second;
}

/**
 * @brief Reopen a compact or virtual channel for downstream arithmetic.
 * @param term Source in the current compiler's virtual address space.
 * @return Scalar broadcast or independent color components.
 * @throws std::domain_error When the original frame cannot be reproduced.
 */
SvmChannels ViewCompiler::Expand(const ViewResponse::Term& term) {
    const auto& header   = term[0];
    const bool  program  = header.w == ViewResponse::kProgram;
    const bool  distance = header.w == ViewResponse::kFalloff;
    SvmValue    signal;
    if (program) {
        if (term[1].w == 0.f) {
            return compiler_.Components(static_cast<unsigned>(header.x));
        }
        signal = static_cast<unsigned>(header.x);
    } else if (distance) {
        const auto op = static_cast<SvmOp>(
            static_cast<unsigned>(SvmOp::QUADRATIC) + static_cast<unsigned>(header.x));
        signal = compiler_.Emit(op, header.z, header.y);
    } else {
        if (term[1].w != 0.f) {
            const SvmChannels normal{header.x, header.y, header.z};
            const auto        axis = compiler_.Vector("NORMALIZE", normal, {}, {}, 0.f);
            signal = compiler_.Emit(SvmOp::CUSTOM_INCIDENCE, header.w, ProjectNormal(axis));
        } else {
            signal = compiler_.Emit(SvmOp::INCIDENCE, header.w);
        }
    }

    /*
     * A clamped interpolation clips its factor before the endpoint mapping.
     * Direct incidence sources already lie in the unit interval.
     */
    if ((distance || program) && term[1].w > 0.f) {
        signal = compiler_.Emit(SvmOp::ADD, signal, 0.f, 0.f, true);
    }
    SvmChannels channels{signal, signal, signal};
    for (unsigned i = 0; i < 3; ++i) {
        const float low = term[1][i], high = term[2][i];
        if (low != 0.f || high != 1.f) {
            channels[i] = compiler_.Emit(SvmOp::MULTIPLY_ADD, signal, high - low, low);
        }
    }
    return channels;
}

/**
 * @brief Project an authored normal onto the direction toward the previous vertex.
 * @param axis World-space components of the supplied normal.
 * @return Absolute cosine used by Fresnel and Layer Weight.
 * @throws std::domain_error For a program exceeding the virtual address limit.
 */
SvmValue ViewCompiler::ProjectNormal(const SvmChannels& axis) {
    const SvmChannels direction{
        compiler_.Emit(SvmOp::GEOMETRY, 9.f),
        compiler_.Emit(SvmOp::GEOMETRY, 10.f),
        compiler_.Emit(SvmOp::GEOMETRY, 11.f)};
    const auto product = compiler_.Vector("DOT_PRODUCT", axis, direction, {}, 0.f);
    return compiler_.Emit(SvmOp::ABSOLUTE, product[0]);
}

/**
 * @brief Apply the socket conversion once for all scalar consumers.
 * @param link Dynamic signal.
 * @return Broadcast value, vector average or RGB luminance.
 * @throws std::domain_error For an unsupported source.
 */
SvmValue ViewCompiler::Scalar(const ShaderLink& link) {
    if (const auto known = scalars_.find(link); known != scalars_.end()) {
        return known->second;
    }
    const auto rgb   = Read(link);
    SvmValue   value = rgb[0];
    if (rgb[0] != rgb[1] || rgb[0] != rgb[2]) {
        /*
         * Geometry uses named vector sockets. A scalar consumer averages
         * vector components, while a color signal uses linear luminance.
         */
        const bool vector = link.second == "vector" || link.second == "position" ||
                            link.second == "location" || link.second == "normal" ||
                            link.second == "trueNormal" || link.second == "incoming" ||
                            link.second == "tangent" || link.second == "parametric" ||
                            link.second == "displacement" || link.second == "uv";
        const auto weights = vector ? glm::vec3{1.f / 3.f} : glm::vec3{0.2126f, 0.7152f, 0.0722f};
        value              = compiler_.Emit(SvmOp::MULTIPLY, value, weights.x);
        value              = compiler_.Emit(SvmOp::MULTIPLY_ADD, rgb[1], weights.y, value);
        value              = compiler_.Emit(SvmOp::MULTIPLY_ADD, rgb[2], weights.z, value);
    }
    scalars_.emplace(link, value);
    return value;
}

/**
 * @brief Keep UV coordinates live until the ray hit or raster fragment.
 * @param index UV Map producer in dependency order.
 * @throws std::domain_error On an exhausted instruction stream.
 */
void ViewCompiler::PrimaryUv(std::size_t index) {
    values_[{index, "uv"}] = {
        compiler_.Emit(SvmOp::GEOMETRY, 25.f), compiler_.Emit(SvmOp::GEOMETRY, 26.f), 0.f};
}

/**
 * @brief Build a response for each output that depends on a ray.
 * @param index Dense index of the node being visited.
 * @param inputs Resolved uniforms and links into the preceding graph.
 * @param forward True when compiling for rasterization.
 * @param graph Frozen attribute and layer names shared by both compiler passes.
 * @return True if the current node has no fixed UV-space representation.
 * @throws std::domain_error For an unsupported composition or a varying uniform control.
 */
bool ViewCompiler::Lower(
    std::size_t          index,
    const Inputs&        inputs,
    bool                 forward,
    const CompiledGraph& graph) {
    const auto& node = inputs.node_;
    const auto& type = node.type_;
    /*
     * Inspect only links whose producers need the current shading context.
     * The ordinary uniform and texture scheduler handles the remaining nodes.
     */
    unsigned dynamic = 0;
    for (const auto& [name, source] : node.links_) {
        if (textures_.contains(source) && !(type == "mixSurface" && name == "factor")) {
            const auto slot = Destination(type, name);
            if ((source.second == "vector" || source.second == "displacement") &&
                slot != ViewResponse::BASE && name != "color" && name != "emissionColor") {
                throw std::domain_error("a vector texture product requires a color destination");
            }
        }
        dynamic += Deferred(source);
    }
    const auto operand = [&](std::string_view name, float fallback) -> SvmValue {
        const auto link = node.links_.find(name);
        if (link != node.links_.end() && Deferred(link->second)) {
            return Scalar(link->second);
        }
        return inputs.Scalar(name, fallback);
    };
    if (type == "attribute") {
        Attribute(index, inputs, graph, forward);
        return true;
    }
    if (type == "tangent") {
        values_[{index, "tangent"}] = Tangent(inputs, forward, graph.uv_layers_);
        return true;
    }
    if (type == "vectorDisplacement") {
        values_[{index, "displacement"}] =
            VectorDisplacement(inputs, operand("midlevel", 0.f), operand("scale", 0.01f), forward);
        return true;
    }
    if (type == "displacement") {
        /*
         * All three scalar sockets accept independent hit programs. Keep
         * the sign through the final vector so inward offsets are preserved.
         */
        const auto spatial = [&](std::string_view name) {
            const auto link = node.links_.find(name);
            return link != node.links_.end() && !Deferred(link->second) &&
                   VariesPerSample(inputs.values_[link->second.first]);
        };
        if (node.spatial_ && (spatial("height") || spatial("midlevel") || spatial("scale"))) {
            /*
             * Factor the scalar UV field from the normal program. A
             * per-hit scale stays live, including animated object data.
             * Subtraction cannot separate a UV operand from a ray operand.
             */
            for (const auto& [name, source] : node.links_) {
                if ((name == "height" || name == "midlevel") && Deferred(source)) {
                    throw std::domain_error("mixed UV and hit-dependent displacement levels");
                }
            }
            const bool       bakeScale = spatial("scale");
            const auto       gain      = bakeScale ? SvmValue{1.f} : operand("scale", 0.01f);
            const ShaderLink output{index, "displacement"};
            textures_.emplace(
                output, ShaderLink{index, bakeScale ? "scaledHeight" : "signedHeight"});
            values_[output] = Displacement(inputs, gain, forward);
            return true;
        }
        const auto height                = operand("height", 0.f);
        const auto midlevel              = operand("midlevel", 0.5f);
        const auto scale                 = operand("scale", 0.01f);
        const auto delta                 = compiler_.Emit(SvmOp::SUBTRACT, height, midlevel);
        const auto distance              = compiler_.Emit(SvmOp::MULTIPLY, delta, scale);
        values_[{index, "displacement"}] = Displacement(inputs, distance, forward);
        return true;
    }
    if (type == "vectorTransform") {
        VectorTransform(index, inputs, forward);
        return true;
    }
    if (type == "objectInfo") {
        /*
         * Keep symbolic operands until liveness is known. Each surviving use
         * becomes an immediate patched at capture, including shared links.
         */
        const auto read = [&](ObjectField field) {
            return compiler_.Emit(SvmOp::OBJECT_INPUT, static_cast<float>(field));
        };
        values_[{index, "location"}] = {
            read(ObjectField::X), read(ObjectField::Y), read(ObjectField::Z)};
        values_[{index, "color"}] = {
            read(ObjectField::RED), read(ObjectField::GREEN), read(ObjectField::BLUE)};
        values_[{index, "alpha"}].fill(read(ObjectField::ALPHA));
        values_[{index, "objectIndex"}].fill(read(ObjectField::OBJECT_INDEX));
        values_[{index, "materialIndex"}].fill(read(ObjectField::MATERIAL_INDEX));
        values_[{index, "random"}].fill(read(ObjectField::RANDOM));
        return true;
    }
    if (type == "vertexColor") {
        const auto& colorLayers = graph.color_layers_;
        const auto  name        = inputs.Property<std::string>("layerName", {});
        const auto  it          = std::ranges::find(colorLayers, name);
        const float slot        = name.empty() ? 0.f : float(1 + (it - colorLayers.begin()));
        const auto read = [&](float field) { return compiler_.Emit(SvmOp::GEOMETRY, field, slot); };
        values_[{index, "color"}] = {read(21.f), read(22.f), read(23.f)};
        values_[{index, "alpha"}].fill(read(24.f));
        return true;
    }
    if (type == "wireframe") {
        /*
         * Read the width at which the nearest edge reaches this sample.
         * Slot zero stays reserved for missing attributes. A literal unit
         * selector keeps the same pipeline layout across unit changes.
         */
        const bool pixels    = inputs.Property<bool>("usePixelSize", false);
        const auto threshold = compiler_.Emit(SvmOp::GEOMETRY, 15.f, pixels ? 2.f : 1.f);
        const auto size      = operand("size", 0.01f);
        /*
         * The forward step includes equality. The path kernel tests
         * squared half-width strictly, including for negative widths.
         */
        const auto factor =
            forward ? compiler_.Emit(
                          SvmOp::SUBTRACT, 1.f, compiler_.Emit(SvmOp::LESS_THAN, size, threshold))
                    : compiler_.Emit(
                          SvmOp::LESS_THAN, threshold, compiler_.Emit(SvmOp::ABSOLUTE, size));
        values_[{index, "factor"}].fill(factor);
        return true;
    }
    if (type == "geometry") {
        /*
         * All backends share the scalar field numbering. The liveness pass
         * discards unused fields and register allocation only sees live axes.
         */
        const auto vector = [&](float base) -> SvmChannels {
            return {
                compiler_.Emit(SvmOp::GEOMETRY, base),
                compiler_.Emit(SvmOp::GEOMETRY, base + 1),
                compiler_.Emit(SvmOp::GEOMETRY, base + 2)};
        };
        values_[{index, "position"}]   = vector(0);
        values_[{index, "normal"}]     = vector(3);
        values_[{index, "trueNormal"}] = vector(6);
        values_[{index, "incoming"}]   = vector(9);
        values_[{index, "backfacing"}].fill(compiler_.Emit(SvmOp::GEOMETRY, 12.f));
        values_[{index, "parametric"}] = {
            compiler_.Emit(SvmOp::GEOMETRY, 13.f), compiler_.Emit(SvmOp::GEOMETRY, 14.f), 0.f};
        values_[{index, "tangent"}] = vector(16);
        values_[{index, "pointiness"}].fill(compiler_.Emit(SvmOp::GEOMETRY, 19.f));
        values_[{index, "randomPerIsland"}].fill(compiler_.Emit(SvmOp::GEOMETRY, 20.f));
        return true;
    }
    if (type == "cameraData") {
        /*
         * Emit virtual lanes in socket order. Liveness removes unused axes
         * before the register allocator assigns any physical storage.
         */
        values_[{index, "vector"}] = {
            compiler_.Emit(SvmOp::CAMERA, 0.f),
            compiler_.Emit(SvmOp::CAMERA, 1.f),
            compiler_.Emit(SvmOp::CAMERA, 2.f)};
        values_[{index, "viewZDepth"}].fill(compiler_.Emit(SvmOp::CAMERA, 3.f));
        values_[{index, "viewDistance"}].fill(compiler_.Emit(SvmOp::CAMERA, 4.f));
        return true;
    }
    if (type == "lightPath") {
        paths_.insert(index);
        return true;
    }
    if (dynamic && type == "lightFalloff") {
        const auto gain      = operand("strength", 100.f);
        const auto smoothing = forward ? SvmValue{0.f} : operand("smooth", 0.f);
        const auto law       = [&](SvmOp op) {
            return forward ? gain : compiler_.Emit(op, gain, smoothing);
        };
        values_[{index, "quadratic"}].fill(law(SvmOp::QUADRATIC));
        values_[{index, "linear"}].fill(law(SvmOp::LINEAR));
        values_[{index, "constant"}].fill(law(SvmOp::CONSTANT));
        return true;
    }
    if (dynamic && (type == "fresnel" || type == "layerWeight")) {
        const auto normal = node.links_.find("normal");
        const bool custom = normal != node.links_.end() || node.inputs_.contains("normal");
        SvmValue   cosine = 0.f;
        if (custom) {
            if (normal != node.links_.end() && Deferred(normal->second)) {
                cosine = ProjectNormal(Read(normal->second));
            } else {
                const auto axis = inputs.Vector("normal", glm::vec3{0});
                cosine          = ProjectNormal({axis.x, axis.y, axis.z});
            }
        }
        const auto incidence = [&](SvmValue control) {
            return compiler_.Emit(
                custom ? SvmOp::CUSTOM_INCIDENCE : SvmOp::INCIDENCE, control, cosine);
        };
        if (type == "fresnel") {
            const auto eta = compiler_.Emit(SvmOp::MAXIMUM, operand("ior", 1.5f), 1.e-5f);
            values_[{index, "factor"}].fill(incidence(eta));
        } else {
            /*
             * Layer Weight has two distinct projections of Blend. Encode the
             * piecewise facing exponent in the same units as a direct binding.
             */
            const auto blend   = operand("blend", 0.5f);
            const auto inverse = compiler_.Emit(SvmOp::SUBTRACT, 1.f, blend);
            const auto denom   = compiler_.Emit(SvmOp::MAXIMUM, 1.e-5f, inverse);
            const auto eta     = compiler_.Emit(SvmOp::DIVIDE, 1.f, denom);
            values_[{index, "fresnel"}].fill(incidence(eta));
            const auto t = compiler_.Emit(
                SvmOp::MINIMUM, compiler_.Emit(SvmOp::MAXIMUM, blend, 0.f), 1.f - 1.e-5f);
            const auto upper =
                compiler_.Emit(SvmOp::DIVIDE, 0.5f, compiler_.Emit(SvmOp::SUBTRACT, 1.f, t));
            const auto lower    = compiler_.Emit(SvmOp::MULTIPLY, t, 2.f);
            const auto choose   = compiler_.Emit(SvmOp::LESS_THAN, t, 0.5f);
            const auto diff     = compiler_.Emit(SvmOp::SUBTRACT, lower, upper);
            const auto exponent = compiler_.Emit(SvmOp::MULTIPLY_ADD, choose, diff, upper);
            const auto code     = compiler_.Emit(SvmOp::SUBTRACT, -1.f, exponent);
            values_[{index, "facing"}].fill(incidence(code));
        }
        return true;
    }
    if (type == "lightFalloff" && !forward) {
        /*
         * A spatial strength is separable from the distance law. Route it through
         * the radiance map so camera motion never changes a texture cache key.
         */
        const float smooth   = inputs.Scalar("smooth", 0.f);
        const float strength = node.spatial_ ? 1.f : inputs.Scalar("strength", 100.f);
        if (node.spatial_) {
            strengths_.emplace(index, node.links_.at("strength"));
        }
        ViewResponse::Term term{
            glm::vec4{0, smooth, strength, ViewResponse::kFalloff},
            glm::vec4{0},
            glm::vec4{1, 1, 1, 0}
        };
        terms_.emplace(ShaderLink{index, "quadratic"}, term);
        term[0].x = 1;
        terms_.emplace(ShaderLink{index, "linear"}, term);
        term[0].x = 2;
        terms_.emplace(ShaderLink{index, "constant"}, term);
        return true;
    }
    if (type == "fresnel" || type == "layerWeight") {
        /*
         * Leave the normal unbound until shading unless an explicit vector was supplied.
         * Keep the custom-normal flag separate to preserve an authored zero vector.
         */
        const auto axis   = inputs.Vector("normal", glm::vec3{0});
        const bool custom = node.links_.contains("normal") || node.inputs_.contains("normal");
        const auto blend  = inputs.Scalar("blend", 0.5f);
        const auto eta    = type == "fresnel" ? std::max(1.e-5f, inputs.Scalar("ior", 1.5f))
                                              : 1.f / std::max(1.e-5f, 1.f - blend);
        ViewResponse::Term term{
            glm::vec4{axis, eta},
            glm::vec4{0, 0, 0, custom ? 1.f : 0.f},
            glm::vec4{1, 1, 1, 0}
        };
        terms_.emplace(ShaderLink{index, type == "fresnel" ? "factor" : "fresnel"}, term);
        if (type == "layerWeight") {
            const float t = std::clamp(blend, 0.f, 1.f - 1.e-5f);
            term[0].w     = -1.f - (t < 0.5f ? 2.f * t : 0.5f / (1.f - t));
            terms_.emplace(ShaderLink{index, "facing"}, term);
        }
        return true;
    }
    /*
     * Defer any operator reached by a varying socket. Endpoints are compact
     * only when the factor is the sole varying input of an affine mapping.
     */
    if (!dynamic) {
        return false;
    }
    /*
     * Products separate exactly across UV and ray domains. Keep one texture
     * in the ordinary material slot so camera motion never invalidates it.
     */
    if (dynamic == 1 && node.links_.size() == 2 && node.spatial_ &&
        (type == "math" || type == "vectorMath") &&
        inputs.Property<std::string>("operation", "ADD") == "MULTIPLY" &&
        !inputs.Property("saturate", false)) {
        const bool  vector  = type == "vectorMath";
        const auto& a       = node.links_.at(vector ? "vector" : "value");
        const auto& b       = node.links_.at(vector ? "vectorB" : "b");
        const auto& signal  = Deferred(a) ? a : b;
        const auto& texture = Deferred(a) ? b : a;
        if (!VariesPerSample(inputs.values_[texture.first])) {
            /*
             * A connected literal on the other side of a live UV
             * product belongs to the register program.
             */
            return Numeric(index, inputs);
        }
        if (!vector &&
            (texture.second == "color" || texture.second == "vector" || texture.second == "uv")) {
            throw std::domain_error("convert spatial color to a scalar before multiplication");
        }
        const ShaderLink output{index, vector ? "vector" : "value"};
        if (vector) {
            values_[output] = Read(signal);
        } else {
            values_[output].fill(Scalar(signal));
        }
        textures_.emplace(output, texture);
        return true;
    }
    const auto factor = node.links_.find("factor");
    if (dynamic == 1 && factor != node.links_.end() && Deferred(factor->second) &&
        (type == "mixColor" || type == "mix" || type == "colorRamp") &&
        inputs.Property<std::string>("dataType", "FLOAT") != "VECTOR" &&
        !inputs.Property("saturate", false) &&
        inputs.Property<std::string>("mode", "MIX") == "MIX" &&
        inputs.Property<std::string>("interpolation", "LINEAR") == "LINEAR" &&
        (!node.ramp_ || (node.ramp_->size() == 2 && node.ramp_->front().position_ == 0 &&
                         node.ramp_->back().position_ == 1))) {
        const auto& link = factor->second;
        if (strengths_.contains(link.first)) {
            throw std::domain_error("spatial falloff remapping");
        }
        const auto found = terms_.find(link);
        if (found != terms_.end() && found->second[1].w == 0.f &&
            glm::vec3{found->second[1]} == glm::vec3{0} &&
            glm::vec3{found->second[2]} == glm::vec3{1}) {
            Remap(index, inputs, found->second);
        } else {
            const auto signal = Scalar(link);
            const auto root   = compiler_.Terminal({signal, signal, signal});
            Remap(
                index,
                inputs,
                {
                    {{float(root), 0, 0, ViewResponse::kProgram}, {0, 0, 0, 0}, {1, 1, 1, 0}}
            });
        }
        if (type == "colorRamp") {
            const auto alpha = node.ramp_ ? node.ramp_->front().color_.a_ : 1.f;
            const auto last  = node.ramp_ ? node.ramp_->back().color_.a_ : 1.f;
            SvmValue   value = alpha;
            if (alpha != last) {
                const auto t = compiler_.Emit(SvmOp::ADD, Scalar(link), 0.f, 0.f, true);
                value        = compiler_.Emit(SvmOp::MULTIPLY_ADD, t, last - alpha, alpha);
            }
            values_[{index, "alpha"}] = {value, value, value};
        }
        return true;
    }
    if (type == "mixSurface") {
        /*
         * The surface compiler must see the two complete incoming closures.
         * Their common weight may itself be an arbitrary numeric expression.
         */
        return false;
    }
    if (Numeric(index, inputs)) {
        return true;
    }
    for (const auto& [name, source] : node.links_) {
        if (Deferred(source)) {
            (void)Destination(type, name);
        }
    }
    return false;
}

/**
 * @brief Collapse linear interpolation into two constant endpoints using the native evaluator.
 * @param index Dense output index of the remapping node.
 * @param inputs Uniform endpoints and a dynamic factor.
 * @param term Response of the input factor.
 * @throws std::domain_error For nonlinear mappings or a second varying argument.
 */
void ViewCompiler::Remap(std::size_t index, const Inputs& inputs, ViewResponse::Term term) {
    auto       node = inputs.node_;
    const auto type =
        inputs.Property<std::string>("dataType", node.type_ == "mix" ? "FLOAT" : "RGBA");
    if (term[0].w == ViewResponse::kFalloff || term[0].w == ViewResponse::kProgram) {
        term[1].w = node.type_ != "mix" || inputs.Property("clampFactor", true) ? 1.f : -1.f;
    }
    node.links_.erase("factor");

    /*
     * Fixed endpoints keep interpolation exact for any number of intermediate
     * ray directions. Reject clamping across a breakpoint in a dependent mix.
     */
    for (unsigned i = 1; i <= 2; ++i) {
        const auto  rgb = glm::vec3{term[i]};
        const float t   = rgb.r == rgb.g && rgb.g == rgb.b
                              ? rgb.r
                              : glm::dot(rgb, glm::vec3{0.2126f, 0.7152f, 0.0722f});
        if (t < 0 || t > 1) {
            throw std::domain_error("clipped response input");
        }
        node.inputs_.insert_or_assign("factor", t);
        const auto result = EvaluateExpression({node, inputs.values_}, {0, 0});
        if (const auto* color = std::get_if<Color>(&result)) {
            term[i] = {color->r_, color->g_, color->b_, term[i].w};
        } else {
            term[i] = {glm::vec3{std::get<float>(result)}, term[i].w};
        }
    }
    terms_.emplace(ShaderLink{index, type == "FLOAT" ? "value" : "color"}, term);
}

/**
 * @brief Detach runtime inputs from a temporary closure before resolving UV textures.
 * @param node Mutable closure declaration owned by the surface compiler.
 * @return Immutable response or null if no ray-dependent signals reach this closure.
 * @throws std::domain_error For an unsupported destination.
 */
std::shared_ptr<const ViewResponse> ViewCompiler::Bind(ShaderNode& node) {
    std::shared_ptr<ViewResponse> response;
    /*
     * Restore detached factors after consuming their ray-dependent partners.
     * This also handles separate color and intensity factors on one emitter.
     */
    decltype(node.links_) products;
    if (!textures_.empty()) {
        for (const auto& [name, link] : node.links_) {
            if (const auto found = textures_.find(link); found != textures_.end()) {
                products.emplace(name, found->second);
            }
        }
    }
    const auto color = node.links_.find(node.type_ == "emission" ? "color" : "emissionColor");
    const auto strength =
        node.links_.find(node.type_ == "emission" ? "strength" : "emissionStrength");
    const bool joint = color != node.links_.end() && strength != node.links_.end() &&
                       Deferred(color->second) && Deferred(strength->second);
    if (joint) {
        /*
         * Both operands share a single program and a single terminal. The
         * closure consumes the combined radiance exactly once.
         */
        auto       rgb  = Read(color->second);
        const auto gain = Scalar(strength->second);
        for (auto& channel : rgb) {
            channel = compiler_.Emit(SvmOp::MULTIPLY, channel, gain);
        }
        response                                    = std::make_shared<ViewResponse>();
        response->terms_[ViewResponse::EMISSION][0] = {
            float(compiler_.Terminal(rgb)), 0, 0, ViewResponse::kProgram};
        node.inputs_.insert_or_assign(color->first, Color{1, 1, 1});
        node.inputs_.insert_or_assign(strength->first, 1.f);
        node.links_.erase(color);
        node.links_.erase(strength);
    }

    for (auto it = node.links_.begin(); it != node.links_.end();) {
        const auto& source = it->second;
        if (!Deferred(source)) {
            ++it;
            continue;
        }
        if (!response) {
            response = std::make_shared<ViewResponse>();
        }
        const auto slot      = Destination(node.type_, it->first);
        const bool intensity = it->first == "strength" || it->first == "emissionStrength";
        const bool tint =
            slot == ViewResponse::BASE || (slot == ViewResponse::EMISSION && !intensity);
        auto& term = response->terms_[slot];
        if (const auto compact = terms_.find(source); compact != terms_.end()) {
            term = compact->second;
            if (!tint) {
                for (unsigned i = 1; i <= 2; ++i) {
                    const float y =
                        glm::dot(glm::vec3{term[i]}, glm::vec3{0.2126f, 0.7152f, 0.0722f});
                    term[i] = {y, y, y, term[i].w};
                }
            }
        } else {
            auto channels = Read(source);
            if (!tint) {
                channels.fill(Scalar(source));
            }
            term[0] = {float(compiler_.Terminal(channels)), 0, 0, ViewResponse::kProgram};
        }
        if (const auto spatial = strengths_.find(source.first); spatial != strengths_.end()) {
            if (!intensity) {
                throw std::domain_error("spatial falloff requires emission strength");
            }
            it->second = spatial->second;
            ++it;
            continue;
        }
        if (tint) {
            node.inputs_.insert_or_assign(it->first, Color{1, 1, 1});
        } else {
            node.inputs_.insert_or_assign(it->first, 1.f);
        }
        it = node.links_.erase(it);
    }
    node.links_.merge(products);
    return response;
}

}
