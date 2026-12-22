/**
 * @file material.cc
 * @brief Lower graph operations shared by CPU and hardware path integrators.
 */

#include "material.h"
#include "object-binding.h"
#include "conductor.h"
#include "nodes/inputs.h"
#include "nodes/expression.h"
#include "nodes/bake.h"
#include "view-compiler.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Default diffuse reflectance in the material catalog.
 */
constexpr Color kDiffuse{0.8f, 0.8f, 0.8f, 1};

/**
 * @brief Apply a linear scale to the RGB channels without changing coverage.
 * @param tint Linear color.
 * @param scale Radiometric multiplier.
 * @return Scaled linear RGB and the original alpha.
 */
Color Scale(Color tint, float scale) noexcept {
    return {tint.r_ * scale, tint.g_ * scale, tint.b_ * scale, tint.a_};
}

/**
 * @brief Keep a point mapping in the UV plane for device texture sampling.
 * @param inputs UV source with uniform translation, rotation and scale.
 * @return Scale, then rotation about Z, then translation in UV units.
 * @throws std::domain_error For a different source space, chained transforms or 3D rotation.
 */
TextureCoordinates Mapping(const Inputs& inputs) {
    inputs.Require({"vector", "offset", "rotation", "scale"}, {"transform"});
    const auto source   = inputs.Coordinates();
    const auto rotation = inputs.Vector("rotation", glm::vec3{0});
    if (inputs.Property<std::string>("transform", "POINT") != "POINT" ||
        inputs.node_.links_.at("vector").second != "uv" || rotation.x != 0 || rotation.y != 0) {
        throw std::domain_error("only a planar UV point mapping is supported");
    }

    /*
     * A flat image discards Z. The device stores the same two-dimensional affine
     * transform on a lightweight view, so several maps can share one image allocation.
     */
    const auto offset = inputs.Vector("offset", glm::vec3{0});
    const auto scale  = inputs.Vector("scale", glm::vec3{1});
    return {
        source.channel_, {offset.x, offset.y},
         { scale.x,  scale.y},
         rotation.z
    };
}

/**
 * @brief Identify closures whose unconnected normal already reads Geometry Normal.
 * @param type Registered graph node name.
 * @return True for a scattering closure with a normal input.
 */
bool UsesSurfaceNormal(std::string_view type) noexcept {
    return type == "principled" || type == "glass" || type == "refraction" || type == "glossy" ||
           type == "diffuse" || type == "toon" || type == "translucent" || type == "metallic";
}

/**
 * @brief Bind a graph normal with its sampled representation and decoding parameters.
 * @param inputs Surface sockets and compiled image operands.
 * @param surface Material receiving the optional normal map.
 * @throws std::domain_error For a normal input without a supported map or gradient descriptor.
 */
void SetNormal(const Inputs& inputs, MeshStandardMaterial& surface) {
    if (const auto link = inputs.node_.links_.find("normal"); link != inputs.node_.links_.end()) {
        /*
         * The closure retains the image independently of the temporary normal descriptor.
         */
        const auto* binding =
            std::get_if<std::shared_ptr<MeshStandardMaterial>>(&inputs.values_[link->second.first]);
        const auto* normal = binding ? binding->get() : nullptr;
        if (!normal) {
            throw std::domain_error("normal");
        }
        surface.normal_map_       = normal->normal_map_;
        surface.normal_map_space_ = normal->normal_map_space_;
        surface.normal_scale_     = normal->normal_scale_;
    } else if (inputs.node_.inputs_.contains("normal")) {
        throw std::domain_error("normal");
    }
}

/**
 * @brief Translate the supported Principled layers to native GGX and diffuse parameters.
 * @param inputs Authored socket overrides with upstream constants and images.
 * @return Double-sided surface in linear working space.
 * @throws std::domain_error For lobes or inputs requiring graph execution.
 */
MeshStandardMaterial Principled(const Inputs& inputs) {
    inputs.Require(
        {"baseColor",
         "metalness",
         "roughness",
         "ior",
         "opacity",
         "normal",
         "diffuseRoughness",
         "specular",
         "specularTint",
         "anisotropy",
         "anisotropyRotation",
         "transmission",
         "coat",
         "coatRoughness",
         "sheen",
         "sheenRoughness",
         "sheenTint",
         "emissionColor",
         "emissionStrength",
         "filmThickness",
         "filmIor"},
        {"distribution"});

    /*
     * Base alpha and transmission have different meanings. A refracting solid keeps
     * coverage and bends rays through its back faces.
     */
    MeshStandardMaterial surface;
    surface.microfacet_ = MicrofacetModel::PRINCIPLED;
    surface.multiple_scattering_ =
        inputs.Property<std::string>("distribution", "MULTI_GGX") == "MULTI_GGX";
    surface.color_              = inputs.Tint("baseColor", surface.map_, kDiffuse);
    surface.opacity_            = std::clamp(inputs.Scalar("opacity", 1), 0.0f, 1.0f);
    surface.transparent_        = surface.opacity_ < 1;
    surface.metalness_          = inputs.Scalar("metalness", 0);
    surface.roughness_          = inputs.Scalar("roughness", 0.5f);
    surface.diffuse_roughness_  = inputs.Scalar("diffuseRoughness", 0);
    surface.ior_                = inputs.Scalar("ior", 1.5f);
    surface.transmission_       = inputs.Scalar("transmission", 0);
    surface.thickness_          = 1;
    surface.specular_intensity_ = std::clamp(inputs.Scalar("specular", 0.5f), 0.f, 1.f) * 2;
    surface.specular_color_     = inputs.Tint("specularTint", surface.specular_color_map_);
    surface.anisotropy_         = inputs.Scalar("anisotropy", 0);
    surface.anisotropy_rotation_ =
        inputs.Scalar("anisotropyRotation", 0) * 2 * std::numbers::pi_v<float>;
    surface.clearcoat_           = inputs.Scalar("coat", 0);
    surface.clearcoat_roughness_ = inputs.Scalar("coatRoughness", 0.03f);
    surface.sheen_color_ =
        Scale(inputs.Tint("sheenTint", surface.sheen_color_map_), inputs.Scalar("sheen", 0));
    surface.sheen_roughness_           = inputs.Scalar("sheenRoughness", 0.5f);
    surface.emissive_                  = inputs.Tint("emissionColor", surface.emissive_map_);
    surface.emissive_intensity_        = inputs.Scalar("emissionStrength", 0);
    surface.iridescence_ior_           = inputs.Scalar("filmIor", 1.33f);
    surface.iridescence_thickness_min_ = inputs.Scalar("filmThickness", 0);
    surface.iridescence_thickness_max_ = surface.iridescence_thickness_min_;
    surface.iridescence_               = surface.iridescence_thickness_min_ > 0 ? 1 : 0;
    SetNormal(inputs, surface);
    return surface;
}

