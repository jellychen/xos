/**
 * @file trace-surface.cc
 * @brief Evaluate Nerion material maps using the original vertex channels.
 */

#include "trace-surface.h"
#include "trace-texture.h"
#include "../scene/cube-texture.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Interpolate a vertex attribute in the query primitive's original order.
 * @param scene Captured vertex stream.
 * @param hit Hit barycentrics and primitive index.
 * @param choose Callable selecting an attribute from a captured vertex.
 * @return Barycentrically interpolated value.
 */
template <class Choose>
auto Interpolate(const TraceScene& scene, const TraceHit& hit, Choose choose) noexcept {
    const auto& vertices = scene.faces_[hit.triangle_].vertices_;
    return choose(scene.vertices_[vertices[0]]) * (1 - hit.u_ - hit.v_) +
           choose(scene.vertices_[vertices[1]]) * hit.u_ +
           choose(scene.vertices_[vertices[2]]) * hit.v_;
}

/**
 * @brief Sample one material map using its selected interpolation channel.
 * @param scene Captured geometry.
 * @param hit Triangle hit.
 * @param texture Optional map, with white as the neutral default.
 * @return Linear RGBA sample.
 */
glm::vec4 SampleMap(
    const TraceScene&                     scene,
    const TraceHit&                       hit,
    const std::shared_ptr<const Texture>& texture) noexcept {
    if (!texture) {
        return glm::vec4{1};
    }
    const auto channel = texture->Coordinates().channel_;
    return SampleTraceTexture(
        *texture, Interpolate(scene, hit, [channel](const TraceVertex& vertex) {
            return vertex.uv_[channel];
        }));
}

/**
 * @brief Test world-space half spaces against a surface point.
 * @param planes Authored clipping equations.
 * @param point Intersection in world coordinates.
 * @param intersection Whether all planes must reject the point.
 * @return True when the point is clipped.
 */
bool IsClipped(std::span<const ClippingPlane> planes, glm::vec3 point, bool intersection) noexcept {
    const auto rejects = [&](const ClippingPlane& plane) {
        const auto n = plane.normal_;
        return glm::dot(glm::vec3{n.x_, n.y_, n.z_}, point) + plane.constant_ < 0;
    };
    return !planes.empty() && (intersection ? std::ranges::all_of(planes, rejects)
                                            : std::ranges::any_of(planes, rejects));
}

/**
 * @brief Normalize a finite interpolated vector or use a trusted geometric fallback.
 * @param value Normal or tangent.
 * @param fallback Unit vector used for a degenerate input.
 * @return Unit direction.
 */
glm::vec3 NormalizeOr(glm::vec3 value, glm::vec3 fallback) noexcept {
    const auto squared = glm::dot(value, value);
    return squared > 0 && std::isfinite(squared) ? value / std::sqrt(squared) : fallback;
}

/**
 * @brief Transform a tangent-space normal using authored tangent signs or UV derivatives.
 * @param scene Captured per-vertex attributes.
 * @param hit Accepted triangle intersection.
 * @param channel UV channel used by the normal or bump texture.
 * @param mapped Unit or unnormalized normal in the texture's tangent frame.
 * @param normal Interpolated normal facing the incoming direction.
 * @return Perturbed unit normal.
 */
glm::vec3 ToTraceTangentNormal(
    const TraceScene& scene,
    const TraceHit&   hit,
    unsigned          channel,
    glm::vec3         mapped,
    glm::vec3         normal) noexcept {
    auto tangent =
        Interpolate(scene, hit, [](const TraceVertex& vertex) { return vertex.tangent_; });
    auto sign =
        Interpolate(scene, hit, [](const TraceVertex& vertex) { return vertex.tangent_sign_; });
    if (channel != 0 || glm::dot(tangent, tangent) < 1e-12f || sign == 0) {
        const auto& face        = scene.faces_[hit.triangle_];
        const auto& p           = scene.primitives_[hit.triangle_].positions_;
        const auto  a           = scene.vertices_[face.vertices_[0]].uv_[channel];
        const auto  b           = scene.vertices_[face.vertices_[1]].uv_[channel] - a;
        const auto  c           = scene.vertices_[face.vertices_[2]].uv_[channel] - a;
        const auto  determinant = b.x * c.y - c.x * b.y;
        if (std::abs(determinant) <= 1e-12f) {
            return normal;
        }
        const auto edge1     = glm::vec3{p[1] - p[0]};
        const auto edge2     = glm::vec3{p[2] - p[0]};
        tangent              = (c.y * edge1 - b.y * edge2) / determinant;
        const auto bitangent = (b.x * edge2 - c.x * edge1) / determinant;
        sign                 = glm::dot(glm::cross(normal, tangent), bitangent) < 0 ? -1.0f : 1.0f;
    }
    tangent              = NormalizeOr(tangent - normal * glm::dot(tangent, normal), glm::vec3{0});
    const auto bitangent = glm::cross(normal, tangent) * (sign < 0 ? -1.0f : 1.0f);
    return NormalizeOr(tangent * mapped.x + bitangent * mapped.y + normal * mapped.z, normal);
}

