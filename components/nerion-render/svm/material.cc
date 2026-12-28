/**
 * @file material.cc
 * @brief Lower graph operations shared by CPU and hardware path integrators.
 */

#include "material.h"
#include "object-binding.h"
#include "closure-set.h"
#include "conductor.h"
#include "ray-portal.h"
#include "nodes/inputs.h"
#include "nodes/checker.h"
#include "nodes/expression.h"
#include "nodes/bake.h"
#include "view-compiler.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <ranges>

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
 * @throws std::domain_error For unsupported sockets or a missing source.
 */
TextureCoordinates Mapping(const Inputs& inputs) {
    inputs.Require({"vector", "offset", "rotation", "scale"}, {"transform"});
    const auto source   = inputs.Coordinates();
    const auto rotation = inputs.Vector("rotation", glm::vec3{0});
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
           type == "diffuse" || type == "toon" || type == "sheen" || type == "translucent" ||
           type == "metallic";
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
    } else if (type == "sheen") {
        inputs.Require({"color", "roughness", "normal"}, {"distribution"});
        surface.color_ = inputs.Tint("color", surface.map_, kDiffuse);
        surface.microfacet_ =
            inputs.Property<std::string>("distribution", "MICROFIBER") == "ASHIKHMIN"
                ? MicrofacetModel::ASHIKHMIN
                : MicrofacetModel::MICROFIBER;
        surface.roughness_          = inputs.Scalar("roughness", 0.5f);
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
        const auto distribution = inputs.Property<std::string>("distribution", "MULTI_GGX");
        surface.microfacet_ =
            distribution == "BECKMANN" ? MicrofacetModel::GLASS_BECKMANN : MicrofacetModel::GLASS;
        surface.multiple_scattering_ = distribution == "MULTI_GGX";
        surface.color_               = inputs.Tint("color", surface.map_);
        surface.ior_                 = std::max(1.e-5f, inputs.Scalar("ior", 1.5f));
        surface.roughness_           = inputs.Scalar("roughness", 0);
        surface.transmission_        = 1;
        surface.tint_interface_      = true;
        surface.specular_color_      = surface.color_;
        surface.thickness_           = 1;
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
    } else if (type == "rayPortal") {
        inputs.Require({"color", "position", "direction"});

        /*
         * A disconnected position tracks the hit. An explicit zero vector
         * means the world origin. Retain this distinction on every snapshot.
         */
        auto portal = std::make_shared<RayPortal>();
        if (inputs.node_.inputs_.contains("position") || inputs.node_.links_.contains("position")) {
            portal->position_ = inputs.Vector("position", {});
        }
        portal->direction_          = inputs.Vector("direction", {});
        surface.ray_portal_         = std::move(portal);
        surface.microfacet_         = MicrofacetModel::RAY_PORTAL;
        surface.color_              = inputs.Tint("color", surface.map_, Color{1, 1, 1});
        surface.specular_intensity_ = 0.f;
    } else if (type == "holdout") {
        /*
         * Coverage is evaluated after the nearest hit, never during visibility.
         * Zero opacity here would incorrectly reveal objects behind the matte.
         */
        inputs.Require({});
        surface.microfacet_         = MicrofacetModel::HOLDOUT;
        surface.color_              = {0, 0, 0, 1};
        surface.specular_intensity_ = 0;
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
    if (peak == 0 || peak >= 1 || first < 0 || second < 0) {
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
 * @throws std::domain_error For nested textures or channels outside the finite half range.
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
            if (!std::isfinite(channel) || std::abs(channel) > 65504.f) {
                throw std::domain_error("checker channel out of range");
            }
            /*
             * A downstream scalar socket can use signed or HDR RGB values.
             * The entire tile switches to half storage if any lane needs it.
             */
            if (channel < 0.f || channel > 1.f) {
                precise = true;
                continue;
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
    const auto scale = inputs.Scalar("scale", 5.f);
    auto       coordinates =
        inputs.node_.links_.contains("vector") ? inputs.Coordinates() : TextureCoordinates{};
    coordinates.scale_.x_ *= scale * (0.5f * kCheckerShrink);
    coordinates.scale_.y_ *= scale * (0.5f * kCheckerShrink);
    coordinates.offset_.x_ = CheckerOrigin(coordinates.offset_.x_ * scale);
    coordinates.offset_.y_ = CheckerOrigin(coordinates.offset_.y_ * scale);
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
        inputs.Require({"surface", "volume"});
        std::shared_ptr<MeshStandardMaterial> material;
        if (const auto it = node.links_.find("surface"); it != node.links_.end()) {
            const auto* surface = std::get_if<std::shared_ptr<MeshStandardMaterial>>(
                &inputs.values_[it->second.first]);
            if (!surface || !*surface) {
                throw std::domain_error("Surface requires a surface shader");
            }
            material = *surface;
        } else {
            /*
             * A medium without a BSDF has a null interface. Tracers skip this
             * boundary before sampling a lobe or consuming any bounce budget.
             */
            material               = std::make_shared<MeshStandardMaterial>();
            material->volume_only_ = true;
            material->thickness_   = 1.f;
        }
        if (const auto it = node.links_.find("volume"); it != node.links_.end()) {
            const auto* medium = std::get_if<VolumeCoefficients>(&inputs.values_[it->second.first]);
            if (!medium) {
                throw std::domain_error("Volume requires a volume shader");
            }
            const auto extinction = medium->absorption_ + medium->scattering_;
            if (!std::isfinite(extinction.x) || !std::isfinite(extinction.y) ||
                !std::isfinite(extinction.z)) {
                throw std::domain_error("Volume extinction overflow");
            }
            if (!material->volume_only_ &&
                (medium->has_scatter_ || medium->scattering_ != glm::vec3{} ||
                 medium->emission_ != glm::vec3{})) {
                throw std::domain_error("Scattering and emitting volumes require a null boundary");
            }
            material->has_volume_          = true;
            material->volume_absorption_   = medium->absorption_;
            material->volume_scattering_   = medium->scattering_;
            material->volume_emission_     = medium->emission_;
            material->volume_anisotropy_   = medium->anisotropy_;
            material->volume_distribution_ = medium->distribution_;
            material->forward_volume_anisotropy_ =
                std::clamp(medium->forward_anisotropy_, -0.999f, 0.999f);
            /*
             * Keep the two-pass forward path and the transport kernel across
             * coefficient edits, including transitions through zero emission.
             */
            material->has_volume_scatter_ =
                medium->has_scatter_ || (medium->explicit_coefficients_ && material->volume_only_);
        }
        return material;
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
        : views_(forward),
          graph_(graph),
          size_(size),
          previous_(previous),
          next_(next),
          forward_(forward),
          values_(graph.nodes_.size()) {
    }

    /**
     * @brief Evaluate each uniform once and materialize UV branches at closure boundaries.
     * @return Compiled surface with any required image bindings.
     * @throws std::domain_error For unsupported lobes or invalid value expressions.
     */
    MeshMaterial Compile() {
        const auto uses = PlanUses();
        const auto plan = views_.PlanSignals(graph_, uses);
        for (std::size_t i = 0; i < graph_.nodes_.size(); ++i) {
            if (!uses[i].reachable_) {
                continue;
            }
            const auto& node = graph_.nodes_[i];
            try {
                /*
                 * A direct Geometry Normal link is the native BSDF frame.
                 * Keep the link in the immutable source graph for editing
                 * and reference export, but avoid creating a texture for it.
                 */
                if (UsesSurfaceNormal(node.type_)) {
                    const auto link = node.links_.find("normal");
                    if (link != node.links_.end() && link->second.second == "normal") {
                        const auto& producer    = graph_.nodes_[link->second.first];
                        const bool  passthrough = forward_ && producer.type_ == "bevel" &&
                                                 !producer.inputs_.contains("normal") &&
                                                 !producer.links_.contains("normal");
                        if (producer.type_ == "geometry" || passthrough) {
                            auto closure = node;
                            closure.links_.erase("normal");
                            values_[i] = Resolve(closure);
                            continue;
                        }
                    }
                }
                if (!plan.empty() && plan[i].live_ && node.type_ == "image") {
                    /*
                     * The sampler takes both components from the same program
                     * as its consumers. A dependent read must never inherit
                     * a transform or a previously baked value from this view.
                     */
                    if (plan[i].explicit_uv_) {
                        const auto& source = node.links_.at("vector");
                        if (!node.image_ || !views_.Deferred(source)) {
                            throw std::domain_error("unavailable image or shader coordinates");
                        }
                        views_.Image(i, node.image_, &source);
                        values_[i] = std::monostate{};
                        continue;
                    }
                    /*
                     * Preserve the native view for sibling consumers. Arithmetic
                     * reads its filtered channels from the SVM texture table.
                     */
                    values_[i]       = Resolve(node);
                    const auto* view = std::get_if<std::shared_ptr<const Texture>>(&values_[i]);
                    if (view && *view) {
                        views_.Image(i, *view);
                    } else {
                        /*
                         * Explicit coordinates may need the full UV evaluator.
                         * Pack the filtered color and independent alpha together.
                         * Bake rejects coordinates that require a path or hit.
                         */
                        ShaderNode sample;
                        sample.links_.emplace("color", ShaderLink{i, "color"});
                        sample.links_.emplace("opacity", ShaderLink{i, "alpha"});
                        views_.Image(i, Materialize(sample).texture_);
                    }
                    continue;
                }
                if (!plan.empty() && plan[i].live_ &&
                    (node.type_ == "uvMap" || node.type_ == "coordinates")) {
                    /*
                     * A sampler can consume the coordinate descriptor while an
                     * optical expression reads the same UV from hit registers.
                     */
                    views_.PrimaryUv(i);
                    values_[i] = TextureCoordinates{};
                    continue;
                }
                /*
                 * A pure texture consumer can share arbitrary ancestors with a
                 * register program. Resolve the original graph on its behalf
                 * instead of promoting every user of a live producer.
                 */
                const bool sampled =
                    node.spatial_ && !plan.empty() && !plan[i].live_ && !plan[i].hit_;
                const bool emitted = (uses[i].weight_ && LowerWeight(i, node)) ||
                                     (!sampled && views_.Lower(i, {node, values_}, graph_));
                /*
                 * Mapped coordinates and checkers can serve a sampler
                 * and hit arithmetic together. Preserve the UV transform
                 * and nearest filtering for the sampled branch.
                 */
                const bool dual = !plan.empty() && !plan[i].hit_ &&
                                  (node.type_ == "checker" || node.type_ == "mapping");
                values_[i] = emitted && !dual ? Operand{std::monostate{}} : Resolve(node);
            } catch (const std::domain_error& error) {
                throw std::domain_error(node.type_ + " cannot evaluate " + error.what());
            }
        }
        auto surface =
            std::get<std::shared_ptr<MeshStandardMaterial>>(values_[graph_.nodes_.size() - 1]);
        views_.Publish(*surface);
        surface->side_ = MaterialSide::DOUBLE;
        MeshMaterial result{std::move(*surface)};
        /*
         * Keep unit coverage on the portal leaves until the forward
         * pass combines their transmission with the remaining lobes.
         */
        result.transparent_ |= forward_ && result.HasRayPortal();
        return result;
    }

private:

    /**
     * @brief Identify reachable expressions and scalar chains used only by Mix Shader.
     * @return One entry per dense node, without copying or renumbering the source graph.
     */
    [[nodiscard]] std::vector<SignalUse> PlanUses() const {
        std::vector<SignalUse> uses(graph_.nodes_.size());
        uses.back().reachable_ = true;
        for (std::size_t i = uses.size(); i-- > 0;) {
            auto& use = uses[i];
            if (!use.reachable_) {
                continue;
            }
            const auto& node = graph_.nodes_[i];
            const auto& type = node.type_;
            const bool  scalar =
                type == "math" || type == "clamp" || type == "mapRange" || type == "squeeze" ||
                (type == "mix" &&
                 Inputs{node, values_}.Property<std::string>("dataType", "FLOAT") == "FLOAT");
            use.weight_ &= scalar && node.spatial_;
            use.preview_ = forward_ && (type == "rayPortal" || type == "toon" || type == "sheen" ||
                                        type == "diffuse");
            use.omit_diffuse_width_ = forward_ && type == "principled";
            /*
             * Cut unused edges before texture allocation. In particular
             * a position or direction must not force its shared UV source
             * into the preview's fragment program.
             */
            for (const auto& [port, source] : node.links_) {
                if (!use.Reads(port)) {
                    continue;
                }
                auto& input      = uses[source.first];
                input.reachable_ = true;
                if (!use.weight_ && (type != "mixSurface" || port != "factor")) {
                    input.weight_ = false;
                }
            }
        }
        return uses;
    }

    /**
     * @brief Split purely spatial inputs from expressions that need path state.
     * @param index Dense output index.
     * @param node Scalar operation used only for branch weights.
     * @return True when the operation is evaluated for each shading point.
     * @throws std::domain_error If a spatial field cannot be evaluated in UV space.
     */
    bool LowerWeight(std::size_t index, const ShaderNode& node) {
        /*
         * Preserve the discontinuity of Checker Fac through arithmetic. A
         * filtered RGBA8 bake of the final expression would blur its edges
         * and quantize every new animation weight. Share the binary mask and
         * evaluate the remaining operations with the live SVM operands.
         */
        const auto binary = [&](const ShaderLink& link) {
            return link.second == "value" && graph_.nodes_[link.first].type_ == "checker";
        };
        if (!std::ranges::any_of(node.links_, [&](const auto& entry) {
                return views_.Deferred(entry.second) || binary(entry.second);
            })) {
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
                sink.links_.emplace(binary(source) ? "factor" : "strength", source);
                fields.emplace(link, Materialize(sink, true).texture_);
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
     * @brief Reduce scalar expressions driven by one checker to two parameter samples.
     * @param sink Diffuse width, packed roughness and metalness, fade width or refraction index.
     * @return A two-cell repeating texture, or null for a general spatial bake.
     * @throws std::domain_error If either parameter is nonfinite.
     */
    std::shared_ptr<const Texture> CheckerParameters(const ShaderNode& sink) const {
        if (sink.links_.empty() || !std::ranges::all_of(sink.links_, [](const auto& input) {
                return input.first == "diffuseRoughness" || input.first == "roughness" ||
                       input.first == "metalness" || input.first == "opticalRoughness" ||
                       input.first == "ior";
            })) {
            return {};
        }

        /*
         * Follow varying dependencies only. A second checker, a separate UV
         * read or a nonlinear input mapping invalidates the two-value model.
         * The original texture already owns scale, translation and wrapping.
         */
        const auto& nodes  = graph_.nodes_;
        const auto  native = [&](std::size_t i) -> const Texture* {
            if (const auto* tile = std::get_if<CheckerBinding>(&values_[i])) {
                return tile->data_.get();
            }
            const auto* texture = std::get_if<std::shared_ptr<const Texture>>(&values_[i]);
            return texture ? texture->get() : nullptr;
        };
        const bool diffuse = sink.links_.contains("diffuseRoughness");
        const bool optical =
            sink.links_.contains("opticalRoughness") || sink.links_.contains("ior");
        const auto& first = sink.links_.begin()->second;
        if (first.second == "value" && nodes[first.first].type_ == "checker" &&
            !sink.links_.contains("ior") &&
            std::ranges::all_of(
                sink.links_, [&](const auto& entry) { return entry.second == first; })) {
            /*
             * A direct factor needs no graph walk, arithmetic or float storage.
             */
            const auto* view = native(first.first);
            if (!view) {
                return {};
            }
            const std::uint8_t red   = diffuse ? 0 : 255;
            const std::uint8_t green = optical || sink.links_.contains("roughness") ? 0 : 255;
            const std::uint8_t blue  = sink.links_.contains("metalness") ? 0 : 255;
            Image              data{
                             {2, 2},
                             {red,
                              green, blue,
                              255, 255,
                              255, 255,
                              255, 255,
                              255, 255,
                              255, red,
                              green, blue,
                              255}
            };
            auto map = std::make_shared<Texture>(
                std::move(data), TextureColorSpace::LINEAR, view->Sampling());
            return Texture::WithCoordinates(std::move(map), view->Coordinates());
        }

        std::vector<bool> live(nodes.size());
        for (const auto& [name, link] : sink.links_) {
            live[link.first] = true;
        }
        const Texture*           view   = nullptr;
        std::size_t              source = 0;
        std::vector<std::size_t> schedule;
        for (auto i = nodes.size(); i-- > 0;) {
            if (!live[i]) {
                continue;
            }
            const auto& node = nodes[i];
            if (node.type_ == "checker") {
                if (view) {
                    return {};
                }
                view = native(i);
                if (!view) {
                    return {};
                }
                source = i;
                continue;
            }
            if (ReadsCoordinates(node) || node.type_ == "displacement") {
                return {};
            }
            schedule.push_back(i);
            for (const auto& [name, link] : node.links_) {
                if (Varies(link)) {
                    live[link.first] = true;
                }
            }
        }
        if (!view) {
            return {};
        }

        /*
         * Evaluate in dependency order, including any shared split or
         * arithmetic nodes just once per cell. Read authored values before
         * any color normalization or conversion to half precision.
         */
        auto         values = values_;
        const Inputs checker{nodes[source], values};
        const Inputs outputs{sink, values};
        const auto   sample = [&](bool odd) {
            const auto rgb = odd ? checker.Vector("colorA", glm::vec3{0.8f})
                                   : checker.Vector("colorB", glm::vec3{0.2f});
            values[source] = glm::vec4{rgb, odd ? 1.f : 0.f};
            for (auto i : std::views::reverse(schedule)) {
                values[i] = EvaluateExpression({nodes[i], values}, {0, 0}, forward_);
            }
            const float matte  = diffuse ? outputs.Scalar("diffuseRoughness", 1.f) : 1.f;
            const float width  = outputs.Scalar(optical ? "opticalRoughness" : "roughness", 1.f);
            const float second = outputs.Scalar(optical ? "ior" : "metalness", 1.f);
            if (!std::isfinite(matte) || !std::isfinite(width) || !std::isfinite(second)) {
                throw std::domain_error("Nonfinite checker parameters");
            }
            return glm::vec3{matte, width, second};
        };
        const auto                 even = sample(false);
        const auto                 odd  = sample(true);
        std::vector<std::uint16_t> words;
        words.reserve(16);
        for (auto cell : {even, odd, odd, even}) {
            for (float channel : {cell.x, cell.y, cell.z, 1.f}) {
                words.push_back(glm::packHalf1x16(std::clamp(channel, -65504.f, 65504.f)));
            }
        }
        auto map = Texture::FromRgba16f({2, 2}, std::move(words), view->Sampling());
        return Texture::WithCoordinates(std::move(map), view->Coordinates());
    }

    /**
     * @brief Find the smallest aligned grid for a nearest-sampled checker weight.
     * @param sink Binding for a single scalar field in primary UV space.
     * @return One texel per cell or the original bake size for general signals.
     */
    [[nodiscard]] PixelSize MaskExtent(const ShaderNode& sink) const {
        const auto factor = sink.links_.find("factor");
        if (factor == sink.links_.end() || factor->second.second != "value") {
            return size_;
        }
        const auto& tile   = graph_.nodes_[factor->second.first];
        const auto  vector = tile.links_.find("vector");
        if (tile.type_ != "checker" || tile.links_.size() != 1 || vector == tile.links_.end() ||
            graph_.nodes_[vector->second.first].type_ != "uvMap") {
            return size_;
        }

        /*
         * Mask samplers address the unit square without a UV transform. Both
         * axes must partition exactly or shrinking moves a sampled boundary.
         * Linked scales and transformed coordinates keep the general bake.
         */
        const auto scale = Inputs{tile, values_}.Scalar("scale", 5.f);
        if (!(scale >= 1.f && scale <= std::min(size_.width_, size_.height_)) ||
            std::floor(scale) != scale) {
            return size_;
        }
        const auto cells = static_cast<int>(scale);
        if (size_.width_ % cells != 0 || size_.height_ % cells != 0) {
            return size_;
        }
        return {cells, cells};
    }

    /**
     * @brief Reuse only maps whose input programs, dimensions and channel packing match.
     * @param sink Synthetic texture binding with links into the frozen graph.
     * @param standaloneMask Allow a compact grid when no color field inherits its size.
     * @return Shared immutable texture for the current publication.
     * @throws std::domain_error For inputs that cannot be baked.
     */
    BakedMap Materialize(const ShaderNode& sink, bool standaloneMask = false) {
        const auto extent = standaloneMask ? MaskExtent(sink) : size_;
        BakeKey    key;
        key.width_  = extent.width_;
        key.height_ = extent.height_;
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
                entry->second = Bake(graph_, sink, extent, forward_);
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
        if (forward_ && type == "rayPortal" &&
            (node.links_.contains("position") || node.links_.contains("direction"))) {
            /*
             * Uniform and spatial portals share the same preview inputs.
             * Detach ignored operands before either evaluator reads them.
             */
            auto portal = node;
            portal.links_.erase("position");
            portal.links_.erase("direction");
            return Resolve(portal);
        }
        if (forward_ && type == "principled" &&
            (node.links_.contains("diffuseRoughness") ||
             node.inputs_.contains("diffuseRoughness"))) {
            /*
             * The viewport keeps the independent specular socket. Remove
             * only the ignored input from this variant's closure copy.
             */
            auto preview = node;
            preview.links_.erase("diffuseRoughness");
            preview.inputs_.erase("diffuseRoughness");
            return Resolve(preview);
        }
        if (forward_ && (type == "toon" || type == "sheen" ||
                         (type == "diffuse" && (node.links_.contains("roughness") ||
                                                node.inputs_.contains("roughness"))))) {
            /*
             * EEVEE retains only tint and normal. Drop the disconnected
             * scalar bindings before allocating any parameter maps.
             */
            auto diffuse  = node;
            diffuse.type_ = "diffuse";
            diffuse.properties_.clear();
            for (const auto* port : {"size", "smooth", "roughness"}) {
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
                    if (inputs.PlanarMapping()) {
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
                             type == "rayPortal" || type == "holdout" || type == "emission" ||
                             type == "normalMap" || type == "output";
        const bool dynamic = ReadsCoordinates(node) || std::ranges::any_of(node.links_, varying);
        if (type == "volumeCoefficients" || type == "principledVolume") {
            if (dynamic) {
                throw std::domain_error("Volume coefficients require uniform inputs");
            }
            return type == "principledVolume" ? VolumeCoefficients::Principled(inputs, forward_)
                                              : VolumeCoefficients::FromInputs(inputs);
        }
        if (type == "volumeAbsorption" || type == "volumeScatter") {
            const bool scatter = type == "volumeScatter";
            if (scatter) {
                inputs.Require(
                    {"color", "density", "anisotropy", "ior", "alpha", "backscatter", "diameter"},
                    {"phase"});
            } else {
                inputs.Require({"color", "density"});
            }
            if (dynamic) {
                throw std::domain_error("Volume coefficients require uniform inputs");
            }
            std::shared_ptr<const Texture> map;
            const auto                     color   = inputs.Tint("color", map, kDiffuse);
            const auto                     density = std::max(inputs.Scalar("density", 1.f), 0.f);
            const glm::vec3                tint{color.r_, color.g_, color.b_};
            if (scatter) {
                return VolumeCoefficients::Scatter(inputs, glm::max(tint, glm::vec3{0}) * density);
            }
            return VolumeCoefficients{glm::max(1.f - tint, glm::vec3{0}) * density};
        }
        if (type == "mixSurface" || type == "addSurface") {
            /*
             * Each branch contributes extinction, before exponentiation. The
             * same compiled coefficient can feed multiple independent branches.
             */
            const auto medium = [&](const char* name) -> const VolumeCoefficients* {
                const auto it = node.links_.find(name);
                return it == node.links_.end()
                           ? nullptr
                           : std::get_if<VolumeCoefficients>(&values_[it->second.first]);
            };
            const auto* first  = medium("first");
            const auto* second = medium("second");
            if (first || second) {
                if (!first || !second || dynamic) {
                    throw std::domain_error(
                        "expected two homogeneous volumes and a uniform weight");
                }
                const bool  add = type == "addSurface";
                const float b   = add ? 1.f : std::clamp(inputs.Scalar("factor", 0.5f), 0.f, 1.f);
                const float a   = add ? 1.f : 1.f - b;
                return VolumeCoefficients::Combine(*first, *second, a, b);
            }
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
            /*
             * Diffuse fusion can resample both layers onto the mask grid.
             * A textured color or emission must retain its original detail.
             */
            const Inputs inputs{source, values_};
            const auto&  left  = inputs.Surface("first");
            const auto&  right = inputs.Surface("second");
            const bool   independent =
                !left.map_ && !right.map_ && !left.emissive_map_ && !right.emissive_map_;
            const auto mask = Materialize(factor, independent).texture_;
            return views_.SpatialLayer(inputs, mask);
        }
        ShaderNode node     = source;
        const auto response = views_.Bind(node);
        const auto radiance = BindRadiance(node);
        /*
         * Spatial fields that cannot run at the hit retain their own
         * red-channel texture. The specular width and metalness can have
         * unrelated coordinates and independent publication lifetimes.
         */
        std::shared_ptr<const Texture> diffuseMap;
        if (const auto field = node.links_.find("diffuseRoughness");
            node.type_ == "principled" && field != node.links_.end() && Varies(field->second)) {
            ShaderNode sink;
            sink.links_.emplace(field->first, field->second);
            diffuseMap = Materialize(sink).texture_;
            node.inputs_.insert_or_assign(field->first, 1.f);
            node.links_.erase(field);
        }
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
                (node.type_ == "refraction" || node.type_ == "glass" || node.type_ == "glossy") &&
                (name == "roughness" || name == "ior");
            const bool diffuse = node.type_ == "diffuse" && name == "roughness";
            if (boundary || diffuse || cone || (node.type_ == "sheen" && name == "roughness") ||
                ((node.type_ == "principled" || node.type_ == "metallic") &&
                 (name == "roughness" || name == "metalness"))) {
                /*
                 * A spatial roughness can exceed one before multiplication
                 * by a live signal. Keep its half-float packing distinct in
                 * the bake key even when IOR is entirely register-driven.
                 */
                const auto packedName = diffuse || (boundary && name == "roughness")
                                            ? "opticalRoughness"
                                        : cone ? (name == "size" ? "roughness" : "metalness")
                                               : name;
                packed.links_.emplace(packedName, link);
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
        auto  result                   = Evaluate({node, values_});
        auto& surface                  = *std::get<std::shared_ptr<MeshStandardMaterial>>(result);
        surface.view_response_         = response;
        surface.diffuse_roughness_map_ = std::move(diffuseMap);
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