/**
 * @brief Construct a single diffuse, glossy, transmissive or emissive closure.
 * @param inputs Source node and available operands.
 * @return Standard surface with unrelated lobes disabled.
 * @throws std::domain_error For an unsupported node or input.
 */
MeshStandardMaterial Closure(const Inputs& inputs) {
    const auto& type = inputs.node_.type_;
    if (type == "principled") {
        return Principled(inputs);
    }

    /*
     * Disable the default dielectric reflection for pure diffuse and emissive surfaces.
     * A real emissive lobe also participates in the mesh-light sampling distribution.
     */
    MeshStandardMaterial surface;
    if (type == "emission") {
        inputs.Require({"color", "strength"});

        /*
         * A zero specular level on the standard metallic model still reflects
         * at grazing angles. A black diffuse lobe has zero throughput for
         * every incident direction, including light from adjacent emitters.
         */
        surface.microfacet_         = MicrofacetModel::DIFFUSE;
        surface.color_              = {0, 0, 0, 1};
        surface.specular_intensity_ = 0;
        surface.emissive_           = inputs.Tint("color", surface.emissive_map_);
        surface.emissive_intensity_ = inputs.Scalar("strength", 1);
    } else if (type == "diffuse") {
        inputs.Require({"color", "roughness", "normal"});
        surface.color_              = inputs.Tint("color", surface.map_, kDiffuse);
        surface.microfacet_         = MicrofacetModel::DIFFUSE;
        surface.diffuse_roughness_  = inputs.Scalar("roughness", 0);
        surface.specular_intensity_ = 0;
    } else if (type == "toon") {
        inputs.Require({"color", "size", "smooth", "normal"}, {"component"});
        surface.color_      = inputs.Tint("color", surface.map_, kDiffuse);
        surface.microfacet_ = inputs.Property<std::string>("component", "DIFFUSE") == "GLOSSY"
                                  ? MicrofacetModel::TOON_GLOSSY
                                  : MicrofacetModel::TOON_DIFFUSE;
        /*
         * Use the two independent scalar slots of a standard surface. The
         * tracer converts them into angles after applying maps and programs.
         */
        surface.roughness_          = inputs.Scalar("size", 0.5f);
        surface.metalness_          = inputs.Scalar("smooth", 0.f);
        surface.specular_intensity_ = 0;
    } else if (type == "translucent") {
        inputs.Require({"color", "normal"});
        surface.color_              = inputs.Tint("color", surface.map_, kDiffuse);
        surface.microfacet_         = MicrofacetModel::TRANSLUCENT;
        surface.specular_intensity_ = 0;
    } else if (type == "refraction") {
        inputs.Require({"color", "roughness", "ior", "normal"}, {"distribution"});
        /*
         * Refraction is a complete transmission lobe. The tint applies once
         * at each crossing and no Fresnel energy goes to a reflection event.
         */
        const auto distribution = inputs.Property<std::string>("distribution", "BECKMANN");
        surface.microfacet_     = distribution == "BECKMANN" ? MicrofacetModel::REFRACTION_BECKMANN
                                                             : MicrofacetModel::REFRACTION_GGX;
        surface.color_          = inputs.Tint("color", surface.map_);
        surface.ior_            = std::max(1.e-5f, inputs.Scalar("ior", 1.45f));
        surface.roughness_      = inputs.Scalar("roughness", 0);
        surface.specular_intensity_  = 0;
        surface.transmission_        = 1;
        surface.thickness_           = 1;
        surface.tint_interface_      = true;
        surface.multiple_scattering_ = false;
    } else if (type == "glass") {
        inputs.Require({"color", "roughness", "ior", "normal"}, {"distribution"});
        surface.microfacet_ = MicrofacetModel::GLASS;
        surface.multiple_scattering_ =
            inputs.Property<std::string>("distribution", "MULTI_GGX") == "MULTI_GGX";
        surface.color_          = inputs.Tint("color", surface.map_);
        surface.ior_            = inputs.Scalar("ior", 1.5f);
        surface.roughness_      = inputs.Scalar("roughness", 0);
        surface.transmission_   = 1;
        surface.tint_interface_ = true;
        surface.specular_color_ = surface.color_;
        surface.thickness_      = 1;
    } else if (type == "metallic") {
        inputs.Require(
            {"baseColor",
             "edgeTint",
             "ior",
             "extinction",
             "roughness",
             "anisotropy",
             "rotation",
             "normal"},
            {"distribution", "fresnelType"});
        /*
         * A fully metallic Principled lobe and Metallic BSDF use the same
         * F82 response. The complex model also keeps n and k for path hits.
         */
        surface.microfacet_ = MicrofacetModel::PRINCIPLED;
        surface.metalness_  = 1;
        surface.multiple_scattering_ =
            inputs.Property<std::string>("distribution", "MULTI_GGX") == "MULTI_GGX";
        surface.roughness_           = inputs.Scalar("roughness", 0.5f);
        surface.anisotropy_          = std::clamp(inputs.Scalar("anisotropy", 0), 0.f, 1.f);
        surface.anisotropy_rotation_ = inputs.Scalar("rotation", 0) * 2 * std::numbers::pi_v<float>;
        if (inputs.Property<std::string>("fresnelType", "F82") == "PHYSICAL_CONDUCTOR") {
            surface.conductor_ = std::make_shared<const Conductor>(
                inputs.Vector("ior", {2.757f, 2.513f, 2.231f}),
                inputs.Vector("extinction", {3.867f, 3.404f, 3.009f}));
            const auto face         = surface.conductor_->Forward(1.f);
            const auto edge         = surface.conductor_->Forward(1.f / 7.f);
            surface.color_          = {face.x, face.y, face.z, 1};
            surface.specular_color_ = {edge.x, edge.y, edge.z, 1};
        } else {
            surface.color_ = inputs.Tint("baseColor", surface.map_, {0.617f, 0.577f, 0.540f, 1});
            surface.specular_color_ =
                inputs.Tint("edgeTint", surface.specular_color_map_, {0.695f, 0.726f, 0.770f, 1});
        }
    } else if (type == "glossy") {
        inputs.Require({"color", "roughness", "stretch", "rotation", "normal"}, {"distribution"});
        surface.microfacet_ = MicrofacetModel::GLOSSY;
        surface.multiple_scattering_ =
            inputs.Property<std::string>("distribution", "MULTI_GGX") == "MULTI_GGX";
        surface.color_               = inputs.Tint("color", surface.map_, kDiffuse);
        surface.roughness_           = inputs.Scalar("roughness", 0.5f);
        surface.anisotropy_          = inputs.Scalar("stretch", 0);
        surface.anisotropy_rotation_ = inputs.Scalar("rotation", 0) * 2 * std::numbers::pi_v<float>;
        surface.metalness_           = 1;
    } else if (type == "transparent") {
        inputs.Require({});
        surface.opacity_     = 0;
        surface.transparent_ = true;
    } else {
        throw std::domain_error("node");
    }
    SetNormal(inputs, surface);
    return surface;
}