/**
 * @brief Evaluate the authored object-space normal, tangent-space normal or bump map.
 * @param scene Captured per-vertex attributes.
 * @param hit Accepted triangle intersection.
 * @param settings Material with a bound normal or bump map.
 * @param normal Interpolated normal facing the incoming direction.
 * @param front Whether the authored front face is hit.
 * @return Perturbed unit normal.
 */
glm::vec3 EvaluateNormalMap(
    const TraceScene&        scene,
    const TraceHit&          hit,
    const MeshLitParameters& settings,
    glm::vec3                normal,
    bool                     front) noexcept {
    if (settings.normal_map_) {
        auto mapped = glm::vec3{SampleMap(scene, hit, settings.normal_map_)} * 2.0f - 1.0f;
        if (settings.normal_map_space_ == NormalMapSpace::OBJECT) {
            const auto&     draw = scene.draws_[scene.faces_[hit.triangle_].draw_];
            const glm::mat3 model{draw.model_};
            return glm::determinant(model) != 0
                       ? NormalizeOr(
                             glm::inverseTranspose(model) * (front ? mapped : -mapped), normal)
                       : normal;
        }
        mapped.x *= settings.normal_scale_.x_;
        mapped.y *= settings.normal_scale_.y_;
        return ToTraceTangentNormal(
            scene, hit, settings.normal_map_->Coordinates().channel_, mapped, normal);
    }
    const auto& map     = *settings.bump_map_;
    const auto  channel = map.Coordinates().channel_;
    const auto  uv =
        Interpolate(scene, hit, [channel](const TraceVertex& value) { return value.uv_[channel]; });
    const auto size = map.GetImage().size_;
    const auto step = glm::vec2{1.0f / std::max(size.width_, 1), 1.0f / std::max(size.height_, 1)};
    const auto base = SampleTraceTexture(map, uv).r;
    const auto horizontal = SampleTraceTexture(map, uv + glm::vec2{step.x, 0}).r;
    const auto vertical   = SampleTraceTexture(map, uv + glm::vec2{0, step.y}).r;
    const glm::vec3 mapped{
        (base - horizontal) * settings.bump_scale_, (base - vertical) * settings.bump_scale_, 1};
    return ToTraceTangentNormal(scene, hit, channel, mapped, normal);
}

/**
 * @brief Resolve an authored unlit, view-normal, Matcap or depth-preview color.
 * @param scene Captured camera and geometry state.
 * @param hit Material interpolation point.
 * @param incoming Direction from the preceding path vertex.
 * @param material Captured mesh material.
 * @param surface World-space shading data and current linear material tint.
 * @return Scene-linear color before display encoding.
 */
