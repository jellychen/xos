/**
 * @file trace-surface.cc
 * @brief Evaluate Nerion material maps using the original vertex channels.
 */

#include "trace-surface.h"
#include "trace-anisotropy.h"
#include "trace-closure-scratch.h"
#include "trace-occlusion.h"
#include "../svm/closure-set.h"
#include "../svm/geometry-fields.h"
#include "../svm/ray-portal.h"
#include "../svm/shared-signals.h"
#include "../scene/image-sampler.h"
#include "trace-ggx.h"
#include "sheen-data.h"
#include "../scene/cube-texture.h"
#include "../scene/ibl/rotation.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Borrow the final registers of one leaf while resolving its surface properties.
 * @details The hit owns the registers. An empty binding selects the independent interpreter.
 */
struct LeafSignals {
    /**
     * @brief Register selectors and their completed scalar values, always supplied together.
     */
    const SignalOutputs*            outputs_{};
    const ShaderProgram::Registers* lanes_{};

    /**
     * @brief Resolve one program-backed input without recomputing its graph.
     * @param response Bound terms preserving this leaf's color endpoints.
     * @param slot Program channel whose final RGB selectors are live.
     * @return Linear channel multiplier.
     */
    [[nodiscard]] glm::vec3 Read(const ViewResponse& response, ViewResponse::Slot slot)
        const noexcept {
        const auto  ids   = outputs_->channels_[slot];
        const auto& lanes = *lanes_;
        return response.ApplyProgram(slot, {lanes[ids.x], lanes[ids.y], lanes[ids.z]});
    }
};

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
    return SampleMaterialTexture(
        *texture, Interpolate(scene, hit, [channel](const CapturedVertex& vertex) {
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
        Interpolate(scene, hit, [](const CapturedVertex& vertex) { return vertex.tangent_; });
    auto sign =
        Interpolate(scene, hit, [](const CapturedVertex& vertex) { return vertex.tangent_sign_; });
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
 * @brief Convert the UV height differential to a gradient in the deformed tangent plane.
 * @param scene Immutable mesh attributes, including deformed world positions.
 * @param hit Triangle and barycentric location of the sample.
 * @param settings Strength and signed world distance per derivative unit.
 * @param encoded High and low byte pairs, linearly filtered before reconstruction.
 * @param normal Unperturbed world normal oriented toward the incoming ray.
 * @param front Whether the ray hits the exterior side.
 * @return Normalized perturbation or the original normal on degenerate triangles.
 */
glm::vec3 GradientNormal(
    const TraceScene&        scene,
    const TraceHit&          hit,
    const MeshLitParameters& settings,
    glm::vec4                encoded,
    glm::vec3                normal,
    bool                     front) noexcept {
    // Use the deformed positions and the oriented shading normal at this hit.
    const auto& face  = scene.faces_[hit.triangle_];
    const auto& p     = scene.primitives_[hit.triangle_].positions_;
    const auto  edgeU = glm::vec3{p[1] - p[0]};
    const auto  edgeV = glm::vec3{p[2] - p[0]};

    // A collapsed triangle or a tangent normal cannot define a reciprocal frame.
    const auto  dualU = glm::cross(edgeV, normal);
    const auto  dualV = glm::cross(normal, edgeU);
    const float area  = glm::dot(edgeU, dualU);
    if (std::abs(area) <= 1.e-20f) {
        return normal;
    }

    /*
     * Pull the UV covector back through the triangle's affine UV map.
     * The reciprocal basis preserves world units under nonuniform scale.
     */
    const auto channel = settings.normal_map_->Coordinates().channel_;
    const auto uv = [&](unsigned i) { return scene.vertices_[face.vertices_[i]].uv_[channel]; };
    const auto slope =
        (glm::vec2{encoded} * 65280.f + glm::vec2{encoded.b, encoded.a} * 255.f - 32768.f) *
        settings.normal_scale_.y_;
    const auto gradient =
        dualU * glm::dot(uv(1) - uv(0), slope) + dualV * glm::dot(uv(2) - uv(0), slope);

    // Orient the height displacement first, then blend by the authored strength.
    const auto target = NormalizeOr(normal - gradient * ((front ? 1.f : -1.f) / area), normal);
    return NormalizeOr(glm::mix(normal, target, settings.normal_scale_.x_), normal);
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
        const auto sample = SampleMap(scene, hit, settings.normal_map_);
        if (settings.normal_map_space_ == NormalMapSpace::HEIGHT_GRADIENT) {
            return GradientNormal(scene, hit, settings, sample, normal, front);
        }
        auto mapped = glm::vec3{sample} * 2.0f - 1.0f;
        if (settings.normal_map_space_ == NormalMapSpace::OBJECT) {
            const auto&     draw = scene.draws_[scene.faces_[hit.triangle_].draw_];
            const glm::mat3 model{draw.model_};
            return glm::determinant(model) != 0
                       ? NormalizeOr(
                             glm::inverseTranspose(model) * (front ? mapped : -mapped), normal)
                       : normal;
        }
        if (settings.normal_map_space_ == NormalMapSpace::TANGENT_STRENGTH) {
            /*
             * Interpolate Z toward the texture value up to unit strength.
             * Flipping the completed frame keeps mirrored back faces consistent.
             */
            mapped.z = std::lerp(1.f, mapped.z, std::clamp(settings.normal_scale_.x_, 0.f, 1.f));
            mapped.x *= settings.normal_scale_.x_;
            mapped.y *= settings.normal_scale_.y_;
            const auto axis   = front ? normal : -normal;
            const auto result = ToTraceTangentNormal(
                scene, hit, settings.normal_map_->Coordinates().channel_, mapped, axis);
            return front ? result : -result;
        }
        mapped.x *= settings.normal_scale_.x_;
        mapped.y *= settings.normal_scale_.y_;
        return ToTraceTangentNormal(
            scene, hit, settings.normal_map_->Coordinates().channel_, mapped, normal);
    }
    const auto& map     = *settings.bump_map_;
    const auto  channel = map.Coordinates().channel_;
    const auto  uv      = Interpolate(
        scene, hit, [channel](const CapturedVertex& value) { return value.uv_[channel]; });
    const auto size = map.GetImage().size_;
    const auto step = glm::vec2{1.0f / std::max(size.width_, 1), 1.0f / std::max(size.height_, 1)};
    const auto base = SampleMaterialTexture(map, uv).r;
    const auto horizontal = SampleMaterialTexture(map, uv + glm::vec2{step.x, 0}).r;
    const auto vertical   = SampleMaterialTexture(map, uv + glm::vec2{0, step.y}).r;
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
            matcap->matcap_
                ? glm::vec3{SampleMaterialTexture(*matcap->matcap_, {disk.x, 1 - disk.y})}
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

        /*
         * Material cubes keep their own orientation even when they share the scene's atlas.
         * Invert the complete product to map world reflections into cube coordinates.
         */
        const auto lookup   = glm::conjugate(EnvironmentToWorld(env.env_map_rotation_));
        const auto sample   = SampleCubeAtlas(*env.env_map_->Atlas(), lookup * direction);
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

}  // namespace

/**
 * @brief Test visibility and resolve stochastic alpha for a candidate hit.
 * @param scene Captured material and geometry.
 * @param ray World ray determining side and hit position.
 * @param hit Valid triangle intersection.
 * @param eligible Optional output set for visible geometry before alpha testing.
 * @return Fraction of the candidate retained across paths.
 */
float TraceCoverage(
    const TraceScene& scene,
    const TraceRay&   ray,
    const TraceHit&   hit,
    bool*             eligible) noexcept {
    if (eligible) {
        *eligible = false;
    }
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
    /*
     * A clipped or culled triangle is absent from the path. Count only
     * actual alpha crossings toward transparent depth.
     */
    if (eligible) {
        *eligible = true;
    }
    if (!blend && !(cutoff > 0)) {
        return 1;
    }
    const auto vertex =
        scene.draws_[face.draw_].color_binding_
            ? 1.f
            : Interpolate(scene, hit, [](const CapturedVertex& value) { return value.color_.a; });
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
 * @param material Individual surface at this location.
 * @return Emitted RGB, or black for a material without emission settings.
 */
static glm::vec3
EmissionMap(const TraceScene& scene, const TraceHit& hit, const MeshMaterial& material) noexcept {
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
 * @brief Express a hit in the active lens frame, independent of the incoming ray.
 * @param scene Captured orthonormal camera axes and world origin of the lens.
 * @param point World-space shading position.
 * @return Right, up and signed forward components in scene units.
 */
static glm::vec3 CameraPosition(const TraceScene& scene, glm::vec3 point) noexcept {
    const auto displacement = point - scene.eye_;
    return {
        glm::dot(displacement, scene.right_),
        glm::dot(displacement, scene.up_),
        glm::dot(displacement, scene.forward_)};
}

/**
 * @brief Measure the full world and pixel widths needed to reach the nearest triangle edge.
 * @param scene World-space triangle stream.
 * @param hit Accepted primitive and corner weights.
 * @param point Frame before any bump normal perturbation.
 * @param footprint Accumulated ray differential in world units.
 * @return World and pixel thresholds. Degenerate edges contribute no coverage.
 */
static glm::vec2 WireWidths(
    const TraceScene&   scene,
    const TraceHit&     hit,
    const ShadingPoint& point,
    float               footprint) noexcept {
    /*
     * Each barycentric weight scales the corresponding triangle altitude.
     * Compute the minimum squared distance before taking one square root.
     */
    const auto& positions = scene.primitives_[hit.triangle_].positions_;
    const auto  ab        = glm::vec3{positions[1] - positions[0]};
    const auto  ac        = glm::vec3{positions[2] - positions[0]};
    const auto  bc        = ac - ab;
    const auto  area      = glm::cross(ab, ac);
    const auto  weight    = point.parametric_;
    const auto  squared   = [](float coordinate, glm::vec3 edge) {
        const float length2 = glm::dot(edge, edge);
        return length2 > 0 ? coordinate * coordinate / length2 : std::numeric_limits<float>::max();
    };
    const float width =
        2.f * std::sqrt(
                  glm::dot(area, area) *
                  std::min({squared(weight.x, bc), squared(weight.y, ac), squared(hit.v_, ab)}));

    /*
     * Expand the compact differential in the geometric tangent plane.
     * Average the lengths remaining after projection onto the view plane.
     */
    const auto n         = point.geometric_;
    const auto axis      = n.x == n.y && n.y == n.z ? glm::vec3{-1, 1, 1} : glm::vec3{1};
    const auto x         = glm::normalize(glm::cross(axis, n));
    const auto y         = glm::cross(n, x);
    const auto projected = [&](glm::vec3 v) {
        const float cosine = glm::dot(v, point.incoming_);
        return std::sqrt(std::max(0.f, 1.f - cosine * cosine));
    };
    const float pixel = 0.5f * footprint * (projected(x) + projected(y));
    return {width, pixel > 0 ? width / pixel : std::numeric_limits<float>::max()};
}

/**
 * @brief Interpolate live mesh fields at an accepted hit or an explicit light sample.
 * @param endpoint Borrowed hit and visibility context for this point.
 * @param point Base hit frame before branch normal mapping.
 * @param footprint Compact ray differential at the hit.
 * @return Shading frame with mesh values in SVM socket order.
 */
static ShadingPoint
MeshPoint(const TraceOcclusion& endpoint, ShadingPoint point, float footprint) noexcept {
    /*
     * Receiver weights, leaf inputs and sampled emitters use the same
     * geometry frame. No query is issued unless a program requests it.
     */
    const auto& scene        = endpoint.scene_;
    const auto& hit          = endpoint.hit_;
    point.occlusion_context_ = &endpoint;
    point.occlusion_         = &TraceOcclusion::Evaluate;
    point.raycast_           = &TraceOcclusion::Raycast;
    point.bevel_             = &TraceOcclusion::Bevel;
    const float first        = 1.f - hit.u_ - hit.v_;
    point.path_sampling_     = true;
    point.parametric_        = {first, hit.u_};
    if (scene.geometry_fields_ & kWireframeField) {
        point.wire_width_ = WireWidths(scene, hit, point, footprint);
    }
    if (scene.geometry_fields_ & kUvTangentFields) {
        point.uv_tangent_ = Interpolate(scene, hit, [](const CapturedVertex& v) {
            return glm::vec4{v.tangent_, v.tangent_sign_};
        });
    }
    if (scene.geometry_fields_ & kPrimaryUvFields) {
        point.uv_ = Interpolate(scene, hit, [](const CapturedVertex& v) { return v.uv_[0]; });
    }
    if (scene.geometry_fields_ & kVertexColorFields) {
        const auto& face     = scene.faces_[hit.triangle_];
        point.color_binding_ = scene.draws_[face.draw_].color_binding_;
        if (point.color_binding_ >= 2) {
            point.vertex_color_ =
                Interpolate(scene, hit, [](const CapturedVertex& v) { return v.color_; });
        }
    }
    if (!(scene.geometry_fields_ &
          (kRestPositionField | kTangentFields | kIslandField | kPointinessField))) {
        return point;
    }
    const auto& ids  = scene.faces_[hit.triangle_].vertices_;
    const auto  last = std::max({ids[0], ids[1], ids[2]});
    if (last < scene.rest_positions_.size()) {
        const auto& rest     = scene.rest_positions_;
        point.rest_position_ = rest[ids[0]] * first + rest[ids[1]] * hit.u_ + rest[ids[2]] * hit.v_;
    }
    if ((scene.geometry_fields_ & kTangentFields) && last < scene.generated_tangents_.size()) {
        const auto& axes  = scene.generated_tangents_;
        const auto  local = axes[ids[0]] * first + axes[ids[1]] * hit.u_ + axes[ids[2]] * hit.v_;
        const auto  perpendicular = NormalizeOr(glm::cross(local, point.normal_), glm::vec3{});
        point.tangent_            = glm::cross(point.normal_, perpendicular);
    }
    if (last < scene.mesh_topology_.size()) {
        /*
         * The island seed must be bitwise constant over a primitive.
         * Interpolating this component would corrupt subsequent hashes.
         */
        const auto& data = scene.mesh_topology_;
        point.topology_  = {
            first * data[ids[0]].x + hit.u_ * data[ids[1]].x + hit.v_ * data[ids[2]].x,
            data[ids[0]].y};
    }
    return point;
}

/**
 * @brief Evaluate textured radiance in the direction of a sampled receiver.
 * @param endpoint Position and geometry selected by mesh-light sampling.
 * @param view Unit direction from the emitter to the receiver.
 * @param path Emitter endpoint path state shared with the closure weight.
 * @param material Individual leaf whose normal and radiance are evaluated.
 * @param camera Sampled light position in camera coordinates.
 * @param masks Samples from this light endpoint, empty for a standalone material.
 * @param views Borrowed texture table for emitter programs with computed coordinates.
 * @param signals Optional outputs of the sampled emitter's own shared path program.
 * @return Scene-linear radiance before visibility and coverage.
 */
static glm::vec3 LeafEmission(
    const TraceOcclusion&      endpoint,
    glm::vec3                  view,
    const LightPathState&      path,
    const MeshMaterial&        material,
    glm::vec3                  camera,
    std::span<const glm::vec4> masks   = {},
    ShaderProgram::ImageViews  views   = {},
    LeafSignals                signals = {}) noexcept {
    const auto& scene    = endpoint.scene_;
    const auto& hit      = endpoint.hit_;
    const auto  radiance = EmissionMap(scene, hit, material);
    const auto& face     = scene.faces_[hit.triangle_];
    const auto* standard = material.Standard();
    if (!standard || !standard->view_response_ ||
        !standard->view_response_->Active(ViewResponse::EMISSION)) {
        return radiance;
    }
    if (signals.outputs_ && standard->view_response_->programs_[ViewResponse::EMISSION]) {
        return radiance * signals.Read(*standard->view_response_, ViewResponse::EMISSION);
    }
    /*
     * Match the oriented frame used when a BSDF-sampled ray lands on this light.
     */
    const bool front     = glm::dot(view, face.normal_) > 0;
    const auto geometric = front ? face.normal_ : -face.normal_;
    const auto smooth    = NormalizeOr(
        Interpolate(scene, hit, [](const CapturedVertex& vertex) { return vertex.normal_; }),
        face.normal_);
    auto normal = front ? smooth : -smooth;
    if (glm::dot(normal, view) <= 0 || glm::dot(normal, geometric) <= 0) {
        normal = geometric;
    }
    const auto point =
        MeshPoint(endpoint, {endpoint.position_, normal, geometric, view}, path.footprint_);
    if (standard->normal_map_ || standard->bump_map_) {
        normal = EvaluateNormalMap(scene, hit, *standard, normal, front);
    }
    if (glm::dot(normal, view) <= 0 || glm::dot(normal, geometric) <= 0) {
        normal = geometric;
    }
    return radiance * standard->view_response_->Evaluate(
                          ViewResponse::EMISSION,
                          normal,
                          view,
                          front,
                          hit.distance_,
                          path,
                          camera,
                          point,
                          masks,
                          views);
}

/**
 * @brief Estimate masking variance for a perturbed diffuse normal at this vertex.
 * @param surface Scattering frame with the original smooth and final lobe normals.
 */
static void PrepareBumpVisibility(TraceSurface& surface) noexcept {
    const float cosine = glm::dot(surface.smooth_normal_, surface.normal_);
    if (cosine < 1.f) {
        surface.bump_alpha_squared_ =
            std::clamp((1.f / std::max(cosine * cosine, 1.e-20f) - 1.f) * 0.125f, 0.f, 1.f);
    }
}

/**
 * @brief Map scene material parameters to the shared scattering input.
 * @param endpoint Accepted intersection and visibility context.
 * @param ray Incoming query direction and origin.
 * @param path Incident ray flags and all counters. The camera flag determines whether to account
 * for clipping at the camera near plane.
 * @param material Resolved standalone material with its own texture bindings.
 * @param sharedCamera Camera coordinates for a layered hit, or null to compute them on demand.
 * @param masks Filtered RGBA views for this surface, empty for a standalone material.
 * @param views Borrowed texture table for the leaf's explicit UV lookups.
 * @param signals Shared program results for this leaf, empty on the independent path.
 * @return World-space surface with linear material values.
 */
static TraceSurface ReadLeaf(
    const TraceOcclusion&      endpoint,
    const TraceRay&            ray,
    const LightPathState&      path,
    const MeshMaterial&        material,
    const glm::vec3*           sharedCamera = nullptr,
    std::span<const glm::vec4> masks        = {},
    ShaderProgram::ImageViews  views        = {},
    LeafSignals                signals      = {}) noexcept {
    const auto&  scene    = endpoint.scene_;
    const auto&  hit      = endpoint.hit_;
    const auto&  face     = scene.faces_[hit.triangle_];
    const auto&  draw     = scene.draws_[face.draw_];
    const auto   incoming = glm::vec3{ray.direction_};
    const auto   tint     = draw.ApplyInstanceTint(material.color_);
    TraceSurface surface;
    surface.position_  = endpoint.position_;
    surface.front_     = glm::dot(incoming, face.normal_) < 0;
    surface.geometric_ = surface.front_ ? face.normal_ : -face.normal_;
    const auto smooth  = NormalizeOr(
        Interpolate(scene, hit, [](const CapturedVertex& value) { return value.normal_; }),
        face.normal_);
    const auto* standard = material.Standard();
    if (standard && standard->microfacet_ == MicrofacetModel::HOLDOUT) {
        surface.unlit_   = true;
        surface.holdout_ = 1;
        surface.color_   = {};
        surface.normal_  = surface.geometric_;
        return surface;
    }
    const auto* response   = standard ? standard->view_response_.get() : nullptr;
    const auto* phong      = material.Phong();
    const auto* diffuse    = material.Diffuse();
    const auto* normalOnly = material.Normal();
    const auto* matcap     = material.Matcap();
    const auto  flat       = (phong && phong->flat_shaded_) || (diffuse && diffuse->flat_shaded_) ||
                      (normalOnly && normalOnly->flat_shaded_) || (matcap && matcap->flat_shaded_);
    surface.normal_ = flat ? surface.geometric_ : (surface.front_ ? smooth : -smooth);
    if (const auto* settings = material.Surface()) {
        if (settings->normal_map_ || settings->bump_map_) {
            surface.smooth_normal_ = surface.normal_;
            surface.normal_ =
                EvaluateNormalMap(scene, hit, *settings, surface.normal_, surface.front_);
        }
        const auto e = settings->emissive_;
        if (e.r_ > 0 || e.g_ > 0 || e.b_ > 0) {
            surface.emission_ = EmissionMap(scene, hit, material);
        }
    }
    if (!(glm::dot(surface.normal_, surface.geometric_) > 0 &&
          glm::dot(surface.normal_, incoming) < 0)) {
        surface.normal_ = surface.geometric_;
    }

    /*
     * Convert the normal deviation to a GGX variance once per vertex of the path,
     * outside both direct light evaluation and continuation sampling.
     */
    if (standard && standard->normal_map_ &&
        (standard->normal_map_space_ == NormalMapSpace::TANGENT_STRENGTH ||
         standard->normal_map_space_ == NormalMapSpace::HEIGHT_GRADIENT)) {
        PrepareBumpVisibility(surface);
    }
    const auto vertex =
        draw.color_binding_
            ? glm::vec4{1.f}
            : Interpolate(scene, hit, [](const CapturedVertex& value) { return value.color_; });
    surface.color_ = glm::vec3{tint.r_, tint.g_, tint.b_} *
                     glm::vec3{vertex * SampleMap(scene, hit, material.map_)};
    /*
     * Evaluate ray-dependent terms at the current path vertex, including secondary rays.
     * The incoming ray points into the hit so its negation points toward the viewer.
     */
    float        segment = hit.distance_;
    glm::vec3    camera{};
    ShadingPoint point;
    const auto   gain = [&](ViewResponse::Slot slot) {
        if (signals.outputs_ && response->programs_[slot]) {
            return signals.Read(*response, slot);
        }
        return response->Evaluate(
            slot,
            surface.normal_,
            -incoming,
            surface.front_,
            segment,
            path,
            camera,
            point,
            masks,
            views);
    };
    if (response) {
        if (!signals.outputs_ || response->normal_program_) {
            /*
             * Geometry describes the original hit even for a leaf whose
             * reflectance or incidence input uses a perturbed normal.
             */
            const glm::vec3 oriented = surface.front_ ? smooth : -smooth;
            const bool      valid    = !flat && glm::dot(oriented, surface.geometric_) > 0 &&
                               glm::dot(oriented, incoming) < 0;
            point = MeshPoint(
                endpoint,
                {surface.position_,
                 valid ? oriented : surface.geometric_,
                 surface.geometric_,
                 -incoming},
                path.footprint_);
        }
        camera = sharedCamera ? *sharedCamera : CameraPosition(scene, surface.position_);
        /*
         * The query starts at the lens. Shading starts on the near plane.
         * Alpha rejection can advance the query minimum without moving that plane.
         */
        if ((path.flags_ & LightPathState::kCamera) && !path.portal_) {
            segment = std::max(
                0.f,
                segment - (scene.orthographic_ ? scene.near_
                                               : scene.near_ / glm::dot(scene.forward_, incoming)));
        }
        surface.color_ *= gain(ViewResponse::BASE);
        surface.emission_ *= gain(ViewResponse::EMISSION);
    }
    /*
     * Clamp the final product only. A signed texture and a signed
     * path multiplier can produce positive HDR reflectance together.
     */
    surface.color_ = glm::max(surface.color_, glm::vec3{0});
    if (standard && standard->ray_portal_) {
        /*
         * Portal vectors occupy the two signed program outputs normally
         * used for scalar BSDF parameters. Skip BRDF and extinction clamps.
         */
        const auto& portal  = *standard->ray_portal_;
        surface.microfacet_ = MicrofacetModel::RAY_PORTAL;
        surface.specular_   = portal.position_.value_or(surface.position_);
        surface.absorption_ = portal.direction_;
        if (response) {
            if (portal.position_) {
                surface.specular_ *= gain(ViewResponse::ROUGHNESS);
            }
            surface.absorption_ *= gain(ViewResponse::METALNESS);
        }
        return surface;
    }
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
        /*
         * Finish every color and parameter program against the original
         * incidence. Only the scattering frame may use the linked Normal,
         * including the tangent projection and directional energy tables.
         */
        auto  mr          = SampleMap(scene, hit, standard->metallic_roughness_map_);
        float diffuseGain = 1.f;
        if (response) {
            const auto widths = gain(ViewResponse::ROUGHNESS);
            mr.g *= widths.x;
            if (response->paired_roughness_) {
                diffuseGain = widths.y;
            }
            mr.b *= gain(ViewResponse::METALNESS).x;
            if (const auto& program = response->normal_program_) {
                const auto normal = program->Evaluate(
                    segment,
                    std::abs(glm::dot(surface.normal_, -incoming)),
                    surface.front_,
                    path,
                    masks,
                    camera,
                    point,
                    views);

                /*
                 * Signed world-space vectors bypass color clamps. Preserve
                 * the original normal for degenerate or back-facing results.
                 */
                if (glm::dot(normal, surface.geometric_) > 0.f &&
                    glm::dot(normal, incoming) < 0.f) {
                    surface.smooth_normal_ = surface.normal_;
                    surface.normal_        = NormalizeOr(normal, surface.normal_);
                    PrepareBumpVisibility(surface);
                }
            }
        }
        if (const float stretch = TraceAnisotropy(*standard); stretch != 0.f) {
            const auto& ids = face.vertices_;
            glm::vec3   direction{};
            float       angle   = standard->anisotropy_rotation_;
            surface.anisotropy_ = stretch;
            if (stretch > 0.f) {
                const auto& axes = scene.generated_tangents_;
                if (ids[0] < axes.size() && ids[1] < axes.size() && ids[2] < axes.size()) {
                    direction = axes[ids[0]] * (1.f - hit.u_ - hit.v_) + axes[ids[1]] * hit.u_ +
                                axes[ids[2]] * hit.v_;
                }
            } else {
                direction =
                    Interpolate(scene, hit, [](const CapturedVertex& v) { return v.tangent_; });
                if (standard->anisotropy_map_) {
                    const auto map = SampleMap(scene, hit, standard->anisotropy_map_);
                    surface.anisotropy_ *= std::clamp(map.b, 0.f, 1.f);
                    const auto xy = 2.f * glm::vec2{map} - 1.f;
                    if (glm::dot(xy, xy) > 0) {
                        angle += std::atan2(xy.y, xy.x);
                    }
                }
            }
            const auto n       = surface.normal_;
            const auto axis    = std::abs(n.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
            const auto tangent = NormalizeOr(
                direction - n * glm::dot(n, direction), glm::normalize(glm::cross(axis, n)));
            surface.tangent_ = std::cos(angle) * tangent + std::sin(angle) * glm::cross(n, tangent);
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
        /*
         * The standalone Diffuse closure owns the green roughness socket.
         * Principled's diffuse and microfacet widths remain independent.
         * Apply limits only after combining the texture and live factors.
         */
        const float width = standard->microfacet_ == MicrofacetModel::DIFFUSE ? mr.g : diffuseGain;
        surface.diffuse_roughness_ = glm::clamp(
            standard->diffuse_roughness_ * width *
                SampleMap(scene, hit, standard->diffuse_roughness_map_).r,
            0.f,
            1.f);
        if (IsSheen(standard->microfacet_)) {
            /*
             * The authored roughness, map and program form a single socket.
             * Clamp once, after all three contributions have been evaluated.
             */
            surface.microfacet_ = standard->microfacet_;
            const auto spread   = std::min(standard->roughness_ * mr.g, 1.f);
            if (surface.microfacet_ == MicrofacetModel::ASHIKHMIN) {
                const float sigma   = std::max(spread, 0.01f);
                surface.specular_.x = 1.f / (sigma * sigma);
                return surface;
            }

            /*
             * Bilinear filtering in view cosine and fiber roughness yields
             * the inverse cosine transform and its total directional energy.
             * Clamp the lower cell at 30 so both upper taps remain valid.
             */
            const float x      = 31.f * std::clamp(glm::dot(surface.normal_, -incoming), 0.f, 1.f);
            const float y      = 31.f * std::max(spread, 0.001f);
            const auto  column = std::min(static_cast<unsigned>(x), 30u);
            const auto  row    = std::min(static_cast<unsigned>(y), 30u);
            const auto* tap    = kSheenData.data() + row * 32 + column;
            const auto  fit    = glm::mix(
                glm::mix(tap[0], tap[1], x - column),
                glm::mix(tap[32], tap[33], x - column),
                y - row);
            const bool active = fit.x >= 1.e-5f && fit.z >= 1.e-5f;
            surface.specular_ = active ? glm::vec3{fit} : glm::vec3{};
            surface.color_ *= surface.specular_.z;
            return surface;
        }
        if (IsToon(standard->microfacet_)) {
            /*
             * A cone has no Fresnel term. Prepare the core angle, fade width
             * and cap height in its place once for all lights and bounces.
             * The half-angle identity keeps very narrow cones finite.
             */
            constexpr float kRightAngle = std::numbers::pi_v<float> * 0.5f;
            const float angle = kRightAngle * std::clamp(standard->roughness_ * mr.g, 1.e-5f, 1.f);
            const float fade  = kRightAngle * std::clamp(standard->metalness_ * mr.b, 0.f, 1.f);
            const float sine  = std::sin(0.5f * std::min(angle + fade, kRightAngle));
            surface.microfacet_ = standard->microfacet_;
            surface.specular_   = {angle, fade, 2.f * sine * sine};
            return surface;
        }
        surface.roughness_ = std::clamp(
            standard->roughness_ * mr.g,
            IsOpticalBoundary(standard->microfacet_) ? 0.f : 0.015f,
            1.0f);
        surface.metalness_ = std::clamp(standard->metalness_ * mr.b, 0.0f, 1.0f);

        /*
         * Preserve the original Fresnel tint even when the dielectric intensity is zero.
         */
        surface.conductor_    = standard->conductor_.get();
        surface.microfacet_   = standard->microfacet_;
        surface.diffuse_only_ = surface.microfacet_ == MicrofacetModel::DIFFUSE ||
                                surface.microfacet_ == MicrofacetModel::TRANSLUCENT;
        surface.ior_          = IsOpticalBoundary(surface.microfacet_)
                                    ? std::max(1.e-5f, standard->ior_ * mr.b)
                                    : std::clamp(standard->ior_, 1.f, 3.f);
        const float amplitude = (surface.ior_ - 1) / (surface.ior_ + 1);
        const float intensity = standard->specular_intensity_ *
                                SampleMap(scene, hit, standard->specular_intensity_map_).a;
        const auto authoredTint = standard->specular_color_;
        const auto tintColor    = glm::vec3{authoredTint.r_, authoredTint.g_, authoredTint.b_} *
                               glm::vec3{SampleMap(scene, hit, standard->specular_color_map_)};
        surface.specular_ = glm::clamp(amplitude * amplitude * intensity * tintColor, 0.f, 1.f);
        surface.coat_     = std::clamp(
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
        surface.tint_interface_ = standard->tint_interface_;
        surface.transmission_ =
            (1 - surface.metalness_) *
            std::clamp(
                standard->transmission_ * SampleMap(scene, hit, standard->transmission_map_).r,
                0.0f,
                1.0f);
        if (surface.transmission_ > 0) {
            /*
             * Principled reserves metal first, then glass. Reflection is
             * evaluated with the remaining probability. Express metal as
             * a fraction of that remainder to avoid attenuating it twice.
             */
            if (surface.microfacet_ == MicrofacetModel::PRINCIPLED && surface.metalness_ > 0.f) {
                surface.metalness_ /= std::max(surface.metalness_, 1.f - surface.transmission_);
            }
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
            if (!surface.thin_walled_) {
                surface.absorption_ += standard->volume_absorption_;
            }
        }
        /*
         * Both GGX energy tables need the final lobe weights. The glass
         * table also needs the oriented boundary and its unadjusted IOR.
         */
        PrepareTraceGgx(
            surface,
            -glm::dot(surface.normal_, incoming),
            tintColor,
            intensity,
            standard->multiple_scattering_);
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

/**
 * @brief Sample static views once and obtain the unperturbed angle for the weight programs.
 * @param scene Original draw geometry and texture transforms.
 * @param hit Current intersection.
 * @param view Unit direction toward the preceding vertex.
 * @param set Frozen set of scattering leaves.
 * @param scratch Worker-local RGBA storage, overwritten for this vertex.
 * @return Oriented normal and front-facing indicator, independent of leaf normal maps.
 * @throws std::bad_alloc When more UV mask storage is required.
 */
static std::pair<glm::vec3, bool> ClosureFrame(
    const TraceScene&    scene,
    const TraceHit&      hit,
    glm::vec3            view,
    const ClosureSet&    set,
    TraceClosureScratch& scratch) {
    /*
     * The prefix contains every implicit UV read. Leave views referenced
     * only by computed coordinates untouched until the program evaluates
     * their UVs. A set with no explicit prefix length uses all views.
     */
    const auto count = std::min(set.static_mask_count_, set.masks_.size());
    scratch.masks_.clear();
    scratch.masks_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        scratch.masks_.push_back(SampleMap(scene, hit, set.masks_[i]));
    }
    const auto normal = scene.faces_[hit.triangle_].normal_;
    const bool front  = glm::dot(view, normal) > 0;
    const auto smooth = NormalizeOr(
        Interpolate(scene, hit, [](const CapturedVertex& v) { return v.normal_; }), normal);
    const auto facing = front ? smooth : -smooth;
    const auto cosine = glm::dot(view, facing);
    return {
        cosine > 0 && glm::dot(normal, smooth) > 0 ? facing : (front ? normal : -normal), front};
}

/**
 * @brief Evaluate one transport schedule and visit active lobes in authored order.
 * @tparam Visit Callable consuming a leaf, its weight and its borrowed channel results.
 * @param set Published, placement-bound closure list.
 * @param distance Actual segment length corrected for near-plane clipping.
 * @param cosine Incident cosine before any per-leaf perturbation.
 * @param front Whether the hit faces the incoming ray.
 * @param path Current path event, including light connections.
 * @param masks Pre-sampled implicit-coordinate views at this point.
 * @param camera Hit in the camera basis.
 * @param point Geometric frame and interpolated attributes.
 * @param visit Consumer called synchronously for every positive weight.
 * @throws std::bad_alloc When scheduling or growing active lobe storage fails.
 */
template <typename Visit>
static void VisitTraceLeaves(
    const ClosureSet&          set,
    float                      distance,
    float                      cosine,
    bool                       front,
    const LightPathState&      path,
    std::span<const glm::vec4> masks,
    glm::vec3                  camera,
    const ShadingPoint&        point,
    Visit&&                    visit) {
    /*
     * Never retain results across paths. A direct light connection has a
     * different frame, segment length and Light Path history from its receiver.
     */
    ShaderProgram::Registers lanes;
    const auto*              plan = set.PathSignals();
    if (plan) {
        ShaderProgram::Execute(
            plan->code_, lanes, distance, cosine, front, path, masks, camera, point, set.masks_);
    }
    for (std::size_t i = 0; i < set.leaves_.size(); ++i) {
        const auto& leaf   = set.leaves_[i];
        const auto* output = plan ? &plan->outputs_[i] : nullptr;
        float       weight = leaf.weight_;
        if (output) {
            if (output->weight_ >= 0) {
                weight = lanes[output->weight_];
            }
        } else if (leaf.program_) {
            weight = leaf.program_
                         ->Evaluate(distance, cosine, front, path, masks, camera, point, set.masks_)
                         .x;
        }
        if (weight > 0) {
            visit(leaf, weight, LeafSignals{output, &lanes});
        }
    }
}

/**
 * @brief Evaluate every emitting leaf with the light connection's path state.
 * @param scene Captured scene.
 * @param hit Sampled mesh-light endpoint.
 * @param view Direction toward the receiving surface.
 * @param path Receiver path before direct connection.
 * @param scratch Reusable mask storage. The receiver's BSDFs remain untouched.
 * @return Weighted emitted radiance before visibility and coverage.
 * @throws std::bad_alloc When more UV mask storage is required.
 */
glm::vec3 EvaluateTraceEmission(
    const TraceScene&     scene,
    const TraceHit&       hit,
    glm::vec3             view,
    const LightPathState& path,
    TraceClosureScratch&  scratch) {
    const auto& material = scene.draws_[scene.faces_[hit.triangle_].draw_].Material();
    const auto* standard = material.Standard();
    if (!standard || (!standard->closures_ && !standard->view_response_)) {
        return EmissionMap(scene, hit, material);
    }
    /*
     * A light sample has barycentrics but no query ray. Recover its position
     * from the captured triangle so the emitter and its mix weights agree.
     */
    const auto& p        = scene.primitives_[hit.triangle_].positions_;
    const auto  position = glm::vec3{p[0]} * (1.f - hit.u_ - hit.v_) + glm::vec3{p[1]} * hit.u_ +
                          glm::vec3{p[2]} * hit.v_;
    const auto           camera   = CameraPosition(scene, position);
    const auto           endpoint = path.Emitter();
    const TraceOcclusion light{scene, hit, scratch, position};
    if (!standard->closures_) {
        return LeafEmission(light, view, endpoint, material, camera);
    }
    const auto& set            = *standard->closures_;
    const auto [normal, front] = ClosureFrame(scene, hit, view, set, scratch);
    const auto  masks          = std::span<const glm::vec4>{scratch.masks_};
    const float cosine         = glm::dot(normal, view);
    const auto  geometric      = scene.faces_[hit.triangle_].normal_;
    const auto  point =
        MeshPoint(light, {position, normal, front ? geometric : -geometric, view}, path.footprint_);

    /*
     * Resolve both the weight and emitted color with the same path event.
     * Explicit lookups can depend on the endpoint even for a shared view.
     */
    glm::vec3 total{};
    VisitTraceLeaves(
        set,
        hit.distance_,
        cosine,
        front,
        endpoint,
        masks,
        camera,
        point,
        [&](const SurfaceClosure& leaf, float weight, LeafSignals signals) {
            total += weight *
                     LeafEmission(
                         light, view, endpoint, leaf.material_, camera, masks, set.masks_, signals);
        });
    return total;
}

/**
 * @brief Evaluate an arbitrary number of independent graph lobes for one path vertex.
 * @param scene Captured scene.
 * @param ray Incident ray.
 * @param hit Accepted surface intersection.
 * @param path Flags and depths before sampling this vertex.
 * @param scratch Worker-owned lobe and mask storage reused across vertices.
 * @return The ordinary surface or a common geometric frame with aggregate radiance and guides.
 * @throws std::bad_alloc When more worker storage is required.
 */
TraceSurface EvaluateTraceSurface(
    const TraceScene&     scene,
    const TraceRay&       ray,
    const TraceHit&       hit,
    const LightPathState& path,
    TraceClosureScratch&  scratch) {
    scratch.lobes_.clear();
    scratch.portal_only_ = false;
    const auto& material = scene.draws_[scene.faces_[hit.triangle_].draw_].Material();
    const auto* standard = material.Standard();

    /*
     * Bind one endpoint per accepted hit. All programs and leaf closures
     * borrow it until this evaluation returns, even with retained geometry.
     */
    const auto           view = -glm::vec3{ray.direction_};
    const TraceOcclusion receiver{
        scene, hit, scratch, glm::vec3{ray.origin_} - hit.distance_ * view};
    if (!standard || !standard->closures_) {
        return ReadLeaf(receiver, ray, path, material);
    }

    /*
     * Evaluate the graph's weights in the original frame. Each nonzero
     * leaf subsequently applies its own normal map and material program.
     */
    const auto& set            = *standard->closures_;
    const auto [normal, front] = ClosureFrame(scene, hit, view, set, scratch);
    const auto  masks          = std::span<const glm::vec4>{scratch.masks_};
    const float cosine         = glm::dot(normal, view);
    const auto  distance =
        (path.flags_ & LightPathState::kCamera) && !path.portal_
             ? std::max(
                  0.f,
                  hit.distance_ - (scene.orthographic_
                                        ? scene.near_
                                        : scene.near_ / glm::dot(scene.forward_, -view)))
             : hit.distance_;
    TraceSurface summary;
    summary.color_     = {};
    summary.front_     = front;
    summary.position_  = receiver.position_;
    const auto camera  = CameraPosition(scene, summary.position_);
    summary.geometric_ = scene.faces_[hit.triangle_].normal_ * (front ? 1.f : -1.f);
    const auto point =
        MeshPoint(receiver, {summary.position_, normal, summary.geometric_, view}, path.footprint_);
    float total        = 0;
    bool  conventional = false;
    VisitTraceLeaves(
        set,
        distance,
        cosine,
        front,
        path,
        masks,
        camera,
        point,
        [&](const SurfaceClosure& leaf, float weight, LeafSignals signals) {
            const auto value =
                ReadLeaf(receiver, ray, path, leaf.material_, &camera, masks, set.masks_, signals);
            if (value.holdout_ > 0) {
                summary.holdout_ += weight;
                return;
            }
            summary.emission_ += value.emission_ * weight;
            /*
             * A redirected path takes its denoising guides from the first
             * visible surface, without a normal or albedo from the portal.
             */
            if (value.microfacet_ != MicrofacetModel::RAY_PORTAL) {
                conventional = true;
                summary.color_ += value.color_ * weight;
                summary.normal_ += value.normal_ * weight;
            }

            /*
             * The mean spectral weight selects a proposal only. Keep a
             * Principled dielectric eligible even with a black substrate.
             * A black diffuse emitter has no scattering path to sample.
             */
            const auto  rgb        = value.color_;
            const float average    = (rgb.r + rgb.g + rgb.b) / 3.f;
            const auto  importance = value.microfacet_ == MicrofacetModel::PRINCIPLED
                                         ? std::max(average, 0.05f)
                                         : average;
            const float mass       = weight * importance;
            if (mass > 0 && (value.microfacet_ != MicrofacetModel::RAY_PORTAL || mass >= 1.e-5f)) {
                scratch.lobes_.push_back({value, weight, mass});
                total += mass;
            }
        });
    scratch.portal_only_ = !conventional && total > 0.f;
    summary.normal_      = NormalizeOr(summary.normal_, summary.geometric_);
    summary.unlit_       = !(total > 0);
    for (auto& lobe : scratch.lobes_) {
        lobe.probability_ /= total;
    }
    return summary;
}

}  // namespace XOS::Nerion::Detail