/**
 * @brief Minimize the worst channel error of both checker colors in one half-float texture.
 * @param first Linear value in odd cells.
 * @param second Linear value in even cells.
 * @return Gain shared by the two encoded endpoints.
 */
float CheckerGain(float first, float second) noexcept {
    const float peak = std::max(first, second);
    if (peak == 0 || peak == 1) {
        return 1;
    }
    /*
     * Nearby half values below one have spacing 1/2048. A short search at graph
     * compilation keeps both endpoints accurate when their ratio rounds poorly.
     * The shader still does a single texture read and one color multiplication.
     */
    const auto error = [](float value, float gain) {
        const auto texel = glm::unpackHalf1x16(glm::packHalf1x16(value / gain));
        return std::abs(value - texel * gain);
    };
    float gain  = peak;
    float worst = std::max(error(first, gain), error(second, gain));
    for (int i = 1; i < 16 && worst > 0; ++i) {
        const float candidate = peak / (1.f - float(i) / 2048.f);
        if (candidate > 1) {
            break;
        }
        const float difference = std::max(error(first, candidate), error(second, candidate));
        if (difference < worst) {
            gain  = candidate;
            worst = difference;
        }
    }
    return gain;
}

/**
 * @brief Tile one two-by-two pattern using the hardware texture address unit.
 * @param inputs Uniform colors and a planar UV transform.
 * @return Byte-exact samples or a normalized color texture with per-channel gains.
 * @throws std::domain_error For nested textures or colors outside the unit interval.
 */
Operand Checker(const Inputs& inputs) {
    inputs.Require({"vector", "colorA", "colorB", "scale"});
    std::shared_ptr<const Texture> source;
    const auto                     a = inputs.Tint("colorA", source, kDiffuse);
    const auto                     b = inputs.Tint("colorB", source, {0.2f, 0.2f, 0.2f, 1});
    if (source || inputs.node_.inputs_.contains("vector")) {
        throw std::domain_error("checker requires planar UVs and uniform colors");
    }
    Image pixels{
        {2, 2},
        {}
    };
    pixels.pixels_.reserve(16);
    bool precise = false;
    for (const auto color : {b, a, a, b}) {
        for (const float channel : {color.r_, color.g_, color.b_, color.a_}) {
            if (channel < 0 || channel > 1) {
                throw std::domain_error("checker channel out of range");
            }
            const auto encoded = static_cast<std::uint8_t>(std::lround(channel * 255));
            precise |= channel != float(encoded) / 255.f;
            pixels.pixels_.push_back(encoded);
        }
    }

    /*
     * One repeat contains two cells. Scale both the origin and the axes so an
     * upstream translation is expressed in the original UV space.
     */
    const auto scale = inputs.Scalar("scale", 5.f) * 0.5f;
    auto       coordinates =
        inputs.node_.links_.contains("vector") ? inputs.Coordinates() : TextureCoordinates{};
    coordinates.scale_.x_ *= scale;
    coordinates.scale_.y_ *= scale;
    coordinates.offset_.x_ *= scale;
    coordinates.offset_.y_ *= scale;
    const TextureSampling sampler{
        TextureSampling::Filter::NEAREST,
        TextureSampling::Filter::NEAREST,
        TextureSampling::Mipmap::NONE,
        TextureSampling::Wrap::REPEAT,
        TextureSampling::Wrap::REPEAT};
    if (precise) {
        /*
         * Choose separate gains for RGB. Normal maps consume the original
         * unscaled channels, including their independent alpha channel.
         */
        const auto store = [&](glm::vec3 divisor) {
            std::vector<std::uint16_t> words;
            words.reserve(16);
            for (const auto color : {b, a, a, b}) {
                const auto rgb = glm::vec3{color.r_, color.g_, color.b_} / divisor;
                for (const auto channel : {rgb.r, rgb.g, rgb.b, color.a_}) {
                    words.push_back(glm::packHalf1x16(channel));
                }
            }
            return Texture::WithCoordinates(
                Texture::FromRgba16f({2, 2}, std::move(words), sampler), coordinates);
        };
        const glm::vec3 divisor{
            CheckerGain(a.r_, b.r_), CheckerGain(a.g_, b.g_), CheckerGain(a.b_, b.b_)};
        const auto raw = store(glm::vec3{1});
        if (divisor == glm::vec3{1}) {
            return raw;
        }
        return CheckerBinding{
            {divisor.r, divisor.g, divisor.b, 1},
            store(divisor), raw
        };
    }
    return Texture::WithCoordinates(
        std::make_shared<Texture>(std::move(pixels), TextureColorSpace::LINEAR, sampler),
        coordinates);
}