glm::vec3 UnlitTraceColor(
    const TraceScene&   scene,
    const TraceHit&     hit,
    glm::vec3           incoming,
    const MeshMaterial& material,
    const TraceSurface& surface) noexcept {
    const auto      n = surface.normal_;
    const glm::vec3 viewNormal{
        glm::dot(n, scene.right_), glm::dot(n, scene.up_), -glm::dot(n, scene.forward_)};
    if (material.Normal()) {
        return viewNormal * 0.5f + 0.5f;
    }
    if (const auto* matcap = material.Matcap()) {
        const auto delta = scene.eye_ - surface.position_;
        const auto view  = NormalizeOr(
            glm::vec3{
                glm::dot(delta, scene.right_),
                glm::dot(delta, scene.up_),
                -glm::dot(delta, scene.forward_)},
            {0, 0, 1});
        const auto across = NormalizeOr({view.z, 0, -view.x}, {1, 0, 0});
        const auto up     = glm::cross(view, across);
        const auto disk =
            glm::vec2{glm::dot(across, viewNormal), glm::dot(up, viewNormal)} * 0.495f + 0.5f;
        const auto tint =
            matcap->matcap_ ? glm::vec3{SampleTraceTexture(*matcap->matcap_, {disk.x, 1 - disk.y})}
                            : glm::vec3{glm::mix(0.2f, 0.8f, disk.y)};
        return surface.color_ * tint;
    }
    if (const auto* depth = material.Depth()) {
        const auto eyeDepth = glm::dot(surface.position_ - scene.eye_, scene.forward_);
        const auto depthValue =
            scene.orthographic_
                ? (eyeDepth - scene.near_) / (scene.far_ - scene.near_)
                : (std::isfinite(scene.far_) ? scene.far_ / (scene.far_ - scene.near_) : 1.0f) *
                      (1.0f - scene.near_ / std::max(eyeDepth, scene.near_));
        const auto value = std::clamp(depthValue, 0.0f, 1.0f);
        if (depth->depth_packing_ == DepthPacking::BASIC) {
            return glm::vec3{1 - value};
        }
        if (value == 1) {
            return {1, 1, depth->depth_packing_ == DepthPacking::RG ? 0.0f : 1.0f};
        }
        const auto r = value * 256.0f;
        const auto g = glm::fract(r) * 256.0f;
        if (depth->depth_packing_ == DepthPacking::RG) {
            return {std::floor(r) / 255.0f, glm::fract(r), 0};
        }
        const auto b = glm::fract(g) * 256.0f;
        return {
            std::floor(r) / 255.0f,
            std::floor(g) / 255.0f,
            depth->depth_packing_ == DepthPacking::RGB ? glm::fract(g) : std::floor(b) / 255.0f};
    }
    const auto& basic = material.unlit_;
    auto        color = surface.color_;
    if (basic.light_map_) {
        color *= glm::vec3{SampleMap(scene, hit, basic.light_map_)} * basic.light_map_intensity_;
    }
    if (basic.ao_map_) {
        color *= glm::mix(1.0f, SampleMap(scene, hit, basic.ao_map_).r, basic.ao_map_intensity_);
    }
    const auto& env = basic.environment_;
    if (env.env_map_ && env.env_map_->Atlas()) {
        const auto reflected = glm::reflect(incoming, n);
        const auto direction =
            env.env_map_mode_ == MeshEnvironmentParameters::Mapping::REFRACTION
                ? NormalizeOr(glm::refract(incoming, n, env.refraction_ratio_), reflected)
                : reflected;
        const auto r      = env.env_map_rotation_;
        auto       matrix = glm::rotate(glm::mat4{1}, -r.z_, glm::vec3{0, 0, 1});
        matrix            = glm::rotate(matrix, -r.y_, glm::vec3{0, 1, 0});
        matrix            = glm::rotate(matrix, -r.x_, glm::vec3{1, 0, 0});
        const auto sample = SampleTraceCube(*env.env_map_->Atlas(), glm::mat3{matrix} * direction);
        const auto strength = env.reflectivity_ * SampleMap(scene, hit, basic.specular_map_).r;
        switch (env.combine_) {
        case MeshEnvironmentParameters::Combine::ADD: return color + sample * strength;
        case MeshEnvironmentParameters::Combine::MIX: return glm::mix(color, sample, strength);
        case MeshEnvironmentParameters::Combine::MULTIPLY:
            return glm::mix(color, color * sample, strength);
        }
    }
    return color;
}

/**
 * @brief Estimate multiple reflection between metallic microfacets using directional albedo.
 * @param table Preintegrated GGX values in roughness and view cosine order.
 * @param surface Base color, metallic weight and authored roughness.
 * @param cosine Dot product of the oriented normal and view direction.
 * @return RGB multiplier for the single-scatter specular lobe.
 */
glm::vec3
MetalScale(const TraceGgxTable& table, const TraceSurface& surface, float cosine) noexcept {
    const auto x   = std::min(15.0f, std::max(0.0f, 16 * surface.roughness_ - 0.5f));
    const auto y   = std::min(15.0f, std::max(0.0f, 16 * cosine - 0.5f));
    const auto a   = static_cast<unsigned>(x);
    const auto b   = std::min(a + 1, 15u);
    const auto row = [&](unsigned index) {
        return glm::mix(table[4 * index + a / 4][a % 4], table[4 * index + b / 4][b % 4], x - a);
    };
    const auto top     = static_cast<unsigned>(y);
    const auto energy  = glm::mix(row(top), row(std::min(top + 1, 15u)), y - top);
    const auto average = row(16);
    // Integrating the Schlick grazing term over the projected hemisphere gives 1/21.
    const auto f0       = glm::min(surface.color_, 1.0f);
    const auto fresnel  = f0 + (1.0f - f0) / 21.0f;
    const auto multiple = fresnel * average / (1.0f - fresnel * (1 - average));
    return 1.0f + surface.metalness_ * multiple * (1 / energy - 1);
}

}  // namespace

/**
 * @brief Test visibility and resolve stochastic alpha for a candidate hit.
 * @param scene Captured material and geometry.
 * @param ray World ray determining side and hit position.
 * @param hit Valid triangle intersection.
 * @return Fraction of the candidate retained across paths.
 */
float TraceCoverage(const TraceScene& scene, const TraceRay& ray, const TraceHit& hit) noexcept {
    const auto& face     = scene.faces_[hit.triangle_];
    const auto& material = scene.draws_[face.draw_].Material();
    const auto  side     = material.Transmissive() ? MaterialSide::DOUBLE : material.Side();
    const auto  front    = glm::dot(glm::vec3{ray.direction_}, face.normal_) < 0;
    if ((side == MaterialSide::FRONT && !front) || (side == MaterialSide::BACK && front)) {
        return 0;
    }
    const auto point = glm::vec3{ray.origin_} + hit.distance_ * glm::vec3{ray.direction_};
    if (IsClipped(scene.planes_, point, false) ||
        (scene.local_clipping_ &&
         IsClipped(material.clipping_.Planes(), point, material.clipping_.clip_intersection_))) {
        return 0;
    }
    const auto* settings = material.Surface();
    const auto  cutoff   = settings ? settings->alpha_test_ : material.UnlitAlphaThreshold();
    const bool  blend =
        material.Transparent() || material.alpha_hash_ || (!settings && cutoff == -2.0f);
    if (!blend && !(cutoff > 0)) {
        return 1;
    }
    const auto vertex =
        Interpolate(scene, hit, [](const TraceVertex& value) { return value.color_.a; });
    const auto map       = SampleMap(scene, hit, material.map_).a;
    const auto alphaMap  = SampleMap(scene, hit, material.AlphaMap()).g;
    const auto alpha     = material.Opacity() * material.color_.a_ * vertex * map * alphaMap;
    const auto threshold = settings ? cutoff : (cutoff > 0 ? material.unlit_.alpha_cutoff_ : 0.0f);
    return alpha < threshold ? 0.0f : blend ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
}

/**
 * @brief Read linear radiance from a captured material's emissive tint and map.
 * @param scene Captured scene and preserved UV attributes.
 * @param hit Sampled light point or accepted emissive ray hit.
 * @return Emitted RGB, or black for a material without emission settings.
 */
glm::vec3 EvaluateTraceEmission(const TraceScene& scene, const TraceHit& hit) noexcept {
    const auto& material = scene.draws_[scene.faces_[hit.triangle_].draw_].Material();
    if (const auto* settings = material.Surface(); settings && settings->emissive_intensity_ > 0) {
        const auto value = settings->emissive_;
        if (value.r_ > 0 || value.g_ > 0 || value.b_ > 0) {
            return glm::max(glm::vec3{value.r_, value.g_, value.b_}, glm::vec3{0}) *
                   settings->emissive_intensity_ *
                   glm::vec3{SampleMap(scene, hit, settings->emissive_map_)};
        }
    }
    return {};
}

/**
 * @brief Map scene material parameters to the shared scattering input.
 * @param scene Prepared scene data.
 * @param ray Incoming query direction and origin.
 * @param hit Accepted triangle intersection.
 * @return World-space surface with linear material values.
 */