/**
 * @brief Lower one node after compiling its dependencies.
 * @param inputs Node and prior output values.
 * @return Uniform value, deferred image or surface closure.
 * @throws std::domain_error When the native path tracer needs a different representation.
 */
Operand Evaluate(const Inputs& inputs) {
    const auto& node = inputs.node_;
    if (node.type_ == "checker") {
        return Checker(inputs);
    }
    if (node.type_ == "image" && node.image_) {
        inputs.Require({"vector"});
        if (node.links_.contains("vector") || node.inputs_.contains("vector")) {
            return Texture::WithCoordinates(node.image_, inputs.Coordinates());
        }
        return node.image_;
    }
    if (node.type_ == "normalMap") {
        inputs.Require({"strength", "color"}, {"convention"});

        /*
         * Only tangent-space normal textures can use the native normal-map slot.
         */
        MeshStandardMaterial normal;
        (void)inputs.Tint("color", normal.normal_map_);
        const float strength = inputs.Scalar("strength", 1);
        const bool  directX  = inputs.Property<std::string>("convention", "OPENGL") == "DIRECTX";
        normal.normal_scale_ = {strength, directX ? -strength : strength};
        normal.normal_map_space_ = NormalMapSpace::TANGENT_STRENGTH;
        if (!normal.normal_map_ &&
            (node.inputs_.contains("color") || node.links_.contains("color"))) {
            throw std::domain_error("constant normal");
        }
        return std::make_shared<MeshStandardMaterial>(std::move(normal));
    }
    if (node.type_ == "output") {
        inputs.Require({"surface"});
        return inputs.values_[node.links_.at("surface").first];
    }
    return std::make_shared<MeshStandardMaterial>(Closure(inputs));
}

/**
 * @brief Compile one graph with a cache of texture outputs shared across all closure inputs.
 */
class SurfaceCompiler final {
public:

    /**
     * @brief Reserve stable result slots before resolving any material connections.
     * @param graph Frozen nodes borrowed during compilation.
     * @param size Working dimensions for generated textures.
     * @param next Bindings shared by both variants during compilation.
     * @param forward Use the filtered spectral operators.
     * @param previous Prior bindings retained until the new surface is complete.
     */
    SurfaceCompiler(
        const CompiledGraph& graph,
        PixelSize            size,
        const BakeCache&     previous,
        BakeCache&           next,
        bool                 forward)
        : graph_(graph),
          size_(size),
          previous_(previous),
          next_(next),
          forward_(forward),
          values_(graph.nodes_.size()) {
    }

    /**
     * @brief Evaluate each uniform once and materialize UV branches at closure boundaries.
     * @return Complete native material with shared texture storage.
     * @throws std::domain_error For unsupported lobes or invalid value expressions.
     */
    MeshMaterial Compile() {
        const auto weights = WeightExpressions();
        const auto liveUv  = LiveCoordinates();
        for (std::size_t i = 0; i < graph_.nodes_.size(); ++i) {
            const auto& node = graph_.nodes_[i];
            try {
                /*
                 * A direct Geometry Normal link is the native BSDF frame.
                 * Keep the link in the immutable source graph for editing
                 * and reference export, but avoid creating a texture for it.
                 */
                if (UsesSurfaceNormal(node.type_)) {
                    const auto link = node.links_.find("normal");
                    if (link != node.links_.end() && link->second.second == "normal" &&
                        graph_.nodes_[link->second.first].type_ == "geometry") {
                        auto closure = node;
                        closure.links_.erase("normal");
                        values_[i] = Resolve(closure);
                        continue;
                    }
                }
                if (!liveUv.empty() && liveUv[i] && node.type_ == "uvMap") {
                    views_.PrimaryUv(i);
                    values_[i] = std::monostate{};
                    continue;
                }
                if ((weights[i] && LowerWeight(i, node)) ||
                    views_.Lower(i, {node, values_}, forward_, graph_)) {
                    values_[i] = std::monostate{};
                } else {
                    values_[i] = Resolve(node);
                }
            } catch (const std::domain_error& error) {
                throw std::domain_error(node.type_ + " cannot evaluate " + error.what());
            }
        }
        auto surface =
            std::get<std::shared_ptr<MeshStandardMaterial>>(values_[graph_.nodes_.size() - 1]);
        views_.Publish(*surface);
        surface->side_ = MaterialSide::DOUBLE;
        MeshMaterial result{std::move(*surface)};
        return result;
    }

private:

    /**
     * @brief Select UV inputs that can be evaluated directly at shading points.
     * @return Empty for a bake or a bit per node in the analytic coordinate subgraph.
     */
    [[nodiscard]] std::vector<bool> LiveCoordinates() const {
        /*
         * Walk from displacement and wire widths to the UV leaves. Avoid allocating the
         * mask on ordinary materials. Image and procedural texture nodes
         * continue to use the existing filtered map scheduler.
         */
        const auto& nodes = graph_.nodes_;
        if (nodes.empty() || !nodes.back().spatial_) {
            return {};
        }
        std::vector<bool> live;
        for (auto i = nodes.size(); i-- > 0;) {
            const auto& node = nodes[i];
            if (!node.spatial_) {
                continue;
            }
            if (node.type_ == "displacement" || node.type_ == "vectorDisplacement" ||
                node.type_ == "wireframe") {
                if (live.empty()) {
                    live.resize(nodes.size());
                }
            } else {
                if (live.empty() || !live[i]) {
                    continue;
                }
                const auto& type = node.type_;
                if (type != "uvMap" && type != "separate" && type != "combine" && type != "math" &&
                    type != "vectorMath" && type != "mapRange" && type != "clamp") {
                    return {};
                }
            }
            for (const auto& [name, link] : node.links_) {
                if (nodes[link.first].spatial_) {
                    live[link.first] = true;
                }
            }
        }

        /*
         * Consumers outside this chain can require a texture coordinate
         * descriptor, for example a shared Image Texture input. Leave the
         * whole chain on the UV scheduler when those requirements differ.
         */
        if (!live.empty()) {
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                if (live[i] || nodes[i].type_ == "displacement" ||
                    nodes[i].type_ == "vectorDisplacement" || nodes[i].type_ == "wireframe") {
                    continue;
                }
                for (const auto& [name, link] : nodes[i].links_) {
                    if (live[link.first]) {
                        return {};
                    }
                }
            }
        }
        return live;
    }

    /**
     * @brief Find scalar chains used only by Mix Shader factors.
     * @return Eligibility per dense node. Any use outside a weight chain retains ordinary binding.
     */
    std::vector<bool> WeightExpressions() const {
        std::vector<bool> weights(graph_.nodes_.size(), true);
        for (std::size_t i = weights.size(); i-- > 0;) {
            const auto& node = graph_.nodes_[i];
            const auto& type = node.type_;
            const bool  scalar =
                type == "math" || type == "clamp" || type == "mapRange" || type == "squeeze" ||
                (type == "mix" &&
                 Inputs{node, values_}.Property<std::string>("dataType", "FLOAT") == "FLOAT");
            weights[i] = weights[i] && scalar && node.spatial_;
            if (!weights[i]) {
                for (const auto& [port, source] : node.links_) {
                    if (type != "mixSurface" || port != "factor") {
                        weights[source.first] = false;
                    }
                }
            }
        }
        return weights;
    }

    /**
     * @brief Split purely spatial inputs from expressions that need path state.
     * @param index Dense output index.
     * @param node Scalar operation used only for branch weights.
     * @return True when the operation is evaluated for each shading point.
     * @throws std::domain_error If a spatial field cannot be evaluated in UV space.
     */
    bool LowerWeight(std::size_t index, const ShaderNode& node) {
        if (!std::ranges::any_of(
                node.links_, [&](const auto& entry) { return views_.Deferred(entry.second); })) {
            return false;
        }
        std::map<ShaderLink, std::shared_ptr<const Texture>> fields;
        for (const auto& [port, link] : node.links_) {
            const auto& source = views_.MaskSource(link);
            if (Varies(source) && !views_.Deferred(source) && !fields.contains(link)) {
                /*
                 * Preserve signed intermediate values. The Mix Shader node
                 * clamps only the final factor after all arithmetic.
                 */
                ShaderNode sink;
                sink.links_.emplace("strength", source);
                fields.emplace(link, Materialize(sink).texture_);
            }
        }
        views_.LowerWeight(index, {node, values_}, fields);
        return true;
    }

    /**
     * @brief Interpolate direct UV colors over the closed unit square.
     * @return One immutable ramp shared across materials and frames.
     */
    static std::shared_ptr<const Texture> UvColors() {
        /*
         * Fixed-point filtering of a two-texel ramp can move a coordinate by
         * a whole display code. Subdivide into binary-exact intervals so even
         * eight-bit interpolation weights resolve increments of 1/4096.
         */
        static const auto kRamp = [] {
            constexpr int              kIntervals = 16;
            constexpr int              kWidth     = kIntervals + 1;
            std::vector<std::uint16_t> words;
            words.reserve(kWidth * kWidth * 4);
            for (int y = 0; y < kWidth; ++y) {
                for (int x = 0; x < kWidth; ++x) {
                    words.push_back(glm::packHalf1x16(float(x) / kIntervals));
                    words.push_back(glm::packHalf1x16(float(y) / kIntervals));
                    words.push_back(0);
                    words.push_back(glm::packHalf1x16(1.f));
                }
            }

            /*
             * Put both UV endpoints on texel centers to avoid an edge seam.
             */
            TextureCoordinates coordinates;
            coordinates.scale_  = {float(kIntervals) / kWidth, float(kIntervals) / kWidth};
            coordinates.offset_ = {0.5f / kWidth, 0.5f / kWidth};
            return Texture::WithCoordinates(
                Texture::FromRgba16f({kWidth, kWidth}, std::move(words)), coordinates);
        }();
        return kRamp;
    }

    /**
     * @brief Bind a binary checker directly in the packed surface parameter channels.
     * @param sink Requested outputs in the material's roughness and metalness map.
     * @return Two-cell nearest-filtered view, or null for a general bake.
     */
    std::shared_ptr<const Texture> CheckerParameters(const ShaderNode& sink) const {
        if (sink.links_.empty()) {
            return {};
        }
        const auto& link = sink.links_.begin()->second;
        if (link.second != "value" || graph_.nodes_[link.first].type_ != "checker" ||
            !std::ranges::all_of(sink.links_, [&](const auto& item) {
                return (item.first == "roughness" || item.first == "metalness") &&
                       item.second == link;
            })) {
            return {};
        }

        /*
         * Native checker bindings already include UV scale, translation and
         * repeat. A nonlinear coordinate expression still needs a spatial bake.
         */
        const auto& value = values_[link.first];
        const auto* tile  = std::get_if<CheckerBinding>(&value);
        const auto* view =
            tile ? &tile->data_ : std::get_if<std::shared_ptr<const Texture>>(&value);
        if (!view || !*view) {
            return {};
        }
        const std::uint8_t green = sink.links_.contains("roughness") ? 0 : 255;
        const std::uint8_t blue  = sink.links_.contains("metalness") ? 0 : 255;
        Image              data{
                         {2, 2},
                         {255, green, blue, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, green, blue, 255}
        };
        auto map = std::make_shared<Texture>(
            std::move(data), TextureColorSpace::LINEAR, (*view)->Sampling());
        return Texture::WithCoordinates(std::move(map), (*view)->Coordinates());
    }

    /**
     * @brief Reuse only maps whose input programs, dimensions and channel packing match.
     * @param sink Synthetic texture binding with links into the frozen graph.
     * @return Shared immutable texture for the current publication.
     * @throws std::domain_error For inputs that cannot be baked.
     */
    BakedMap Materialize(const ShaderNode& sink) {
        BakeKey key;
        key.width_  = size_.width_;
        key.height_ = size_.height_;
        key.sources_.reserve(sink.links_.size());
        for (const auto& [name, link] : sink.links_) {
            const auto& source = graph_.nodes_.at(link.first);
            if (forward_ && source.type_ == "displacement") {
                /*
                 * Normal conventions differ across renderers. Only a
                 * filtered distance input requires a separate UV texture.
                 */
                for (const auto& [port, field] : source.links_) {
                    if (port == "height" || port == "midlevel" ||
                        (port == "scale" && link.second == "scaledHeight")) {
                        key.filtered_ |= graph_.nodes_[field.first].filtered_;
                    }
                }
            } else {
                key.filtered_ |= forward_ && source.filtered_;
            }
            key.sources_.emplace_back(name, source.id_, source.revision_, link.second);
        }
        auto [entry, created] = next_.try_emplace(std::move(key));
        if (created) {
            const auto hit = previous_.find(entry->first);
            if (hit != previous_.end()) {
                entry->second = hit->second;
            } else if (
                sink.links_.size() == 1 && sink.links_.contains("color") &&
                sink.links_.at("color").second == "uv") {
                entry->second.texture_ = UvColors();
            } else if (auto parameters = CheckerParameters(sink)) {
                entry->second.texture_ = std::move(parameters);
            } else {
                entry->second = Bake(graph_, sink, size_, forward_);
            }
        }
        return entry->second;
    }

    /**
     * @brief Identify operands whose values depend on the surface point.
     * @param link Connection to a previously compiled producer.
     * @return True for sample-dependent data, including directly bindable images.
     */
    bool Varies(const ShaderLink& link) const noexcept {
        return VariesPerSample(values_[link.first]);
    }

    /**
     * @brief Keep native UV transforms and images whenever the device can sample them directly.
     * @param node Operation in dependency order.
     * @return Uniform, deferred expression marker, texture or surface.
     * @throws std::domain_error For unbound resources and invalid closures.
     */
    Operand Resolve(const ShaderNode& node) {
        const auto& type = node.type_;
        if (forward_ && type == "toon") {
            /*
             * EEVEE retains only tint and normal. Drop the disconnected
             * scalar bindings before allocating any parameter maps.
             */
            auto diffuse  = node;
            diffuse.type_ = "diffuse";
            diffuse.properties_.clear();
            for (const auto* port : {"size", "smooth"}) {
                diffuse.links_.erase(port);
                diffuse.inputs_.erase(port);
            }
            return Resolve(diffuse);
        }
        if (type == "coordinates" || type == "uvMap") {
            return TextureCoordinates{};
        }
        const Inputs inputs{node, values_};
        const auto   varying = [&](const auto& item) { return Varies(item.second); };
        if (type == "mapping" || type == "checker" || type == "image") {
            if (type == "image" && !node.image_) {
                throw std::domain_error("unbound image");
            }
            const auto source = node.links_.find("vector");
            if (type != "image" &&
                (source != node.links_.end() || node.inputs_.contains("vector")) &&
                !std::ranges::any_of(node.links_, varying)) {
                return EvaluateExpression(inputs, {0, 0}, forward_);
            }
            const bool direct =
                source == node.links_.end() ||
                std::holds_alternative<TextureCoordinates>(values_[source->second.first]);
            const bool parameters = std::ranges::any_of(node.links_, [&](const auto& item) {
                return item.first != "vector" && Varies(item.second);
            });
            if (direct && !parameters && !node.inputs_.contains("vector")) {
                if (type == "mapping") {
                    const auto rotation = inputs.Vector("rotation", glm::vec3{0});
                    if (source != node.links_.end() && source->second.second == "uv" &&
                        rotation.x == 0 && rotation.y == 0 &&
                        inputs.Property<std::string>("transform", "POINT") == "POINT") {
                        return Mapping(inputs);
                    }
                } else {
                    return Evaluate(inputs);
                }
            }
            return std::monostate{};
        }
        if (type == "bump") {
            inputs.Require({"height", "strength", "distance"}, {"invert"});

            /*
             * An unconnected or constant height has zero derivatives in both directions.
             */
            auto normal = std::make_shared<MeshStandardMaterial>();
            if (!node.links_.contains("height")) {
                return normal;
            }

            /*
             * Cache only height derivatives. Multiple bump nodes may share the same
             * field while applying independent distances, strengths and orientations.
             */
            ShaderNode sink;
            sink.links_.emplace("height", node.links_.at("height"));

            /*
             * Uniform strength and signed world distance travel with the individual material.
             */
            const auto slopes         = Materialize(sink);
            const auto distance       = inputs.Scalar("distance", 0.001f);
            const auto sign           = inputs.Property("invert", false) ? -1.f : 1.f;
            normal->normal_map_       = slopes.texture_;
            normal->normal_map_space_ = NormalMapSpace::HEIGHT_GRADIENT;
            normal->normal_scale_     = {
                std::max(0.f, inputs.Scalar("strength", 1)),
                distance * sign * slopes.derivative_unit_};
            return normal;
        }
        const bool closure = UsesSurfaceNormal(type) || type == "transparent" ||
                             type == "emission" || type == "normalMap" || type == "output";
        const bool dynamic = ReadsCoordinates(node) || std::ranges::any_of(node.links_, varying);
        if (type == "mixSurface" || type == "addSurface") {
            if (auto layered = views_.Layer(inputs, dynamic)) {
                return layered;
            }

            /*
             * A purely spatial mask retains its independent texture blend.
             */
            return BindMaps(node);
        }
        if (!closure) {
            if (dynamic) {
                return std::monostate{};
            }
            return EvaluateExpression(inputs, {0, 0}, forward_);
        }
        return dynamic ? BindMaps(node) : Evaluate(inputs);
    }

    /**
     * @brief Separate spatial emission strength from a uniform, independently editable tint.
     * @param node Temporary surface declaration. Consumed spatial links are detached.
     * @return Shared radiance map, or null when the strength is a scalar uniform.
     * @throws std::domain_error If an input cannot be evaluated in the common UV frame.
     */
    std::shared_ptr<const Texture> BindRadiance(ShaderNode& node) {
        const bool standalone = node.type_ == "emission";
        if (!standalone && node.type_ != "principled") {
            return {};
        }
        const auto gain = node.links_.find(standalone ? "strength" : "emissionStrength");
        if (gain == node.links_.end() || !Varies(gain->second)) {
            return {};
        }

        /*
         * The device has one RGB radiance binding. Combine spatial tint and
         * gain in a single pass when both vary. Keep a constant tint outside
         * the map key so animation can reuse the same intensity image.
         */
        ShaderNode radiance;

        /*
         * Forward falloff is the identity even for a texture. Use the original
         * input as the cache key so a smoothing edit cannot rebuild its map.
         */
        const auto& producer = graph_.nodes_[gain->second.first];
        const auto& source   = forward_ && producer.type_ == "lightFalloff"
                                   ? producer.links_.at("strength")
                                   : gain->second;
        radiance.links_.emplace("strength", source);
        node.inputs_.insert_or_assign(gain->first, 1.f);
        node.links_.erase(gain);
        const auto tint = node.links_.find(standalone ? "color" : "emissionColor");
        if (tint != node.links_.end() && Varies(tint->second)) {
            radiance.links_.emplace("color", tint->second);
            node.inputs_.insert_or_assign(tint->first, Color{1, 1, 1});
            node.links_.erase(tint);
        }
        return Materialize(radiance).texture_;
    }

    /**
     * @brief Route varying closure parameters to their native texture slots.
     * @param source Unmodified frozen closure.
     * @return Bound surface or normal descriptor.
     * @throws std::domain_error For a varying parameter without a device representation.
     */
    Operand BindMaps(const ShaderNode& source) {
        if (source.type_ == "mixSurface") {
            ShaderNode  factor;
            const auto& original = source.links_.at("factor");
            const auto& spatial  = views_.MaskSource(original);
            /*
             * Keep signed and over-range products until the final mix clamp.
             */
            factor.links_.emplace(spatial == original ? "factor" : "strength", spatial);
            const auto mask = Materialize(factor).texture_;
            return views_.SpatialLayer({source, values_}, mask);
        }
        ShaderNode node     = source;
        const auto response = views_.Bind(node);
        const auto radiance = BindRadiance(node);
        ShaderNode packed;
        ShaderNode coverage;
        if (const auto alpha = source.links_.find("opacity");
            alpha != source.links_.end() && Varies(alpha->second)) {
            coverage.links_.emplace("opacity", alpha->second);
            node.links_.erase("opacity");
            node.inputs_.insert_or_assign("opacity", 1.f);
            if (const auto tint = node.links_.find("baseColor");
                tint != node.links_.end() && Varies(tint->second)) {
                coverage.links_.emplace("color", tint->second);
                node.links_.erase("baseColor");
                node.inputs_.insert_or_assign("baseColor", Color{1, 1, 1});
            }
        }
        /*
         * The response compiler may have factored out a UV producer. Bake that
         * link, never the original expression that also needs the camera.
         */
        for (const auto& [name, original] : source.links_) {
            const auto active = node.links_.find(name);
            if (active == node.links_.end() || !Varies(active->second)) {
                continue;
            }
            const auto& link = active->second;
            const bool  cone = node.type_ == "toon" && (name == "size" || name == "smooth");
            const bool  boundary =
                node.type_ == "refraction" && (name == "roughness" || name == "ior");
            if (boundary || cone ||
                ((node.type_ == "principled" || node.type_ == "metallic") &&
                 (name == "roughness" || name == "metalness"))) {
                packed.links_.emplace(
                    cone ? (name == "size" ? "roughness" : "metalness") : name, link);
                node.links_.erase(name);
                node.inputs_.insert_or_assign(name, 1.f);
                continue;
            }
            if (name != "color" && name != "baseColor" && name != "specularTint" &&
                name != "edgeTint" && name != "sheenTint" && name != "emissionColor") {
                throw std::domain_error("varying " + name);
            }
            if (link.second == "color" &&
                (std::holds_alternative<CheckerBinding>(values_[link.first]) ||
                 std::holds_alternative<std::shared_ptr<const Texture>>(values_[link.first]))) {
                continue;
            }
            const auto [entry, created] = maps_.try_emplace(link, values_.size());
            if (created) {
                ShaderNode sink;
                sink.links_.emplace("color", link);
                values_.emplace_back(Materialize(sink).texture_);
            }
            node.links_.at(name) = {entry->second, "color"};
        }
        auto  result           = Evaluate({node, values_});
        auto& surface          = *std::get<std::shared_ptr<MeshStandardMaterial>>(result);
        surface.view_response_ = response;
        if (radiance) {
            surface.emissive_map_ = radiance;
        }
        if (!coverage.links_.empty()) {
            auto& material        = *std::get<std::shared_ptr<MeshStandardMaterial>>(result);
            material.map_         = Materialize(coverage).texture_;
            material.transparent_ = true;
        }
        if (!packed.links_.empty()) {
            std::get<std::shared_ptr<MeshStandardMaterial>>(result)->metallic_roughness_map_ =
                Materialize(packed).texture_;
        }
        return result;
    }

    /**
     * @brief Sparse runtime bindings shared by the reachable surfaces.
     */
    ViewCompiler views_;

    /**
     * @brief Input snapshot and the resolution used for varying expressions.
     */
    const CompiledGraph& graph_;
    PixelSize            size_;

    /**
     * @brief Cache owned by the graph editor and the live maps of this publication.
     */
    const BakeCache& previous_;
    BakeCache&       next_;

    /**
     * @brief Resolve the optional filtered spectrum for raster draws.
     */
    bool forward_;

    /**
     * @brief Dense dependency slots followed by shared maps indexed by producer and socket.
     */
    std::vector<Operand>              values_;
    std::map<ShaderLink, std::size_t> maps_;
};

}