TraceSurface
EvaluateTraceSurface(const TraceScene& scene, const TraceRay& ray, const TraceHit& hit) noexcept {
    const auto&  face     = scene.faces_[hit.triangle_];
    const auto&  draw     = scene.draws_[face.draw_];
    const auto&  material = draw.Material();
    const auto   incoming = glm::vec3{ray.direction_};
    const auto   tint     = draw.MaterialColor();
    TraceSurface surface;
    surface.position_  = glm::vec3{ray.origin_} + hit.distance_ * incoming;
    surface.front_     = glm::dot(incoming, face.normal_) < 0;
    surface.geometric_ = surface.front_ ? face.normal_ : -face.normal_;
    const auto smooth  = NormalizeOr(
        Interpolate(scene, hit, [](const TraceVertex& value) { return value.normal_; }),
        face.normal_);
    const auto* standard   = material.Standard();
    const auto* phong      = material.Phong();
    const auto* diffuse    = material.Diffuse();
    const auto* normalOnly = material.Normal();
    const auto* matcap     = material.Matcap();
    const auto  flat       = (phong && phong->flat_shaded_) || (diffuse && diffuse->flat_shaded_) ||
                      (normalOnly && normalOnly->flat_shaded_) || (matcap && matcap->flat_shaded_);
    surface.normal_ = flat ? surface.geometric_ : (surface.front_ ? smooth : -smooth);
    if (const auto* settings = material.Surface()) {
        if (settings->normal_map_ || settings->bump_map_) {
            surface.normal_ =
                EvaluateNormalMap(scene, hit, *settings, surface.normal_, surface.front_);
        }
        const auto e = settings->emissive_;
        if (e.r_ > 0 || e.g_ > 0 || e.b_ > 0) {
            surface.emission_ = EvaluateTraceEmission(scene, hit);
        }
    }
    if (!(glm::dot(surface.normal_, surface.geometric_) > 0 &&
          glm::dot(surface.normal_, incoming) < 0)) {
        surface.normal_ = surface.geometric_;
    }
    const auto vertex =
        Interpolate(scene, hit, [](const TraceVertex& value) { return value.color_; });
    surface.color_ = glm::max(
        glm::vec3{tint.r_, tint.g_, tint.b_} *
            glm::vec3{vertex * SampleMap(scene, hit, material.map_)},
        glm::vec3{0});
    surface.unlit_          = !material.Lit();
    surface.diffuse_only_   = diffuse != nullptr;
    surface.shadow_catcher_ = material.Shadow() != nullptr;
    if (surface.unlit_ && !surface.shadow_catcher_) {
        surface.emission_ = UnlitTraceColor(scene, hit, incoming, material, surface);
    }
    if (const auto* toon = material.Toon()) {
        surface.toon_          = true;
        surface.toon_gradient_ = toon->gradient_map_.get();
    }
    const auto assignBaked = [&](const auto& settings) {
        if (settings.ao_map_) {
            surface.ambient_occlusion_ = glm::clamp(
                glm::mix(
                    1.0f, SampleMap(scene, hit, settings.ao_map_).r, settings.ao_map_intensity_),
                0.0f,
                1.0f);
        }
    };
    const auto assignLightMap = [&](const auto& settings) {
        assignBaked(settings);
        if (settings.light_map_) {
            surface.baked_ = surface.color_ *
                             glm::vec3{SampleMap(scene, hit, settings.light_map_)} *
                             settings.light_map_intensity_ * surface.ambient_occlusion_;
        }
    };
    if (standard) {
        assignBaked(*standard);
        const auto sheen = standard->sheen_color_;
        if (sheen.r_ > 0 || sheen.g_ > 0 || sheen.b_ > 0) {
            surface.sheen_ = glm::clamp(
                glm::vec3{sheen.r_, sheen.g_, sheen.b_} *
                    glm::vec3{SampleMap(scene, hit, standard->sheen_color_map_)},
                0.0f,
                1.0f);
            surface.sheen_roughness_ = glm::clamp(
                standard->sheen_roughness_ *
                    SampleMap(scene, hit, standard->sheen_roughness_map_).a,
                0.07f,
                1.0f);
        }
        surface.diffuse_roughness_ = glm::clamp(
            standard->diffuse_roughness_ *
                SampleMap(scene, hit, standard->diffuse_roughness_map_).r,
            0.0f,
            1.0f);
        if (standard->anisotropy_ > 0) {
            const auto map      = SampleMap(scene, hit, standard->anisotropy_map_);
            surface.anisotropy_ = glm::clamp(standard->anisotropy_ * map.b, 0.0f, 1.0f);
            const auto axis =
                std::abs(surface.normal_.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
            const auto authored =
                Interpolate(scene, hit, [](const TraceVertex& vertex) { return vertex.tangent_; });
            const auto tangent = NormalizeOr(
                authored - surface.normal_ * glm::dot(authored, surface.normal_),
                glm::normalize(glm::cross(axis, surface.normal_)));
            const auto mappedAngle = standard->anisotropy_map_
                                         ? std::atan2(2.0f * map.g - 1.0f, 2.0f * map.r - 1.0f)
                                         : 0.0f;
            const auto angle       = standard->anisotropy_rotation_ + mappedAngle;
            surface.tangent_ =
                std::cos(angle) * tangent + std::sin(angle) * glm::cross(surface.normal_, tangent);
        }
        if (standard->iridescence_ > 0) {
            surface.film_ = glm::clamp(
                standard->iridescence_ * SampleMap(scene, hit, standard->iridescence_map_).r,
                0.0f,
                1.0f);
            surface.film_ior_       = glm::clamp(standard->iridescence_ior_, 1.0f, 3.0f);
            surface.film_thickness_ = glm::mix(
                standard->iridescence_thickness_min_,
                standard->iridescence_thickness_max_,
                SampleMap(scene, hit, standard->iridescence_thickness_map_).g);
        }
        const auto mr       = SampleMap(scene, hit, standard->metallic_roughness_map_);
        surface.roughness_  = std::clamp(standard->roughness_ * mr.g, 0.015f, 1.0f);
        surface.metalness_  = std::clamp(standard->metalness_ * mr.b, 0.0f, 1.0f);
        if (surface.metalness_ > 0 && scene.ggx_) {
            surface.gloss_scale_ =
                MetalScale(*scene.ggx_, surface, -glm::dot(surface.normal_, incoming));
        }
        surface.ior_        = std::clamp(standard->ior_, 1.0f, 3.0f);
        const auto f0       = (surface.ior_ - 1) / (surface.ior_ + 1);
        const auto specular = standard->specular_color_;
        surface.specular_   = glm::clamp(
            f0 * f0 * standard->specular_intensity_ *
                SampleMap(scene, hit, standard->specular_intensity_map_).a *
                glm::vec3{specular.r_, specular.g_, specular.b_} *
                glm::vec3{SampleMap(scene, hit, standard->specular_color_map_)},
            0.0f,
            1.0f);
        surface.coat_ = std::clamp(
            standard->clearcoat_ * SampleMap(scene, hit, standard->clearcoat_map_).r, 0.0f, 1.0f);
        surface.coat_normal_ = flat ? surface.geometric_ : (surface.front_ ? smooth : -smooth);
        if (surface.coat_ > 0 && standard->clearcoat_normal_map_) {
            auto mapped =
                glm::vec3{SampleMap(scene, hit, standard->clearcoat_normal_map_)} * 2.0f - 1.0f;
            mapped.x *= standard->clearcoat_normal_scale_.x_;
            mapped.y *= standard->clearcoat_normal_scale_.y_;
            surface.coat_normal_ = ToTraceTangentNormal(
                scene,
                hit,
                standard->clearcoat_normal_map_->Coordinates().channel_,
                mapped,
                surface.coat_normal_);
        }
        if (!(glm::dot(surface.coat_normal_, surface.geometric_) > 0 &&
              glm::dot(surface.coat_normal_, incoming) < 0)) {
            surface.coat_normal_ = surface.geometric_;
        }
        surface.coat_roughness_ = std::clamp(
            standard->clearcoat_roughness_ *
                SampleMap(scene, hit, standard->clearcoat_roughness_map_).g,
            0.015f,
            1.0f);
        surface.transmission_ =
            (1 - surface.metalness_) *
            std::clamp(
                standard->transmission_ * SampleMap(scene, hit, standard->transmission_map_).r,
                0.0f,
                1.0f);
        if (surface.transmission_ > 0) {
            surface.thin_walled_ =
                !(standard->thickness_ * SampleMap(scene, hit, standard->thickness_map_).g > 0);
            if (!surface.thin_walled_ && standard->attenuation_distance_ > 0 &&
                std::isfinite(standard->attenuation_distance_)) {
                const auto attenuation = standard->attenuation_color_;
                surface.absorption_ =
                    -glm::log(glm::clamp(
                        glm::vec3{attenuation.r_, attenuation.g_, attenuation.b_}, 1e-6f, 1.0f)) /
                    standard->attenuation_distance_;
            }
        }
    } else if (phong) {
        assignLightMap(*phong);
        surface.roughness_ =
            std::clamp(std::sqrt(2.0f / (2.0f + std::max(0.0f, phong->shininess_))), 0.015f, 1.0f);
        const auto specular = phong->specular_;
        surface.specular_   = glm::vec3{specular.r_, specular.g_, specular.b_} *
                            SampleMap(scene, hit, phong->specular_map_).r;
    } else if (diffuse) {
        assignLightMap(*diffuse);
    }
    return surface;
}

}  // namespace XOS::Nerion::Detail