/**
 * @brief Retain the reachable path inputs when the graph includes a legacy Squeeze.
 * @param graph Original immutable topology shared with the forward compiler.
 * @return Dense path topology with each affected consumer's own default intact.
 * @details The legacy node has no Cycles output socket. A missing link differs
 * from a constant value because each consumer can have a different default.
 */
[[nodiscard]] static CompiledGraph PathInputs(const CompiledGraph& graph) {
    const auto&       nodes = graph.nodes_;
    std::vector<bool> live(nodes.size());
    live.back() = true;
    for (std::size_t i = nodes.size(); i-- > 0;) {
        if (!live[i]) {
            continue;
        }
        for (const auto& [name, link] : nodes[i].links_) {
            if (nodes[link.first].type_ != "squeeze") {
                live[link.first] = true;
            }
        }
    }
    /*
     * Preserve source ids and revisions for texture reuse while remapping
     * the compact operand array. A disconnected UV input is no longer varying.
     */
    CompiledGraph result;
    result.color_layers_ = graph.color_layers_;
    result.uv_layers_    = graph.uv_layers_;
    result.attributes_   = graph.attributes_;
    result.nodes_.reserve(nodes.size());
    std::vector<std::size_t> offsets(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (!live[i]) {
            continue;
        }
        offsets[i] = result.nodes_.size();
        auto& node = result.nodes_.emplace_back(nodes[i]);
        std::erase_if(node.links_, [&](const auto& input) { return !live[input.second.first]; });
        node.spatial_ = ReadsCoordinates(node);
        for (auto& [name, link] : node.links_) {
            link.first = offsets[link.first];
            node.spatial_ |= result.nodes_[link.first].spatial_;
        }
    }
    return result;
}

/**
 * @brief Compile an immutable graph without retaining authoring state.
 * @param graph Nodes sorted by dependency, receiving any filtered surface on success.
 * @param size Texture resolution for varying inputs.
 * @param bakes Cache of textures from the previous successful publication.
 * @return Direct surface used by ray shading and graphs without filtered nodes.
 * @throws std::domain_error When an operation cannot be represented.
 */
MeshMaterial CompileSurface(CompiledGraph& graph, PixelSize size, BakeCache& bakes) {
    /*
     * Resolve exact names once across the flattened graph, before the two
     * render paths prune their own dependencies. The instruction holds a
     * local index, never a process-wide name hash or a mesh address.
     */
    for (const auto& node : graph.nodes_) {
        if (node.type_ == "attribute") {
            const auto property = [&](std::string_view key, std::string fallback) {
                const auto it = node.properties_.find(key);
                return it == node.properties_.end() ? fallback : std::get<std::string>(it->second);
            };
            const std::pair request{
                property("attributeType", "GEOMETRY"), property("attributeName", {})};
            if (std::ranges::find(graph.attributes_, request) == graph.attributes_.end()) {
                graph.attributes_.push_back(request);
            }
            continue;
        }
        const bool tangent = node.type_ == "tangent";
        if (!tangent && node.type_ != "vertexColor") {
            continue;
        }
        const auto it = node.properties_.find(tangent ? "uvMap" : "layerName");
        if (it == node.properties_.end()) {
            continue;
        }
        const auto& name   = std::get<std::string>(it->second);
        auto&       layers = tangent ? graph.uv_layers_ : graph.color_layers_;
        if (!name.empty() && std::ranges::find(layers, name) == layers.end()) {
            layers.push_back(name);
        }
    }
    /*
     * Replace the previous cache only when both variants succeed. Purely
     * non-spectral maps use one cache entry across both compilation passes.
     */
    BakeCache   next;
    const auto  path   = graph.has_squeeze_ ? PathInputs(graph) : CompiledGraph{};
    const auto& source = graph.has_squeeze_ ? path : graph;
    auto        result = SurfaceCompiler{source, size, bakes, next, false}.Compile();
    if (graph.nodes_.back().filtered_) {
        graph.forward_ = std::make_shared<MeshMaterial>(
            SurfaceCompiler{graph, size, bakes, next, true}.Compile());
    }
    graph.object_fields_ = ObjectFields(result);
    graph.forward_object_fields_ =
        graph.forward_ ? ObjectFields(*graph.forward_) : graph.object_fields_;
    bakes.swap(next);
    return result;
}

}
