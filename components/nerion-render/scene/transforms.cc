/**
 * @file transforms.cc
 * @brief Builds scene draw transforms and batches large projection workloads.
 */

#include "transforms.h"
#include "../svm/geometry-fields.h"
#include "../svm/closure-set.h"
#include "../svm/forward/visibility-depth.h"
#include "../svm/forward/volume-binding.h"
#include "../svm/object-binding.h"
#include "ibl/rotation.h"
#include "../adapter/draw-material-pool.h"
#include "morph-deltas.h"
#include "../core/parallel-work.h"
#include "../renderable/gaussian-splats.h"
#include "../renderable/gaussian-projection-cache.h"
#include "../renderable/batched-mesh.h"
#include "../renderable/instanced-mesh.h"
#include "../renderable/line.h"
#include "../renderable/line-2.h"
#include "../renderable/points.h"
#include "../renderable/volume.h"
#include "../adapter/volume-draw.h"
#include "../renderable/reflector.h"
#include "../renderable/sprite.h"
#include "../renderable/sprite-transform.h"
#include "draw-order.h"
#include "ibl/environment.h"
#include "light/ambient.h"
#include "light/directional.h"
#include "light/hemisphere.h"
#include "group.h"
#include "instance-culling.h"
#include "instance-placement-cache.h"
#include "instance-range-frustum.h"
#include "joint-palette-cache.h"
#include "lod-history.h"
#include "lod.h"
#include "mesh.h"
#include "object-transform.h"
#include "point-culling.h"
#include "scene-bounds.h"
#include "shadow-culling.h"
#include "wide-line-culling.h"
#include "camera/frustum.h"
#include "camera/reflected.h"
#include "light/point.h"
#include "light/probe.h"
#include "light/rect-area.h"
#include "light/spot.h"
#include "light/sun.h"
#include "sun-shadow.h"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Half-open range of frame-local draw indices.
 */
using DrawInterval = InstancePlacementCache::Range;

/**
 * @brief Keep override inputs in traversal order while the authored draw packets are sorted.
 */
struct CameraMaterial {
    /**
     * @brief Scene override selected for this camera. Null borrows every original material.
     */
    const MeshMaterial* material_{};

    /**
     * @brief Pending camera material snapshots. One entry can serve every placement in a group.
     */
    std::vector<DrawMaterial> overrides_;

    /**
     * @brief Use procedural volume packets only on compatible camera passes.
     */
    int volume_extent_{};

    /**
     * @brief Empty for projected queues, otherwise the world-space consumer.
     */
    std::optional<CaptureShading> capture_;

    /**
     * @brief World-space radius supplied to draw-specific AO programs.
     */
    float occlusion_distance_{};

    /**
     * @brief At least one camera material reads projected opaque depth.
     */
    bool needs_depth_{};

    /**
     * @brief Include placement identity and normals only for live Raycast programs.
     */
    bool needs_raycast_{};

    /**
     * @brief Record depth use before a placement can expand to an instance batch.
     * @param material Selected draw material with all dead graph edges discarded.
     */
    void TrackDepth(const MeshMaterial& material) noexcept {
        const auto* surface = material.Standard();
        if (surface && surface->closures_) {
            needs_depth_ |= surface->closures_->depth_slot_ != std::dynamic_extent;
            needs_raycast_ |= surface->closures_->raycast_slot_ != std::dynamic_extent;
        }
    }

    /**
     * @brief Choose the surface variant independently of geometry expansion.
     * @return True for both projected raster passes and forward triangle captures.
     */
    [[nodiscard]] bool Forward() const noexcept {
        return capture_ != CaptureShading::PATH;
    }

    /**
     * @brief Find the camera replacement for an authored material.
     * @param authored Original material, which may opt out.
     * @return Borrowed replacement, or null to keep the original.
     */
    [[nodiscard]] const MeshMaterial* Select(const MeshBasicMaterial& authored) const noexcept {
        return authored.allow_override_ ? material_ : nullptr;
    }

    /**
     * @brief Freeze a replacement for a draw group while leaving its queue material intact.
     * @param geometry Source topology selecting whether the material uses Alpha Hash.
     * @param opacity Product of node and ancestor opacity.
     * @return One-based snapshot index for each placement that will adopt it.
     */
    [[nodiscard]] unsigned Add(const Geometry& geometry, float opacity) {
        if (overrides_.size() == std::numeric_limits<unsigned>::max()) {
            throw std::length_error("Too many camera material groups");
        }

        /*
         * A scene override uses the same filtered spectral branch as a mesh
         * with that material. World-space trace captures keep the direct branch.
         */
        auto snapshot = material_->CopyRenderState();
        if (Forward()) {
            if (const auto* filtered = snapshot.ForwardGraph()) {
                snapshot.ApplyForwardGraph(*filtered);
            }
        }
        snapshot.opacity_ = material_->Opacity() * opacity;
        TrackDepth(snapshot);
        /*
         * Native lines and the depth, shadow-only and sprite shaders keep their own
         * coverage rules. Normal materials use the same stochastic mask as lit meshes.
         */
        snapshot.alpha_hash_ =
            material_->alpha_hash_ && geometry.Topology() == PrimitiveTopology::TRIANGLES &&
            !material_->Depth() && !material_->Shadow() && !material_->SpriteSettings();
        overrides_.emplace_back(std::move(snapshot));
        return static_cast<unsigned>(overrides_.size());
    }

    /**
     * @brief Freeze a replacement for a one-packet primitive such as a line or sprite.
     * @param draw Packet whose material still describes the authored camera queue.
     * @param opacity Product of node and ancestor opacity.
     */
    void Record(Draw& draw, float opacity) {
        draw.override_material_ = Add(*draw.geometry_, opacity);
    }

    /**
     * @brief Return the material used to decide whether the camera must sample shadows.
     * @param draw Projected draw before replacements are installed.
     * @return Original or override surface settings.
     */
    [[nodiscard]] const MeshMaterial& Surface(const Draw& draw) const noexcept {
        return draw.override_material_ ? *material_ : draw.Material();
    }

    /**
     * @brief Install the replacement and keep the geometry and node settings of the packet.
     * @param draw Projected camera packet, after sorting and preserving its shadow geometry.
     * @param view View transform used by camera-dependent override materials.
     */
    void Apply(Draw& draw, const Matrix& view) const {
        draw.material_ = overrides_[draw.override_material_ - 1];

        /*
         * Override selection is delayed until the authored caster is saved.
         * Bind the final placement without modifying the shared replacement.
         */
        if (draw.object_ && ObjectDemand(draw.Material(), Forward())) {
            auto snapshot = draw.Material().CopyRenderState();
            BindObject(
                snapshot,
                *draw.object_,
                draw.geometry_.get(),
                draw.model_,
                view,
                draw.object_instance_,
                Forward(),
                occlusion_distance_);
            draw.material_       = DrawMaterial{std::move(snapshot)};
            draw.instance_group_ = 0;
        }
        if (draw.geometry_ && draw.geometry_->Topology() == PrimitiveTopology::TRIANGLES &&
            (GeometryFields(draw.Material().Standard()) & kUvTangentFields)) {
            draw.geometry_ = Geometry::TangentSnapshot(draw.geometry_);
        }
        draw.override_material_ = 0;
        draw.line_depth_write_  = material_->DepthWrite();
        // A debug material shades the mirror's plane directly. It needs no secondary camera.
        draw.reflector_ = nullptr;
    }
};

/**
 * @brief Encode fog for a perspective or parallel projection with zero-to-one clip depth.
 * @param scene Scene that owns the optional fog configuration.
 * @param parallel Whether the projection uses orthographic rays.
 * @param projection Projective mapping from view coordinates to the raster target.
 * @param targetSize Physical viewport size.
 * @return Packed color, falloff, and depth reconstruction.
 */
FogUniforms
PackSceneFog(const Scene& scene, bool parallel, const Matrix& projection, PixelSize targetSize) {
    FogUniforms result;
    if (const auto* linear = std::get_if<Fog>(&scene.fog_);
        linear && std::isfinite(linear->near_) && std::isfinite(linear->far_) &&
        linear->far_ > linear->near_) {
        const auto& color = linear->color_;
        result.color_     = {color.r_, color.g_, color.b_, 1};
        result.range_     = {linear->near_, linear->far_, 0, 0};
    } else if (const auto* exponential = std::get_if<FogExp2>(&scene.fog_);
               exponential && std::isfinite(exponential->density_) && exponential->density_ > 0) {
        const auto& color = exponential->color_;
        result.color_     = {color.r_, color.g_, color.b_, 2};
        result.range_.z   = exponential->density_;
    }
    if (parallel && result.color_.w > 0 && targetSize.width_ > 0 && targetSize.height_ > 0) {
        // Inverse z of an affine projection also handles the oblique near plane of a mirror.
        const Matrix    inverse = glm::inverse(projection);
        const glm::vec4 row{-inverse[0][2], -inverse[1][2], -inverse[2][2], -inverse[3][2]};
        result.depth_ = {
            2 * row.x / targetSize.width_,
            -2 * row.y / targetSize.height_,
            row.z,
            row.w - row.x + row.y};
        result.range_.w = static_cast<float>(targetSize.height_);
    }
    return result;
}

/**
 * @brief Pack world-space half-spaces for an already inverted camera or light projection.
 * @param planes Validated inward planes.
 * @param toClip Inverse transpose of the world-to-clip matrix.
 * @param size Physical dimensions of the camera buffer or atlas tile.
 * @param intersection Whether the material rejects only fragments outside every plane.
 * @return Plane equations and coordinate scales for the camera or light shader.
 */
RasterClipping PackRasterClipping(
    std::span<const ClippingPlane> planes,
    const glm::dmat4&              toClip,
    PixelSize                      size,
    bool                           intersection = false) {
    RasterClipping result;
    result.viewport_.z = static_cast<float>(planes.size());
    result.viewport_.w = intersection ? 0.0f : result.viewport_.z;
    result.SetRaster(size);
    for (std::size_t i = 0; i < planes.size(); ++i) {
        const auto& plane  = planes[i];
        const auto& normal = plane.normal_;
        const auto  clip   = toClip * glm::dvec4{normal.x_, normal.y_, normal.z_, plane.constant_};
        // A positive scale preserves the half-space while keeping shader coefficients bounded.
        const auto magnitude =
            std::max({std::abs(clip.x), std::abs(clip.y), std::abs(clip.z), std::abs(clip.w)});
        if (!(magnitude > 0) || !std::isfinite(clip.x) || !std::isfinite(clip.y) ||
            !std::isfinite(clip.z) || !std::isfinite(clip.w)) {
            throw std::invalid_argument("The camera cannot project clipping planes");
        }
        result.planes_[i] = glm::vec4{clip / magnitude};
    }
    return result;
}

/**
 * @brief Reserve an index for one material and projection, leaving index zero empty.
 * @param blocks Frame blocks retained for all raster passes.
 */
unsigned NextMaterialBlock(std::vector<RasterMaterial>& blocks) {
    if (blocks.empty()) {
        blocks.emplace_back();
    }
    return static_cast<unsigned>(blocks.size());
}

/**
 * @brief Project each distinct material plane list once for the camera and for opted-in casters.
 * @param draws Scene packets in their current color order.
 * @param worldToClip Full camera projection used by the packets.
 * @param targetSize Physical size of the camera attachment.
 * @param shadows Optional light projections and sorted caster indices.
 * @param blocks Reusable frame storage for the projected blocks.
 * @param globalOffset Absolute location of the first scene packet in the frame.
 * @param clippingEnabled Whether the scene applies authored material planes.
 */
void PackRasterMaterials(
    std::span<Draw>              draws,
    const Matrix&                worldToClip,
    PixelSize                    targetSize,
    ShadowPlan*                  shadows,
    std::vector<RasterMaterial>& blocks,
    std::size_t                  globalOffset,
    bool                         clippingEnabled) {
    std::optional<glm::dmat4> cameraProjection;
    // Coverage-only draws use the fixed array. Material planes need one reusable entry
    // per distinct configuration, and material copies share immutable plane lists.
    std::array<unsigned, 16>                                           unprojectedBlocks{};
    std::unordered_map<const ClippingPlane*, std::array<unsigned, 16>> cameraBlocks;
    for (auto& draw : draws) {
        const auto& settings = draw.Material().clipping_;
        const auto  planes = clippingEnabled ? settings.Planes() : std::span<const ClippingPlane>{};
        const bool  coverage  = draw.AlphaToCoverage();
        const bool  alphaHash = draw.Material().alpha_hash_;
        if (planes.empty() && !coverage && !alphaHash) {
            continue;
        }
        const bool blending =
            (coverage || alphaHash) && draw.Material().RasterBlendMode() != MaterialBlendMode::NONE;
        const bool     intersection = !planes.empty() && settings.clip_intersection_;
        const unsigned variant      = unsigned(intersection) + 2u * unsigned(coverage) +
                                 4u * unsigned(blending) + 8u * unsigned(alphaHash);
        auto& index =
            planes.empty() ? unprojectedBlocks[variant] : cameraBlocks[planes.data()][variant];
        if (!index) {
            RasterMaterial state;
            if (!planes.empty()) {
                if (!cameraProjection) {
                    cameraProjection = glm::transpose(glm::inverse(glm::dmat4{worldToClip}));
                }
                state.clipping_ =
                    PackRasterClipping(planes, *cameraProjection, targetSize, intersection);
            }
            state.coverage_ = {float(coverage), float(blending), float(alphaHash), 0};
            index           = NextMaterialBlock(blocks);
            blocks.push_back(state);
        }
        draw.raster_material_ = index;
    }
    if (!shadows || !clippingEnabled || !cameraProjection) {
        return;
    }

    std::vector<glm::dmat4>                lightProjections;
    std::unordered_map<unsigned, unsigned> lightBlocks;
    for (std::size_t caster = 0; caster < shadows->casters_.size(); ++caster) {
        const auto& draw     = draws[shadows->casters_[caster] - globalOffset];
        const auto& settings = draw.Material().clipping_;
        if (!settings.clip_shadows_ || settings.Planes().empty()) {
            continue;
        }
        if (lightProjections.empty()) {
            shadows->clipping_.resize(shadows->casters_.size());
            lightProjections.reserve(shadows->faces_);
            for (unsigned face = 0; face < shadows->faces_; ++face) {
                lightProjections.push_back(
                    glm::transpose(glm::inverse(glm::dmat4{shadows->uniforms_.transforms_[face]})));
            }
        }
        auto& first = lightBlocks[draw.raster_material_];
        if (!first) {
            first = NextMaterialBlock(blocks);
            // Store a contiguous run so the draw uses a single indexed lookup per face.
            for (unsigned face = 0; face < shadows->faces_; ++face) {
                const auto tile  = shadows->Tile(face);
                auto       block = PackRasterClipping(
                    settings.Planes(),
                    lightProjections[face],
                    tile.Size(),
                    settings.clip_intersection_);
                block.raster_offset_.x = static_cast<float>(tile.x_);
                block.raster_offset_.y = static_cast<float>(tile.y_);
                blocks.push_back({block});
            }
        }
        shadows->clipping_[caster] = first;
    }
}

/**
 * @brief Initial parent transform when entering a scene tree.
 */
constexpr Matrix identity{1.0f};

/**
 * @brief Build a right-handed world-to-clip transform from camera pose and viewport aspect.
 * @param camera Camera and projection used by the scene.
 * @param aspect Aspect ratio used by the camera or target.
 * @param lighting Lighting inputs used for the current pass.
 * @return The projection matrix before applying the recorded world-to-view transform.
 */
Matrix CameraProjection(const XOS::Nerion::Camera& camera, float aspect, SceneLighting& lighting) {
    // Evaluate the live mount once for view, lighting, culling and all LODs in this pass.
    const auto      pose = camera.Pose();
    const glm::vec3 eye{pose.eye_.x_, pose.eye_.y_, pose.eye_.z_};
    const glm::vec3 direction{pose.forward_.x_, pose.forward_.y_, pose.forward_.z_};
    const float     lengthSquared = glm::dot(direction, direction);
    if (!(lengthSquared > 0) || !std::isfinite(lengthSquared) || !std::isfinite(eye.x) ||
        !std::isfinite(eye.y) || !std::isfinite(eye.z)) {
        throw std::invalid_argument(
            "Camera position and look-at direction must be finite and distinct");
    }

    // A reflected pass has its own mirror-space up vector.
    const auto* reflected = dynamic_cast<const ReflectedCamera*>(&camera);
    const auto  up = reflected ? reflected->Up() : glm::vec3{pose.up_.x_, pose.up_.y_, pose.up_.z_};
    // The frame uses zero-to-one depth. GLES remaps it at the vertex shader boundary.
    const auto [left, right, bottom, top] = camera.Bounds(aspect);
    // Extreme zoom factors can collapse an interval at float precision.
    if (!(right > left && top > bottom) || !std::isfinite(right - left) ||
        !std::isfinite(top - bottom)) {
        throw std::invalid_argument("Invalid zoomed camera bounds");
    }
    const bool orthographic = camera.IsOrthographic();
    const auto nearPlane    = camera.NearPlane();
    const auto farPlane     = camera.FarPlane();
    lighting.eye_direction_ =
        orthographic ? glm::vec4{-direction / std::sqrt(lengthSquared), 1.0f} : glm::vec4{0};
    // Construct the basis from the direction so a distant eye cannot round away its aim vector.
    lighting.world_to_view_    = glm::lookAtRH(glm::vec3{0}, direction, up);
    lighting.world_to_view_[3] = lighting.world_to_view_ * glm::vec4{-eye, 1};
    lighting.camera_           = {eye, 0};
    if (orthographic) {
        return glm::orthoRH_ZO(left, right, bottom, top, nearPlane, farPlane);
    }
    if (std::isfinite(farPlane)) {
        return glm::frustumRH_ZO(left, right, bottom, top, nearPlane, farPlane);
    }
    // Take the perspective matrix's infinite-far limit directly to avoid infinity divided by
    // infinity. Keep off-center bounds for reflected projections and a zero-to-one depth range.
    return Matrix{
        { 2 * nearPlane / (right - left),                               0,          0,  0},
        {                              0,  2 * nearPlane / (top - bottom),          0,  0},
        {(right + left) / (right - left), (top + bottom) / (top - bottom),         -1, -1},
        {                              0,                               0, -nearPlane,  0}
    };
}

/**
 * @brief Append a visible punctual light to the current view's shader block.
 * @param lighting Lighting inputs used for the current pass.
 * @param placement Position and direction of the light in the scene.
 * @param tint Color of the light contribution.
 * @param intensity Strength of the light contribution.
 * @param decay Distance exponent for a local light. Nonfinite input uses inverse square.
 * @return Index of the recorded light.
 */
unsigned AddLight(
    SceneLighting& lighting,
    glm::vec4      placement,
    Color          tint,
    float          intensity,
    float          decay = 2) {
    // The last component of the view's camera vector stores the current light count.
    const auto index = static_cast<unsigned>(lighting.camera_.w);
    if (index + static_cast<unsigned>(lighting.environment_.w) == SceneLighting::capacity_) {
        throw std::length_error("A view supports up to 64 punctual and rectangular lights");
    }
    lighting.lights_[index] = placement;
    lighting.energy_[index] = glm::vec4{tint.r_, tint.g_, tint.b_, 0} * intensity;
    lighting.light_decay_[index / 4][index % 4] = std::isfinite(decay) ? decay : 2.0f;
    ++lighting.camera_.w;
    return index;
}

/**
 * @brief Record a rectangular emitter without increasing the lit view's uniform allocation.
 * @param light Visible rectangular light contributing to the current camera.
 * @param world Node-to-world transform used to place and orient the rectangle.
 * @param lighting View data with punctual lights at the front and rectangles at the back.
 */
void AddRectAreaLight(const RectAreaLight& light, const Matrix& world, SceneLighting& lighting) {
    const glm::vec3 x{world[0]}, y{world[1]}, center{world[3]};
    const float     xx = glm::dot(x, x), yy = glm::dot(y, y);
    // Scale is removed from the authored axes, as width and height are already world extents.
    if (!(light.intensity_ > 0 && light.width_ > 0 && light.height_ > 0 && xx > 0 && yy > 0) ||
        !std::isfinite(light.intensity_) || !std::isfinite(light.width_) ||
        !std::isfinite(light.height_) || !std::isfinite(xx) || !std::isfinite(yy) ||
        !std::isfinite(glm::dot(center, center))) {
        return;
    }
    const auto xAxis = x / std::sqrt(xx);
    const auto yAxis = y / std::sqrt(yy);
    // A singular parent transform can collapse the two axes onto one line.
    const auto emittingNormal = glm::cross(xAxis, yAxis);
    if (!(glm::dot(emittingNormal, emittingNormal) > 0)) {
        return;
    }
    const auto width  = xAxis * (0.5f * light.width_);
    const auto height = yAxis * (0.5f * light.height_);
    const auto count  = static_cast<unsigned>(lighting.environment_.w);
    if (count + static_cast<unsigned>(lighting.camera_.w) == SceneLighting::capacity_) {
        throw std::length_error("A view supports up to 64 punctual and rectangular lights");
    }
    const auto index        = SceneLighting::capacity_ - 1 - count;
    const auto tint         = glm::vec3{light.color_.r_, light.color_.g_, light.color_.b_};
    lighting.lights_[index] = {center, width.x};
    lighting.energy_[index] = {tint * light.intensity_, width.y};
    lighting.cones_[index]  = {height, width.z};
    ++lighting.environment_.w;
}

/**
 * @brief Reserve consecutive depth tiles and record the receiver settings for one light.
 * @return Index of the first transform to populate.
 * @param plan Compiled pass plan to execute.
 * @param light Light source contributing to the current pass.
 * @param shadow Shadow configuration and map for the selected light.
 * @param faces Per-face data used by the light’s shadow map.
 */
unsigned AddShadow(ShadowPlan& plan, unsigned light, const LightShadow& shadow, unsigned faces) {
    if (plan.faces_ + faces > ShadowUniforms::capacity_) {
        throw std::length_error("A view supports up to 24 shadow faces");
    }
    if (!std::isfinite(shadow.bias_) || !std::isfinite(shadow.normal_bias_) ||
        !std::isfinite(shadow.radius_) || shadow.radius_ < 0) {
        throw std::invalid_argument(
            "Shadow bias and filter radius must be finite; radius must be nonnegative");
    }
    if (!std::isfinite(shadow.intensity_) || shadow.intensity_ < 0 || shadow.intensity_ > 1) {
        throw std::invalid_argument("Shadow intensity must be in the range [0, 1]");
    }
    const auto first = plan.faces_;
    const auto slot  = static_cast<float>(first + 1);
    // A negative slot encodes a point light, whose faces follow the fixed XYZ order.
    plan.uniforms_.lights_[light] = {
        faces == 6 ? -slot : slot, shadow.bias_, shadow.normal_bias_, shadow.radius_};
    plan.uniforms_.strengths_[first / 4][first % 4] = shadow.intensity_;
    plan.faces_ += faces;
    return first;
}

/**
 * @brief Clamp shadow depth to a local light's cutoff and validate the clip interval.
 * @param shadow Shadow configuration and map for the selected light.
 * @param distance Distance limit used when choosing the shadow far plane.
 * @return Far clipping distance used for the shadow view.
 */
float ShadowFarPlane(const LightShadow& shadow, float distance = 0) {
    const float farPlane = distance > 0 ? std::min(shadow.far_plane_, distance) : shadow.far_plane_;
    if (!(shadow.near_plane_ > 0) || !(farPlane > shadow.near_plane_) || !std::isfinite(farPlane)) {
        throw std::invalid_argument(
            "Shadow near and far planes must be finite, positive and ordered");
    }
    return farPlane;
}

/**
 * @brief Build a light-space view transform with a stable up axis when aimed vertically.
 * @param origin Origin of the output region or coordinate conversion.
 * @param direction View direction for the shadow camera.
 * @return World-to-view matrix for the shadow camera.
 */
Matrix ShadowView(glm::vec3 origin, glm::vec3 direction) {
    const auto up = std::abs(direction.y) < 0.999f ? glm::vec3{0, 1, 0} : glm::vec3{0, 0, -1};
    return glm::lookAtRH(origin, origin + direction, up);
}

/**
 * @brief Reserve unused light and atlas slots for directional visibility of HDR emitters.
 * @param scene Authoring settings and immutable environment.
 * @param lighting Per-view block with all authored lights already packed.
 * @param plan Existing atlas shared with punctual lights and rectangles.
 * @param visible Draws submitted to the color pass.
 * @param hidden Off-screen shadow casters.
 */
void AddEnvironmentShadows(
    const Scene&          scene,
    SceneLighting&        lighting,
    ShadowPlan&           plan,
    std::span<const Draw> visible,
    std::span<const Draw> hidden) {
    /*
     * Live and local captures may already include occlusion. Do not treat them
     * as distant lighting or read them back to discover individual sources.
     */
    if (!scene.IsHighQualityRenderingEnabled() || !scene.environment_shadows_enabled_ ||
        !scene.environment_ || !(lighting.environment_.x > 0) || scene.GetEnvironmentBox() ||
        scene.environment_->ShadowSources().empty() || plan.tile_size_ <= 0) {
        return;
    }
    const auto sphere = EnvironmentShadowBounds(visible, hidden);
    if (!sphere) {
        return;
    }
    const float radius = sphere->w;
    const float texel  = 2 * radius / plan.tile_size_;
    const auto  center = glm::vec3{*sphere};
    unsigned    index  = static_cast<unsigned>(lighting.camera_.w);
    const auto  end    = SceneLighting::capacity_ - unsigned(lighting.environment_.w);
    /*
     * Keep camera.w unchanged. The atlas already includes these sources, so
     * a second pass through the punctual BRDF would count their energy twice.
     * Light sources move with the panorama. Sampling uses the inverse
     * transform, so applying the lookup rotation here would reverse shadows.
     */
    const auto toWorld = EnvironmentToWorld(scene.EnvironmentRotation());
    for (const auto& source : scene.environment_->ShadowSources()) {
        if (index >= end || plan.faces_ >= ShadowUniforms::capacity_) {
            break;
        }
        const auto        direction = toWorld * source.direction_;
        const LightShadow settings{
            .bias_ = -0.25f / plan.tile_size_, .normal_bias_ = 0.5f * texel, .radius_ = 24};
        const auto face = AddShadow(plan, index, settings, 1);
        /*
         * Equal depth and lateral spans turn normalized depth separation
         * directly into a penumbra measured in fractions of a tile.
         */
        const auto view = ShadowView({}, -direction) *
                          glm::translate(Matrix{1}, -center - direction * (2 * radius));
        plan.uniforms_.transforms_[face] =
            glm::orthoRH_ZO(-radius, radius, -radius, radius, radius, 3 * radius) * view;
        const float spread             = std::tan(source.radius_);
        plan.uniforms_.cascades_[face] = {spread, spread, 0, 0};
        lighting.lights_[index]        = {direction, source.radius_};
        lighting.energy_[index]        = {source.energy_, 0};
        lighting.cones_[index]         = {source.fill_, 0};
        ++lighting.diffuse_gradient_[1].w;
        ++index;
    }
}

/**
 * @brief Append the point light's six cube faces in +X, -X, +Y, -Y, +Z, -Z order.
 * @param plan Compiled pass plan to execute.
 * @param index Index of the selected item or resource.
 * @param light Light source contributing to the current pass.
 * @param origin Origin of the output region or coordinate conversion.
 */
void AddPointShadow(ShadowPlan& plan, unsigned index, const PointLight& light, glm::vec3 origin) {
    constexpr glm::vec3 directions[]{
        { 1,  0,  0},
        {-1,  0,  0},
        { 0,  1,  0},
        { 0, -1,  0},
        { 0,  0,  1},
        { 0,  0, -1}
    };
    const auto first     = AddShadow(plan, index, light.shadow_, std::size(directions));
    const auto cubeFaces = (ShadowPlan::FaceMask{1} << std::size(directions)) - 1;
    plan.point_faces_ |= cubeFaces << first;
    const auto projection = glm::perspectiveRH_ZO(
        glm::radians(90.0f),
        1.0f,
        light.shadow_.near_plane_,
        ShadowFarPlane(light.shadow_, light.distance_));
    for (unsigned face = 0; face < std::size(directions); ++face) {
        plan.uniforms_.transforms_[first + face] =
            projection * ShadowView(origin, directions[face]);
    }
}

/**
 * @brief Bake a probe's diffuse cosine convolution into the View's irradiance polynomial.
 * @param light Visible probe whose coefficients are in world space.
 * @param lighting Accumulated SceneView illumination.
 */
void AddDiffuseProbe(const LightProbe& light, SceneLighting& lighting) {
    const auto& coefficients = light.sh_.coefficients_;
    const auto  term         = [&](std::size_t index, float weight) {
        const auto& color = coefficients[index];
        return glm::vec4{color.x_, color.y_, color.z_, 0} * (weight * light.intensity_);
    };

    // Move the constant part of the zonal quadratic into the uniform irradiance term.
    lighting.ambient_ += term(0, 0.886227f) - term(6, 0.247708f);

    // The normalized first-order bands are proportional to Y, Z, X in authored order.
    constexpr std::array<std::size_t, 3> kGradientTerms{3, 1, 2};
    for (std::size_t i = 0; i < kGradientTerms.size(); ++i) {
        const auto contribution = term(kGradientTerms[i], 1.023328f);
        lighting.diffuse_gradient_[i] += contribution;
        if (contribution != glm::vec4{0}) {
            lighting.ambient_.w = std::max(lighting.ambient_.w, 1.0f);
        }
    }

    // The cosine kernel scales the five basis terms of degree two by different constants.
    constexpr std::array kCurvatureWeights{0.858086f, 0.858086f, 0.743125f, 0.858086f, 0.429043f};
    for (std::size_t i = 0; i < kCurvatureWeights.size(); ++i) {
        const auto contribution = term(i + 4, kCurvatureWeights[i]);
        lighting.diffuse_curvature_[i] += contribution;
        if (contribution != glm::vec4{0}) {
            lighting.ambient_.w = 2.0f;
        }
    }
}

/**
 * @brief Gather one layer-matched light and its optional shadow views.
 * @param node Node being inspected for direct or indirect lighting.
 * @param parent World transform of the node's parent.
 * @param world World transform of this node.
 * @param lighting Light buffer for the current camera.
 * @param shadows Shadow plan when the current scene enables shadows.
 * @param camera View camera used to fit parallel shadow cascades.
 * @param aspect Physical aspect used for the view camera projection.
 * @param highQuality Use a solid-angle transition for the soft spot rim.
 */
void CollectLight(
    const Object3D& node,
    const Matrix&   parent,
    const Matrix&   world,
    SceneLighting&  lighting,
    ShadowPlan*     shadows,
    const Camera&   camera,
    float           aspect,
    bool            highQuality) {
    // A light with no emitted energy can still supply a mask to a shadow-only receiver.
    const bool casts = shadows && node.cast_shadow_;
    if (const auto* light = dynamic_cast<const DirectionalLight*>(&node)) {
        // Position and target are both relative to the light's parent node.
        const glm::vec4 target{light->target_.x_, light->target_.y_, light->target_.z_, 1};
        const glm::vec3 towardLight   = glm::vec3(world[3] - parent * target);
        const float     squaredLength = glm::dot(towardLight, towardLight);
        if ((light->intensity_ > 0 || (casts && light->intensity_ == 0)) && squaredLength > 0 &&
            std::isfinite(squaredLength)) {
            const auto direction = glm::normalize(towardLight);
            const auto index =
                AddLight(lighting, {direction, -1}, light->color_, light->intensity_);
            if (casts) {
                const float extent = light->shadow_extent_;
                if (!(extent > 0) || !std::isfinite(extent)) {
                    throw std::invalid_argument(
                        "Directional shadow extent must be finite and positive");
                }
                const auto  face     = AddShadow(*shadows, index, light->shadow_, 1);
                const float farPlane = ShadowFarPlane(light->shadow_);
                const float angle    = light->shadow_source_angle_;
                if (!std::isfinite(angle) || angle < 0 || angle >= glm::half_pi<float>()) {
                    throw std::invalid_argument(
                        "Directional shadow source angle must be in [0, pi/2)");
                }
                // Convert orthographic depth separation to a projected radius in shadow tiles.
                shadows->uniforms_.penumbra_[face / 4][face % 4] =
                    (farPlane - light->shadow_.near_plane_) * std::tan(angle) / (2.0f * extent);
                shadows->uniforms_.transforms_[face] =
                    glm::orthoRH_ZO(
                        -extent, extent, -extent, extent, light->shadow_.near_plane_, farPlane) *
                    ShadowView(glm::vec3(world[3]), -direction);
            }
        }
    } else if (const auto* light = dynamic_cast<const SunLight*>(&node)) {
        const glm::vec3 towardLight{world[3]};
        const float     lengthSquared = glm::dot(towardLight, towardLight);
        if ((light->intensity_ > 0 || (casts && light->intensity_ == 0)) && lengthSquared > 0 &&
            std::isfinite(lengthSquared)) {
            const auto direction = glm::normalize(towardLight);
            const auto index =
                AddLight(lighting, {direction, -1}, light->color_, light->intensity_);
            if (casts) {
                const float farDepth = std::min(camera.FarPlane(), ShadowFarPlane(light->shadow_));
                // An authored range ending before the camera's near plane has no receivers.
                if (farDepth > camera.NearPlane()) {
                    const auto first = AddShadow(*shadows, index, light->shadow_, 2);
                    FitSunShadow(
                        *shadows,
                        first,
                        camera,
                        aspect,
                        lighting.world_to_view_,
                        direction,
                        light->shadow_,
                        farDepth);
                }
            }
        }
    } else if (const auto* light = dynamic_cast<const PointLight*>(&node)) {
        if (light->intensity_ > 0 || (casts && light->intensity_ == 0)) {
            const glm::vec3 origin{world[3]};
            const auto      index = AddLight(
                lighting,
                {origin, std::max(0.0f, light->distance_)},
                light->color_,
                light->intensity_,
                light->decay_);
            if (casts) {
                AddPointShadow(*shadows, index, *light, origin);
            }
        }
    } else if (const auto* light = dynamic_cast<const SpotLight*>(&node)) {
        const glm::vec4 target{light->target_.x_, light->target_.y_, light->target_.z_, 1};
        const glm::vec3 aim           = glm::vec3(parent * target - world[3]);
        const float     squaredLength = glm::dot(aim, aim);
        if ((light->intensity_ > 0 || (casts && light->intensity_ == 0)) && squaredLength > 0 &&
            std::isfinite(squaredLength) && light->angle_ > 0) {
            const auto      direction = glm::normalize(aim);
            const auto      angle     = std::min(light->angle_, glm::radians(89.99f));
            const glm::vec3 origin{world[3]};
            const auto      index = AddLight(
                lighting,
                {origin, std::max(0.0f, light->distance_)},
                light->color_,
                light->intensity_,
                light->decay_);
            /*
             * A spherical cap subtends 2 pi (1 - cos theta). Interpolate in
             * solid angle for a uniform fraction of feathered light in high
             * quality. Normal mode retains the authored angular transition.
             */
            const float outer      = std::cos(angle);
            const float blend      = std::clamp(light->penumbra_, 0.0f, 1.0f);
            lighting.cones_[index] = {direction, outer};
            lighting.energy_[index].w =
                highQuality ? std::lerp(outer, 1.0f, blend) : std::cos(angle * (1.0f - blend));
            if (casts) {
                const auto face = AddShadow(*shadows, index, light->shadow_, 1);
                shadows->uniforms_.transforms_[face] =
                    glm::perspectiveRH_ZO(
                        2.0f * angle,
                        1.0f,
                        light->shadow_.near_plane_,
                        ShadowFarPlane(light->shadow_, light->distance_)) *
                    ShadowView(origin, direction);
            }
        }
    } else if (const auto* light = dynamic_cast<const RectAreaLight*>(&node)) {
        /*
         * Degenerate or disabled emitters do not occupy a lighting slot.
         * Only reserve a depth tile after the rectangle was actually packed.
         */
        const auto previous = lighting.environment_.w;
        AddRectAreaLight(*light, world, lighting);
        if (casts && lighting.environment_.w != previous) {
            /*
             * Rectangles occupy the end of the shared light table. Align the
             * shadow camera with the emitting side even under mirrored parents.
             */
            const auto      index = SceneLighting::capacity_ - unsigned(lighting.environment_.w);
            const auto      face  = AddShadow(*shadows, index, light->shadow_, 1);
            const auto      nearZ = light->shadow_.near_plane_;
            const auto      farZ  = ShadowFarPlane(light->shadow_);
            const glm::vec3 x{world[0]}, y{world[1]}, center{world[3]};
            const auto axis = -glm::normalize(glm::cross(glm::normalize(x), glm::normalize(y)));
            const auto lens = glm::perspectiveRH_ZO(glm::radians(120.0f), 1.0f, nearZ, farZ);
            shadows->uniforms_.transforms_[face] =
                lens * glm::lookAtRH(center, center + axis, glm::normalize(y));
            /*
             * Perspective depth differences are proportional to the difference
             * of reciprocal distances. Convert the blocker gap directly to a
             * projected half extents along the two axes of the emitter.
             */
            const float scale = 0.25f * lens[0][0] * ((farZ - nearZ) / farZ) / nearZ;
            shadows->uniforms_.cascades_[face] = {
                light->width_ * scale, light->height_ * scale, 0, 0};
        }
    } else if (const auto* light = dynamic_cast<const AmbientLight*>(&node)) {
        // Ambient lights contribute indirectly and need no punctual light slot.
        const auto tint = light->color_;
        lighting.ambient_ +=
            glm::vec4{tint.r_, tint.g_, tint.b_, 0} * std::max(0.0f, light->intensity_);
    } else if (const auto* light = dynamic_cast<const HemisphereLight*>(&node);
               light && light->intensity_ > 0.0f) {
        const auto      sky    = light->color_;
        const auto      ground = light->ground_color_;
        const glm::vec4 upper{sky.r_, sky.g_, sky.b_, 0};
        const glm::vec4 lower{ground.r_, ground.g_, ground.b_, 0};
        const float     halfIntensity = 0.5f * light->intensity_;
        lighting.ambient_ += (upper + lower) * halfIntensity;

        // Expand mix(ground, sky, 0.5 + 0.5 * dot(normal, direction)). The result
        // is affine in the normal, so all hemispheres share three coefficients.
        const glm::vec3 axis{world[3]};
        const float     lengthSquared = glm::dot(axis, axis);
        if (lengthSquared > 0.0f && std::isfinite(lengthSquared) && upper != lower) {
            const glm::vec3 direction = glm::normalize(axis);
            const glm::vec4 gradient  = (upper - lower) * halfIntensity;
            for (unsigned i = 0; i < lighting.diffuse_gradient_.size(); ++i) {
                lighting.diffuse_gradient_[i] += gradient * direction[i];
            }
            lighting.ambient_.w = std::max(lighting.ambient_.w, 1.0f);
        }
    } else if (const auto* light = dynamic_cast<const LightProbe*>(&node);
               light && light->intensity_ != 0.0f) {
        AddDiffuseProbe(*light, lighting);
    }
}

/**
 * @brief Identify groups that can use geometry-local camera bounds.
 * @param mesh Candidate visible mesh whose local triangle bound may be used.
 * @param material Effective camera material of the selected triangle interval.
 * @param frustum Camera clip planes, or null when lighting requires offscreen geometry.
 * @return True if position bounds may be used to reject the group's placements.
 */
bool CanCullForCamera(
    const Mesh&          mesh,
    const MeshMaterial&  material,
    const CameraFrustum* frustum) noexcept {
    // Local triangle morph bounds do not include joint movement.
    if (!frustum || !mesh.frustum_culled_ || mesh.skin_) {
        return false;
    }
    const auto* surface = material.Surface();
    // Honor displacement from the effective camera material, including scene overrides.
    return !surface || !surface->displacement_map_;
}

/**
 * @brief Intersect a material group with the geometry-wide draw selection.
 * @param selected Draw selection already bounded by the size of the source buffer.
 * @param group Authored group interval before clamping.
 * @return The common interval in original index or vertex coordinates.
 */
DrawRange IntersectGroup(DrawRange selected, DrawRange group) noexcept {
    const auto first = std::max(selected.first_, group.first_);
    // A group can request all remaining indices. Widen before adding its authored count.
    const auto end = std::min(
        std::uint64_t{selected.first_} + selected.count_,
        std::uint64_t{group.first_} + group.count_);
    return {first, end > first ? static_cast<std::uint32_t>(end - first) : 0};
}

/**
 * @brief Visit independent packet offsets for one projection operation.
 * @param count Number of packet offsets available before the end of this range.
 * @param visit Callable accepting an offset from the first packet.
 */
void ForEachProjectedInstance(std::size_t count, const auto& visit) {
    const auto fill = [&](std::size_t begin, std::size_t end) {
        // Each worker owns distinct records. Authored inputs remain read-only.
        for (auto index = begin; index < end; ++index) {
            visit(index);
        }
    };
    constexpr std::size_t kProjectionGrain = 512;
    if (count < 2 * kProjectionGrain) {
        // A small visible run is cheaper to populate on the traversal thread.
        fill(0, count);
    } else {
        ParallelForRanges(std::size_t{0}, count, kProjectionGrain, fill);
    }
}

/**
 * @brief Expand a group into final projected packets and extend its recorded coverage interval.
 * @param prototype Common material, geometry, and raster flags for this group.
 * @param count Number of visible placements to append, always positive.
 * @param draws Frame output that receives the new packets.
 * @param projected Draw indices already carrying final clip matrices.
 * @param groupFirst First possible packet index for this material group.
 * @param project Fills the placement's transform and tint without changing group properties.
 */
void AppendProjectedInstances(
    const Draw&                prototype,
    std::size_t                count,
    std::vector<Draw>&         draws,
    std::vector<DrawInterval>& projected,
    std::size_t                groupFirst,
    const auto&                project) {
    const auto first = draws.size();
    draws.resize(first + count, prototype);
    ForEachProjectedInstance(
        count, [&](std::size_t index) { project(index, draws[first + index]); });
    // Rejected slots leave no gap in output. Join their neighboring projected runs only within
    // this material group, so the caller can still recognize a uniform single-group camera pass.
    if (!projected.empty() && projected.back().first >= groupFirst &&
        projected.back().second == first) {
        projected.back().second = draws.size();
    } else {
        projected.emplace_back(first, draws.size());
    }
}

/**
 * @brief Expand an opaque visible range with no independent pose overrides.
 * @param prototype Common geometry, color, deformation and ordering snapshot.
 * @param placements Active range whose placements use the same inherited pose.
 * @param selected Visible offsets, or an empty span when the whole range is visible.
 * @param world Mesh-local to world transform before applying each placement.
 * @param projection World-to-clip matrix for the current View.
 * @param draws Frame output that receives the new packets.
 * @param projected Draw indices already carrying final clip matrices.
 * @param groupFirst First possible packet index for this material group.
 */
void AppendSharedInstances(
    const Draw&                   prototype,
    std::span<const MeshInstance> placements,
    std::span<const std::size_t>  selected,
    const Matrix&                 world,
    const Matrix&                 projection,
    std::vector<Draw>&            draws,
    std::vector<DrawInterval>&    projected,
    std::size_t                   groupFirst) {
    const auto  count              = selected.empty() ? placements.size() : selected.size();
    const auto& reference          = placements[selected.empty() ? 0 : selected.front()];
    auto        projectedPrototype = prototype;
    projectedPrototype.model_      = world * glm::make_mat4(reference.matrix_.data());
    projectedPrototype.transform_  = projection * projectedPrototype.model_;
    const auto       first         = draws.size();
    std::atomic_bool mixedBasis{false};
    AppendProjectedInstances(
        projectedPrototype,
        count,
        draws,
        projected,
        groupFirst,
        [&](std::size_t index, Draw& item) {
            const auto& instance = placements[selected.empty() ? index : selected[index]];
            // Each packet begins with the first placement's projected basis. A translation
            // only changes its origin in world and clip space, even under a nonuniform parent.
            item.instance_tint_ = instance.color_;
            if (index == 0) {
                return;
            }
            if (std::memcmp(instance.matrix_.data(), reference.matrix_.data(), kMatrixBasisBytes) ==
                0) {
                item.model_[3] =
                    TransformMatrixColumn(world, glm::make_vec4(instance.matrix_.data() + 12));
                item.transform_[3] = TransformMatrixColumn(projection, item.model_[3]);
                // The compact native record can omit the homogeneous model origin only
                // when it is one throughout the certified range.
                if (item.model_[3].w != projectedPrototype.model_[3].w) {
                    mixedBasis.store(true, std::memory_order_relaxed);
                }
            } else {
                // Each worker owns its output record. Report a mismatch only when this range
                // needs the ordinary per-placement winding checks at native submission.
                if (!mixedBasis.load(std::memory_order_relaxed)) {
                    mixedBasis.store(true, std::memory_order_relaxed);
                }
                item.model_     = world * glm::make_mat4(instance.matrix_.data());
                item.transform_ = projection * item.model_;
            }
        });
    if (count > 1 && !prototype.pose_ && !mixedBasis.load(std::memory_order_relaxed)) {
        // Identical source bases under the same parent produce identical model/clip bases.
        // The appended opaque packets share their geometry, raster state and draw range.
        draws[first].rigid_instance_run_ = static_cast<unsigned>(
            std::min<std::size_t>(count, std::numeric_limits<unsigned>::max()));
    }
}

/**
 * @brief Finish only the unprojected gaps in a group before publishing it for reuse.
 * @param draws Unsorted packets that already carry their final world matrices.
 * @param projected Ordered list of preprojected ranges.
 * @param firstRange First entry in projected that belongs to this group.
 * @param groupFirst First draw packet written for the group.
 * @param projection World-to-clip matrix of the current pass.
 */
void CompleteInstanceProjection(
    std::vector<Draw>&         draws,
    std::vector<DrawInterval>& projected,
    std::size_t                firstRange,
    std::size_t                groupFirst,
    const Matrix&              projection) {
    auto       pending = groupFirst;
    const auto finish  = [&](std::size_t end) {
        ForEachProjectedInstance(end - pending, [&](std::size_t index) {
            auto& item      = draws[pending + index];
            item.transform_ = projection * item.model_;
        });
    };
    // Inside and compacted ranges already contain final projection. Only the serial fallback
    // packets between them still carry their local-to-world matrix in the clip slot.
    for (const auto& [first, end] : std::span{projected}.subspan(firstRange)) {
        finish(first);
        pending = end;
    }
    finish(draws.size());
    projected.resize(firstRange);
    projected.emplace_back(groupFirst, draws.size());
}

/**
 * @brief Traverse visible nodes parent-first to capture transforms, meshes, and lights.
 * @param node Scene or imported asset node being processed.
 * @param parent Parent node or asset element containing this object.
 * @param parentOpacity Product of all ancestor opacity factors.
 * @param camera Camera choosing layers and distance-ordered subtrees.
 * @param aspect Aspect used to project the camera's full field of view.
 * @param previousLods Accepted selections from the same retained View.
 * @param nextLods Selection history staged by this traversal.
 * @param draws Recorded draw commands to process.
 * @param shadowOnly Authored caster packets proven to be outside the camera's clip volume.
 * @param projected Opaque instance intervals that already carry final clip transforms.
 * @param lighting Lighting inputs used for the current pass.
 * @param shadows Shadow resources or configuration for the scene.
 * @param frustum Conservative camera culling planes, when offscreen geometry can be skipped.
 * @param lineCulling Conservative lateral coverage of thick screen-space strokes.
 * @param pointCulling Conservative coverage of point sprites in this View.
 * @param cameraMaterial Deferred replacement snapshots and instance coverage inputs.
 * @param materialPool Stable storage for authored mesh group snapshots.
 * @param scatterPairs Indices of volume draw pairs waiting for the complete light list.
 * @param jointPalettes Frame-local palettes shared by primitives using the same skin and model.
 * @param instancePlacements Preprojected placements shared by compatible material groups.
 * @param targetSize Full physical raster extent for projecting Gaussian covariance.
 * @param groupOrder Priority inherited from the closest Group on one of the camera's layers.
 * @param coverageOnly Whether to collect drawable silhouettes independently of opacity.
 * @param reflected Capture camera selecting the permitted nested reflector, if any.
 * @param highQuality Apply the high quality light distribution to this subtree.
 * @param selectedLevel Whether a multi-level LOD selected this subtree's root for the camera.
 */
void Collect(
    const Object3D&            node,
    const Matrix&              parent,
    float                      parentOpacity,
    const Camera&              camera,
    float                      aspect,
    const LodHistory&          previousLods,
    LodHistory&                nextLods,
    std::vector<Draw>&         draws,
    std::vector<Draw>&         shadowOnly,
    std::vector<DrawInterval>& projected,
    SceneLighting&             lighting,
    ShadowPlan*                shadows,
    const CameraFrustum*       frustum,
    const WideLineCulling&     lineCulling,
    const PointCulling&        pointCulling,
    CameraMaterial&            cameraMaterial,
    DrawMaterialPool&          materialPool,
    std::vector<std::size_t>&  scatterPairs,
    JointPaletteCache&         jointPalettes,
    InstancePlacementCache&    instancePlacements,
    PixelSize                  targetSize,
    float                      groupOrder,
    bool                       coverageOnly,
    const ReflectedCamera*     reflected,
    bool                       highQuality,
    bool                       selectedLevel = false) {
    if (!node.visible_ && !selectedLevel) {
        return;
    }
    const bool match = node.layers_.Test(camera.layers_);
    if (!match && node.Children().empty()) {
        return;
    }
    const float order     = std::isnan(node.render_order_) ? 0.0f : node.render_order_;
    const auto  firstDraw = draws.size();
    // Resolve the transform and opacity for children once, including non-mesh group nodes.
    const Matrix world       = parent * LocalTransform(node);
    const float  nodeOpacity = parentOpacity * node.Opacity();
    /*
     * A heterogeneous batch owns one instanced range per shape. Keep the public
     * node as the owner for sorting, layers, shadow flags and selection passes.
     */
    const auto recordMesh = [&](const Mesh* mesh) {
        const auto* mirror      = dynamic_cast<const Reflector*>(mesh);
        const auto& source      = mesh->GetGeometry();
        const auto  geometry    = Geometry::Snapshot(source);
        const auto  selected    = source->GetDrawRange();
        const auto* instanced   = dynamic_cast<const InstancedMesh*>(mesh);
        const auto& weights     = mesh->GetMorphWeights();
        const bool  depthMirror = mirror && mirror->Options().depth_fade_.has_value();
        const auto  inherited   = weights ? weights->ResolvedValues() : std::span<const float>{};

        // Independently posed placements need their own bounds and sparse influence lists.
        const bool independentMorphs = instanced && InstanceCulling::HasActiveOverrides(*instanced);
        const bool batchPlacements   = instanced && instanced->Count() >= 256 && !independentMorphs;
        const bool sharePlacements =
            batchPlacements && ((!mesh->materials_.empty() && source->Groups().size() > 1) ||
                                InstanceCulling::SharesPlacements(*instanced));

        // All inheriting placements and material groups can share one deformed local extent.
        std::optional<GeometryBounds> inheritedBounds;
        bool                          boundedInherited = false;

        // Keep one inherited pose. Only material groups can revisit a placement within this pass.
        // An engaged empty snapshot means a rigid pose.
        std::optional<std::shared_ptr<const DrawPose>> pose;

        // Prepare stream offsets lazily and share them across all independently posed placements.
        std::optional<MorphLayout>                                       morphLayout;
        std::unordered_map<std::size_t, std::shared_ptr<const DrawPose>> instancePoses;
        const bool reuseInstancePoses  = !mesh->materials_.empty() && source->Groups().size() > 1;
        bool       inheritedColorMorph = false;
        const auto captureMorph        = [&](std::span<const float> coefficients) {
            // A single inherited pose can be packed directly into its snapshot.
            if (!independentMorphs) {
                return ActiveMorphs(*geometry, coefficients);
            }
            // Instance overrides and the inherited pose all reference the same vertex atlas.
            if (!morphLayout) {
                morphLayout.emplace(*geometry);
            }
            return morphLayout->Capture(coefficients);
        };
        const auto record = [&](const MeshMaterial& sourceMaterial, DrawRange range) {
            const auto& authored    = sourceMaterial.Published();
            const auto* replacement = cameraMaterial.Select(authored);
            const float opacity     = nodeOpacity * authored.Opacity();

            /*
             * A fully transparent graph still contributes a Light Path crossing.
             * Preserve it in trace captures and in their independent scene export.
             * Hidden slots and zero-opacity scene nodes remain absent everywhere.
             */
            const bool traceCrossing = !cameraMaterial.Forward() && nodeOpacity > 0 &&
                                       authored.shader_program_ && authored.Transparent();
            if (!authored.visible_ || !range.count_ ||
                (reflected && mirror && mirror != reflected->secondary_ && !replacement) ||
                (!coverageOnly && !traceCrossing && opacity <= 0 &&
                 (!replacement || nodeOpacity <= 0))) {
                return;
            }
            const auto& surface    = replacement ? *replacement : authored;
            const auto& baseBounds = geometry->LocalBounds();
            const auto* standard   = surface.Standard();
            const bool  volume = cameraMaterial.Forward() && !replacement && !mirror && standard &&
                                standard->has_volume_ &&
                                (standard->volume_only_ || surface.Transmissive());
            const bool keepCaster = shadows && node.cast_shadow_ && opacity > 0;
            // The shared-pose projection path only emits camera ranges. Keep it intact for
            // large inherited caster sets, which otherwise need a second placement traversal.
            const bool cull = baseBounds && (!keepCaster || !batchPlacements) &&
                              node.frustum_culled_ && CanCullForCamera(*mesh, surface, frustum);
            const auto* commonBounds = &baseBounds;
            if (cull && !depthMirror && !inherited.empty()) {
                // Resolve the common pose only when this camera group can actually use it.
                if (!boundedInherited) {
                    inheritedBounds  = geometry->TriangleBoundsForMorph(inherited);
                    boundedInherited = true;
                }
                commonBounds = &inheritedBounds;
            }
            const auto preparePose = [&] {
                if (!pose) {
                    const auto* skin           = depthMirror ? nullptr : mesh->skin_.get();
                    const auto  requiredJoints = geometry->RequiredJointCount();
                    // A bound palette must cover every GPU matrix lookup, even when several
                    // poses share the same native buffer page.
                    if (skin && !skin->joints_.empty() &&
                        (!requiredJoints || requiredJoints > skin->joints_.size())) {
                        throw std::invalid_argument("Skin binding does not cover geometry joints");
                    }
                    pose = jointPalettes.Capture(
                        skin,
                        world,
                        weights && !depthMirror ? captureMorph(inherited) : MorphInfluences{});
                    inheritedColorMorph = instanced && *pose && HasMorphColor((*pose)->morph_);
                }
            };
            const unsigned objectFields =
                mirror ? 0 : ObjectDemand(authored, cameraMaterial.Forward());
            const bool perPlacement = instanced && (objectFields & kPlacementFields);
            const auto packet       = [&] {
                // Freeze common state only when at least one placement survives culling.
                const bool alphaHash = authored.alpha_hash_ && !authored.Depth() &&
                                       !authored.Shadow() && !authored.SpriteSettings();
                const auto& published = sourceMaterial.PublishedSnapshot();

                /*
                 * Shared object and camera inputs bind once per mesh. Position,
                 * local transforms and random require the individual slot.
                 */
                const auto* filtered =
                    cameraMaterial.Forward() && !mirror ? authored.ForwardGraph() : nullptr;
                const bool bindOnce = objectFields && !perPlacement;
                const bool reuse    = published && !filtered && !mirror && !bindOnce &&
                                   opacity == authored.opacity_ &&
                                   alphaHash == authored.alpha_hash_;
                const auto configure = [&](MeshMaterial& recorded) {
                    if (filtered) {
                        recorded.ApplyForwardGraph(*filtered);
                    }
                    if (bindOnce) {
                        BindObject(
                            recorded,
                            node,
                            geometry.get(),
                            world,
                            lighting.world_to_view_,
                            0,
                            cameraMaterial.Forward(),
                            cameraMaterial.occlusion_distance_);
                    }
                    recorded.opacity_    = opacity;
                    recorded.alpha_hash_ = alphaHash;
                    if (mirror) {
                        // Keep the plane's raster controls when selecting the mirror
                        // shader.
                        recorded = MeshBasicMaterial{
                                  {0, 0, 0, 1}
                        };
                        recorded.opacity_               = opacity;
                        recorded.transparent_           = authored.Transparent() || depthMirror;
                        recorded.blending_              = authored.blending_;
                        recorded.custom_blend_          = authored.custom_blend_;
                        recorded.depth_test_            = authored.depth_test_;
                        recorded.depth_func_            = authored.depth_func_;
                        recorded.depth_write_override_  = authored.depth_write_override_;
                        recorded.color_write_           = authored.color_write_;
                        recorded.polygon_offset_        = authored.polygon_offset_;
                        recorded.polygon_offset_factor_ = authored.polygon_offset_factor_;
                        recorded.polygon_offset_units_  = authored.polygon_offset_units_;
                        recorded.side_                  = authored.side_;
                        recorded.shadow_side_           = authored.shadow_side_;
                        recorded.force_single_pass_     = authored.force_single_pass_;
                        recorded.clipping_              = authored.clipping_;
                    }
                };
                auto material = reuse ? materialPool.UsePublished(published)
                                            : materialPool.Store(authored, configure);
                if (cameraMaterial.Forward() && !replacement) {
                    cameraMaterial.TrackDepth(material.Get());
                }

                /*
                 * Build the UV frame before expanding Parametric corners so
                 * shared vertices keep their smoothed incident derivatives.
                 */
                const auto fields = GeometryFields(material.Get().Standard());
                auto       stream = geometry;
                if (stream->Topology() == PrimitiveTopology::TRIANGLES) {
                    if (fields & kUvTangentFields) {
                        stream = Geometry::TangentSnapshot(stream);
                    }
                    if (!cameraMaterial.capture_ && (fields & kParametricFields)) {
                        stream = Geometry::CornerSnapshot(stream);
                    }
                }
                return Draw{
                          .geometry_       = std::move(stream),
                          .material_       = std::move(material),
                          .transform_      = Matrix{1},
                          .model_          = Matrix{1},
                          .pose_           = *pose,
                          .cast_shadow_    = node.cast_shadow_ && (coverageOnly || opacity > 0),
                          .receive_shadow_ = node.receive_shadow_,
                          .object_         = &node,
                          .instance_group_ = instanced ? draws.size() + 1 : 0,
                          .reflector_      = mirror,
                          .group_order_    = groupOrder,
                          .render_order_   = order,
                          .override_material_ =
                        replacement ? cameraMaterial.Add(*geometry, nodeOpacity) : 0,
                          .sort_id_       = node.Id(),
                          .range_         = range,
                          .color_binding_ = VertexColorBinding(authored, *geometry)};
            };
            const auto*         bounds = *commonBounds ? &**commonBounds : nullptr;
            std::optional<Draw> prototype;
            const auto          append = [&](const Matrix&          model,
                                    Vec3                   tint,
                                    std::size_t            slot,
                                    std::span<const float> slotWeights,
                                    bool                   fineCull) {
                const bool                    overridesMorph = !slotWeights.empty();
                bool                          cameraVisible  = true;
                std::optional<GeometryBounds> deformed;
                if (fineCull) {
                    // Test the slot's own deformation before deciding which pass needs it.
                    if (overridesMorph) {
                        deformed      = geometry->TriangleBoundsForMorph(slotWeights);
                        cameraVisible = !deformed || !frustum->Excludes(*deformed, model);
                    } else {
                        cameraVisible = !bounds || !frustum->Excludes(*bounds, model);
                    }
                }
                if (!cameraVisible && !keepCaster) {
                    return;
                }
                preparePose();
                if (!prototype) {
                    prototype.emplace(packet());
                }
                const bool hasTint = tint.x_ != 1 || tint.y_ != 1 || tint.z_ != 1;
                const bool captureSlot = overridesMorph || (hasTint && inheritedColorMorph);
                std::shared_ptr<const DrawPose> snapshot;
                if (captureSlot) {
                    // Build the pose once. A single material can store it directly in the draw.
                    const auto capture = [&] {
                        auto records = overridesMorph ? captureMorph(slotWeights) : (*pose)->morph_;
                        const bool tintMorph = hasTint && HasMorphColor(records);
                        if (tintMorph) {
                            PrependMorphColorTint(
                                records, *geometry, overridesMorph ? slotWeights : inherited, tint);
                        }
                        return DrawPose::WithMorph(*pose, std::move(records), tintMorph, deformed);
                    };
                    if (reuseInstancePoses) {
                        const auto [position, inserted] = instancePoses.try_emplace(slot);
                        if (inserted) {
                            position->second = capture();
                        }
                        snapshot = position->second;
                    } else {
                        snapshot = capture();
                    }
                }
                auto& item = (cameraVisible ? draws : shadowOnly).emplace_back(*prototype);
                item.transform_ = model;
                item.model_     = model;

                /*
                 * An instance-specific program must not be submitted with
                 * the batch leader's material. Camera overrides bind later.
                 */
                if (perPlacement) {
                    item.material_ =
                        materialPool.Store(prototype->Material(), [&](MeshMaterial& recorded) {
                            BindObject(
                                recorded,
                                node,
                                geometry.get(),
                                model,
                                lighting.world_to_view_,
                                slot + 1,
                                cameraMaterial.Forward(),
                                cameraMaterial.occlusion_distance_);
                        });
                    item.instance_group_ = 0;
                }
                const bool scatter = volume && standard->has_volume_scatter_;
                if (volume && !scatter) {
                    item.material_ =
                        materialPool.Store(item.Material(), [&](MeshMaterial& material) {
                            BindForwardVolume(
                                material,
                                baseBounds ? &*baseBounds : nullptr,
                                model,
                                lighting,
                                camera.NearPlane(),
                                !item.pose_);
                        });
                    item.instance_group_ = 0;
                    if (standard->volume_only_) {
                        item.cast_shadow_    = false;
                        item.receive_shadow_ = false;
                    }
                }
                /*
                 * Captured ray queries must distinguish instances after
                 * their borrowed scene object pointers have been released.
                 */
                if (instanced && (replacement || cameraMaterial.capture_)) {
                    item.object_instance_ = slot + 1;
                }
                if (!cameraVisible) {
                    // The light sees the authored silhouette. Shadow submission uses the model
                    // and has no camera batching or camera-only material override.
                    item.override_material_ = 0;
                    item.instance_group_    = 0;
                }
                if (captureSlot) {
                    item.pose_ = std::move(snapshot);
                }
                // An active color target consumes the instance tint at the base vertex.
                item.instance_tint_ = item.pose_ && item.pose_->vertex_tint_ ? Vec3{1, 1, 1} : tint;
                if (scatter) {
                    item.cast_shadow_    = false;
                    item.receive_shadow_ = false;
                    if (cameraVisible) {
                        /*
                         * Depth ties use insertion order. Reserve both draws together
                         * and resolve after lights from later siblings are known.
                         */
                        scatterPairs.push_back(draws.size() - 1);
                        draws.push_back(item);
                    }
                }
            };
            if (instanced) {
                const auto* visibility = cull ? frustum : nullptr;
                if (batchPlacements && !perPlacement && !volume && !authored.Transparent() &&
                    !authored.Transmissive() && !replacement) {
                    using Coverage        = CameraFrustum::Coverage;
                    const auto placements = instanced->Instances();
                    const auto groupFirst = draws.size();
                    const auto firstRange = projected.size();
                    if (sharePlacements) {
                        const auto source =
                            instancePlacements.Find(placements, world, bounds, visibility);
                        if (source) {
                            if (source->first == source->second) {
                                return;
                            }
                            preparePose();
                            if (!inheritedColorMorph) {
                                prototype.emplace(packet());
                                if (!prototype->Material().Transparent()) {
                                    // Read by index after resizing the draw list, which may have
                                    // moved the original group's packets to a new allocation.
                                    AppendProjectedInstances(
                                        *prototype,
                                        source->second - source->first,
                                        draws,
                                        projected,
                                        groupFirst,
                                        [&](std::size_t index, Draw& item) {
                                            const auto& prior   = draws[source->first + index];
                                            item.model_         = prior.model_;
                                            item.transform_     = prior.transform_;
                                            item.instance_tint_ = prior.instance_tint_;
                                        });
                                    return;
                                }
                            }
                        }
                    }
                    InstanceCulling::VisitRanges(
                        *instanced,
                        bounds,
                        world,
                        visibility,
                        [&](std::size_t first, std::size_t end, Coverage cover) {
                            if (cover == Coverage::OUTSIDE) {
                                // No slot has a separate Morph bound that could escape this range.
                                return;
                            }
                            const auto candidates = placements.subspan(first, end - first);
                            // Large boundary ranges can be tested independently without first
                            // creating a complete draw packet for each candidate.
                            const auto selected =
                                cover == Coverage::INTERSECTING && bounds && visibility
                                    ? InstanceCulling::SelectSlots(
                                          candidates, *bounds, world, *visibility)
                                    : std::nullopt;
                            const auto slots = selected
                                                   ? std::span<const std::size_t>{selected->slots_}
                                                   : std::span<const std::size_t>{};
                            if (selected && slots.empty() && !selected->all_visible_) {
                                return;
                            }
                            if (cover == Coverage::INSIDE || selected) {
                                preparePose();
                                if (!prototype && !inheritedColorMorph) {
                                    prototype.emplace(packet());
                                }
                                // Inherited opacity can require sorting, and color Morph may
                                // consume a placement tint before adding its vertex deltas.
                                if (!inheritedColorMorph && !prototype->Material().Transparent()) {
                                    AppendSharedInstances(
                                        *prototype,
                                        candidates,
                                        slots,
                                        world,
                                        lighting.world_to_clip_,
                                        draws,
                                        projected,
                                        groupFirst);
                                    return;
                                }
                            }
                            const bool fineCull = cover == Coverage::INTERSECTING && !selected;
                            // Medium and serial ranges can cull and emit in one traversal.
                            // Keep small ranges on the direct test to amortize preparing six
                            // planes.
                            constexpr std::size_t kSharedFineCullThreshold = 32;
                            if (fineCull && bounds && visibility &&
                                candidates.size() >= kSharedFineCullThreshold) {
                                const InstanceRangeFrustum range{
                                    world, candidates.front(), *bounds, *visibility};
                                for (std::size_t index = 0; index < candidates.size(); ++index) {
                                    const auto& instance = candidates[index];
                                    Matrix      model;
                                    if (range.Resolve(instance, model)) {
                                        append(model, instance.color_, first + index, {}, false);
                                    }
                                }
                                return;
                            }
                            const auto AppendVisible = [&](std::size_t index) {
                                const auto& instance = candidates[index];
                                append(
                                    world * glm::make_mat4(instance.matrix_.data()),
                                    instance.color_,
                                    first + index,
                                    {},
                                    fineCull);
                            };
                            if (!slots.empty()) {
                                // Color Morph and sorted transparency still use their original
                                // packet path, but their selected slots need no further tests.
                                std::ranges::for_each(slots, AppendVisible);
                            } else {
                                for (std::size_t index = 0; index < candidates.size(); ++index) {
                                    AppendVisible(index);
                                }
                            }
                        });
                    if (sharePlacements) {
                        const bool empty = groupFirst == draws.size();
                        if (empty || (!inheritedColorMorph && prototype &&
                                      !prototype->Material().Transparent())) {
                            // Publish a uniform final transform layout for the next group even
                            // when some visible slots needed individual fine tests.
                            if (!empty) {
                                CompleteInstanceProjection(
                                    draws,
                                    projected,
                                    firstRange,
                                    groupFirst,
                                    lighting.world_to_clip_);
                            }
                            instancePlacements.Remember(
                                placements, world, bounds, visibility, {groupFirst, draws.size()});
                        }
                    }
                    return;
                }
                // Consecutive placements of a single material group can share one native draw.
                // Use a different batch identity for every group, including overlapping ranges.
                InstanceCulling::Visit(
                    *instanced,
                    bounds,
                    world,
                    visibility,
                    [&](std::size_t            index,
                        const MeshInstance&    instance,
                        std::span<const float> slotWeights,
                        bool                   fineCull) {
                        append(
                            world * glm::make_mat4(instance.matrix_.data()),
                            instance.color_,
                            index,
                            slotWeights,
                            fineCull);
                    },
                    keepCaster && cull);
            } else {
                append(world, {1, 1, 1}, 0, {}, cull);
            }
        };
        if (mesh->materials_.empty()) {
            // A scalar material always draws the requested interval, including ungrouped geometry.
            record(mesh->GetMaterial(), selected);
        } else if (selected.count_) {
            // Each material group is sorted and shaded independently without slicing the buffers.
            for (const auto& group : source->Groups()) {
                if (group.material_index_ < mesh->materials_.size()) {
                    record(
                        mesh->materials_[group.material_index_],
                        IntersectGroup(selected, group.range_));
                }
            }
        }
    };
    const auto* mesh = dynamic_cast<const Mesh*>(&node);
    if (mesh && match) {
        recordMesh(mesh);
    } else if (const auto* batch = dynamic_cast<const BatchedMesh*>(&node); batch && match) {
        batch->ForEachGroup([&](const InstancedMesh& mesh, auto) { recordMesh(&mesh); });
    } else if (const auto* volume = dynamic_cast<const Volume*>(&node); volume && match) {
        /*
         * Submit the actual intersection positions. Ordinary opaque meshes
         * and independently projected volumes now share the device depth test.
         */
        if (nodeOpacity > 0) {
            /*
             * Blended placements require a single nearest sample across the batch.
             * Independent device fragments would instead blend every intersection.
             */
            auto packet   = cameraMaterial.volume_extent_ && nodeOpacity == 1
                                ? VolumeDraw::Prepare(*volume, cameraMaterial.volume_extent_)
                                : nullptr;
            auto geometry = packet ? VolumeDraw::Proxy()
                                   : volume->Project(lighting.world_to_clip_ * world, targetSize);
            if (geometry) {
                MeshMaterial material{MeshBasicMaterial{}};
                material.opacity_     = nodeOpacity;
                material.transparent_ = nodeOpacity < 1;
                PointDraw samples{};
                samples.volume_        = std::move(packet);
                samples.size_          = pointCulling.PixelDiameter();
                samples.vertex_colors_ = true;
                auto record =
                    DrawMaterial{std::move(material), std::move(samples), std::vector<DrawRange>{}};
                draws.push_back({geometry, std::move(record), world, world});
                draws.back().range_  = geometry->GetDrawRange();
                draws.back().object_ = volume;
            }
        }
    } else if (const auto* cloud = dynamic_cast<const GaussianSplats*>(&node); cloud && match) {
        if (!coverageOnly && nodeOpacity > 0) {
            auto geometry = GaussianProjectionCache::Project(
                *cloud,
                lighting.world_to_clip_ * world,
                lighting.world_to_view_ * world,
                targetSize);
            if (geometry) {
                MeshMaterial material{MeshBasicMaterial{}};
                material.transparent_ = true;
                material.opacity_     = nodeOpacity;
                draws.push_back({std::move(geometry), std::move(material), world, world});
                draws.back().object_ = cloud;
            }
        }
    } else if (const auto* sprite = dynamic_cast<const Sprite*>(&node); sprite && match) {
        auto material           = MeshMaterial::CopyRenderState(sprite->material_);
        material.alpha_hash_    = false;
        material.opacity_       = material.Opacity() * nodeOpacity;
        material.wireframe_     = false;
        const auto* replacement = cameraMaterial.Select(material);
        if (material.visible_ &&
            (coverageOnly || material.opacity_ > 0 || (replacement && nodeOpacity > 0))) {
            // All sprites share one indexed quad. The model carries the camera-specific placement.
            static const auto quad = Geometry::Plane(1, 1);
            const auto        model =
                SpriteModel(*sprite, world, lighting.world_to_view_, camera.IsOrthographic());
            if (model && (!frustum || !sprite->frustum_culled_ ||
                          !frustum->Excludes(*quad->LocalBounds(), *model))) {
                draws.push_back({quad, std::move(material), *model, *model});
                draws.back().object_ = sprite;
                // Anchor shifts only change the quad's position in the camera plane.
                draws.back().sort_depth_ = -(lighting.world_to_view_ * world[3]).z;
                if (replacement) {
                    cameraMaterial.Record(draws.back(), nodeOpacity);
                }
            }
        }
    } else if (const auto* wide = dynamic_cast<const Line2*>(&node); wide && match) {
        const auto&  style    = wide->material_;
        const auto&  geometry = wide->GetGeometry();
        const auto   range    = geometry->GetDrawRange();
        MeshMaterial material{style.color_, nullptr};
        material.fog_                   = style.fog_;
        material.clipping_              = style.clipping_;
        material.alpha_to_coverage_     = style.alpha_to_coverage_;
        material.depth_test_            = style.depth_test_;
        material.depth_func_            = style.depth_func_;
        material.color_write_           = style.color_write_;
        material.polygon_offset_        = style.polygon_offset_;
        material.polygon_offset_factor_ = style.polygon_offset_factor_;
        material.polygon_offset_units_  = style.polygon_offset_units_;
        material.opacity_               = style.opacity_;
        material.opacity_               = material.Opacity() * nodeOpacity;
        // Fractional edge coverage needs the color of opaque objects behind the stroke.
        material.transparent_ =
            style.transparent_ || (style.antialias_ && !style.alpha_to_coverage_);
        material.blending_     = style.blending_;
        material.custom_blend_ = style.custom_blend_;
        if (range.count_ && (coverageOnly || material.opacity_ > 0) && style.width_ > 0 &&
            std::isfinite(style.width_)) {
            // A zero-length period cannot be reduced modulo the cumulative path distance.
            if (style.dashed_ &&
                (!(style.dash_size_ > 0) || !(style.gap_size_ >= 0) ||
                 !std::isfinite(style.dash_size_ + style.gap_size_) ||
                 !std::isfinite(style.dash_scale_) || !std::isfinite(style.dash_offset_))) {
                throw std::invalid_argument("Invalid wide line dash pattern");
            }
            // Use the same projection coefficients as the vertex shader for both width modes.
            auto ranges = wide->frustum_culled_ ? lineCulling.Select(
                                                      *geometry,
                                                      lighting.world_to_clip_ * world,
                                                      style,
                                                      range,
                                                      lighting.line_projection_,
                                                      camera.IsOrthographic())
                                                : std::nullopt;
            if (!ranges || !ranges->empty()) {
                // Keep the stroke controls and its clipped ranges with the material snapshot.
                auto recorded = DrawMaterial{
                    std::move(material),
                    style.CopyRenderState(),
                    ranges ? std::move(*ranges) : std::vector<DrawRange>{}};
                draws.push_back({geometry, std::move(recorded), world, world});
                draws.back().range_  = range;
                draws.back().object_ = wide;
            }
        }
    } else if (const auto* line = dynamic_cast<const Line*>(&node); line && match) {
        MeshMaterial material{line->material_.CopyRenderState()};
        const auto&  source           = line->GetGeometry();
        const auto   geometry         = Geometry::Snapshot(source);
        const auto   range            = source->GetDrawRange();
        material.alpha_hash_          = false;
        material.opacity_             = material.Opacity() * nodeOpacity;
        material.unlit_.double_sided_ = true;
        // Native lines use the same color, texture and deformation data as an unlit mesh.
        const auto* replacement = cameraMaterial.Select(material);
        if (material.visible_ && range.count_ >= 2 &&
            (coverageOnly || material.opacity_ > 0 || (replacement && nodeOpacity > 0))) {
            const auto& weights = line->GetMorphWeights();
            draws.push_back(
                {geometry,
                 std::move(material),
                 world,
                 world,
                 DrawPose::Make(
                     {}, weights ? ActiveMorphs(*geometry, *weights) : MorphInfluences{})});
            draws.back().cast_shadow_ =
                line->cast_shadow_ && (coverageOnly || draws.back().Material().opacity_ > 0);
            draws.back().line_depth_write_ = line->depth_write_;
            draws.back().range_            = range;
            draws.back().object_           = line;
            if (replacement) {
                cameraMaterial.Record(draws.back(), nodeOpacity);
            }
        }
    } else if (const auto* points = dynamic_cast<const Points*>(&node); points && match) {
        const auto&  authored = points->material_;
        const auto&  geometry = points->GetGeometry();
        const auto   range    = geometry->GetDrawRange();
        MeshMaterial material{authored.color_, authored.map_};
        material.fog_               = authored.fog_;
        material.clipping_          = authored.clipping_;
        material.alpha_to_coverage_ = authored.alpha_to_coverage_;
        material.depth_test_        = authored.depth_test_;
        material.depth_func_        = authored.depth_func_;
        material.color_write_       = authored.color_write_;
        material.opacity_           = authored.opacity_;
        material.transparent_       = authored.transparent_;
        material.blending_          = authored.blending_;
        material.custom_blend_      = authored.custom_blend_;
        material.opacity_           = material.Opacity() * nodeOpacity;
        // A cloud is one sortable draw. Point instances preserve their input order within it.
        if (range.count_ && (coverageOnly || material.opacity_ > 0) && authored.size_ > 0 &&
            std::isfinite(authored.size_)) {
            // Only copy small active weight records. The point and delta streams stay on the GPU.
            const auto& weights   = points->GetMorphWeights();
            auto        morph     = weights ? ActiveMorphs(*geometry, *weights) : MorphInfluences{};
            const bool  displaced = std::ranges::any_of(morph, [](const glm::uvec4& entry) {
                return entry.x != std::numeric_limits<std::uint32_t>::max();
            });
            // The base bounds stay valid for color-only morphs. An active position target
            // can introduce coverage outside those bounds, so retain its entire authored interval.
            auto visible = points->frustum_culled_ && !displaced
                               ? pointCulling.Select(
                                     *geometry,
                                     lighting.world_to_clip_ * world,
                                     authored.size_,
                                     authored.size_attenuation_,
                                     range)
                               : std::nullopt;
            if (!visible || !visible->empty()) {
                // One snapshot owns the point draw's shared raster state and visibility.
                auto pointRaster = PointDraw{
                    authored.size_,
                    std::clamp(authored.alpha_test_, 0.0f, 1.0f),
                    authored.size_attenuation_,
                    authored.vertex_colors_,
                    authored.depth_write_,
                    authored.force_quads_,
                    authored.alpha_map_};
                auto recorded = DrawMaterial{
                    std::move(material),
                    std::move(pointRaster),
                    visible ? std::move(*visible) : std::vector<DrawRange>{}};
                draws.push_back(
                    {geometry,
                     std::move(recorded),
                     world,
                     world,
                     DrawPose::Make({}, std::move(morph))});
                draws.back().range_  = range;
                draws.back().object_ = points;
            }
        }
    } else if (const auto* lod = dynamic_cast<const LOD*>(&node); lod && !lod->Levels().empty()) {
        // Use the same selected subtree for color, transmission, deformations and shadow casters.
        const auto& levels   = lod->Levels();
        const auto& position = world[3];
        const auto& eye      = lighting.camera_;
        const auto* selected = nextLods.Select(
            *lod,
            {position.x, position.y, position.z},
            camera,
            {eye.x, eye.y, eye.z},
            match,
            previousLods);
        // Most LOD nodes contain only alternatives. Avoid looking at any of the skipped meshes.
        if (selected) {
            const bool managedVisibility = levels.size() > 1;
            if (levels.size() == node.Children().size()) {
                Collect(
                    *selected,
                    world,
                    nodeOpacity,
                    camera,
                    aspect,
                    previousLods,
                    nextLods,
                    draws,
                    shadowOnly,
                    projected,
                    lighting,
                    shadows,
                    frustum,
                    lineCulling,
                    pointCulling,
                    cameraMaterial,
                    materialPool,
                    scatterPairs,
                    jointPalettes,
                    instancePlacements,
                    targetSize,
                    groupOrder,
                    coverageOnly,
                    reflected,
                    highQuality,
                    managedVisibility);
            } else {
                // Preserve tree order for ordinary children and the selected alternative.
                for (const auto& child : node.Children()) {
                    const bool active = child.get() == selected;
                    if (active || std::ranges::find(levels, child.get(), &LodLevel::object_) ==
                                      levels.end()) {
                        Collect(
                            *child,
                            world,
                            nodeOpacity,
                            camera,
                            aspect,
                            previousLods,
                            nextLods,
                            draws,
                            shadowOnly,
                            projected,
                            lighting,
                            shadows,
                            frustum,
                            lineCulling,
                            pointCulling,
                            cameraMaterial,
                            materialPool,
                            scatterPairs,
                            jointPalettes,
                            instancePlacements,
                            targetSize,
                            groupOrder,
                            coverageOnly,
                            reflected,
                            highQuality,
                            active && managedVisibility);
                    }
                }
            }
            return;
        }
    } else if (match && dynamic_cast<const Group*>(&node)) {
        groupOrder = order;
    } else if (match && !coverageOnly) {
        CollectLight(node, parent, world, lighting, shadows, camera, aspect, highQuality);
    }
    // Triangle placements stamp their priority when appended so dense draw lists need no revisit.
    if (!mesh && firstDraw < draws.size() && !dynamic_cast<const BatchedMesh*>(&node)) {
        for (auto index = firstDraw; index < draws.size(); ++index) {
            auto& draw         = draws[index];
            draw.group_order_  = groupOrder;
            draw.render_order_ = order;
            draw.sort_id_      = node.Id();
        }
    }
    // A parent's layer decides its own contribution. Its children are tested independently.
    for (const auto& child : node.Children()) {
        Collect(
            *child,
            world,
            nodeOpacity,
            camera,
            aspect,
            previousLods,
            nextLods,
            draws,
            shadowOnly,
            projected,
            lighting,
            shadows,
            frustum,
            lineCulling,
            pointCulling,
            cameraMaterial,
            materialPool,
            scatterPairs,
            jointPalettes,
            instancePlacements,
            targetSize,
            groupOrder,
            coverageOnly,
            reflected,
            highQuality);
    }
}

}  // namespace

/**
 * @brief Apply the view projection in parallel when the draw range outweighs scheduler overhead.
 * @param scene Scene whose objects or effects are traversed.
 * @param camera Camera and projection used by the scene.
 * @param aspect Aspect ratio used by the camera or target.
 * @param draws Recorded draw commands to process.
 * @param lighting Lighting inputs used for the current pass.
 * @param shadows Shadow resources or configuration for the scene.
 * @param viewport Viewport associated with this draw sequence.
 * @param raster Physical raster dimensions used to protect jittered edge coverage.
 * @param targetSize Full raster target used by the fragment coordinates.
 * @param preserveOffscreen Whether indirect light requires the off-camera scene geometry.
 * @param pixelRatio Physical pixels per logical View unit.
 * @param logicalHeight Logical View height used for perspective point attenuation.
 * @param previousLods Last accepted selections of this View.
 * @param nextLods New selections staged with the current image.
 * @param coverageOnly Collect all visible silhouettes with no lights, shadows or blend sort.
 * @param background Optional sky packet prepared by the renderer owning its environment.
 * @param capture World-space shading variant, or empty for projected raster queues.
 * @param environmentShadows Allow the View to opt out of distant-source shadow maps.
 * @param volumeExtent Device limit per grid axis. Zero forces portable projection.
 * @param workbench Optional view-only surface for model inspection.
 * @return Camera count and transmission start, without any shadow-only packets.
 */
SceneDrawRange AppendSceneDraws(
    const Scene&                  scene,
    const XOS::Nerion::Camera&    camera,
    float                         aspect,
    ClipScale                     viewport,
    PixelSize                     raster,
    PixelSize                     targetSize,
    bool                          preserveOffscreen,
    float                         pixelRatio,
    float                         logicalHeight,
    std::vector<Draw>&            draws,
    std::vector<RasterMaterial>&  clipping,
    SceneLighting&                lighting,
    std::unique_ptr<ShadowPlan>&  shadows,
    const LodHistory&             previousLods,
    LodHistory&                   nextLods,
    bool                          coverageOnly,
    const Draw*                   background,
    std::optional<CaptureShading> capture,
    bool                          environmentShadows,
    int                           volumeExtent,
    const MeshMaterial*           workbench) {
    if (!coverageOnly && scene.environment_) {
        const auto lookup     = EnvironmentLookup(scene.EnvironmentRotation());
        lighting.environment_ = {
            std::max(0.0f, scene.environment_intensity_), lookup.x, lookup.y, 0};
        if (const auto& box = scene.GetEnvironmentBox()) {
            const auto& origin                = box->capture_position_;
            const auto& low                   = box->minimum_;
            const auto& high                  = box->maximum_;
            lighting.environment_box_origin_  = {origin.x_, origin.y_, origin.z_, 1};
            lighting.environment_box_minimum_ = {low.x_, low.y_, low.z_, 0};
            lighting.environment_box_maximum_ = {high.x_, high.y_, high.z_, 0};
        }
        /*
         * The bounds consume only XYZ. Store the remaining orientation
         * components after setting the box so SSR and forward draws receive
         * identical data without growing the per-view constant buffer.
         */
        lighting.environment_box_minimum_.w = lookup.z;
        lighting.environment_box_maximum_.w = lookup.w;
    }
    /*
     * Forward captures expand world-space triangles for both the light and
     * camera. Only path captures compute visibility with secondary rays.
     */
    auto shadowPlan =
        capture != CaptureShading::PATH && !coverageOnly && !workbench && scene.shadows_enabled_
            ? std::make_unique<ShadowPlan>()
            : nullptr;
    const bool validShadowSize = std::has_single_bit(scene.shadow_map_size_) &&
                                 scene.shadow_map_size_ >= 64 && scene.shadow_map_size_ <= 2048;
    if (shadowPlan && validShadowSize) {
        // Sun fit and atlas viewports depend on the final tile resolution during traversal.
        shadowPlan->tile_size_ = static_cast<int>(scene.shadow_map_size_);
    }
    if ((scene.Children().empty() && !background) || !scene.visible_) {
        return {};
    }
    // Viewport-adjusted projection shared by this entire draw range.
    const Matrix viewportAdjust = RectangleMatrix(
        viewport.offset_x_, viewport.offset_y_, viewport.scale_x_, viewport.scale_y_);
    const Matrix projection = CameraProjection(camera, aspect, lighting);
    const auto*  reflected  = dynamic_cast<const ReflectedCamera*>(&camera);
    const auto   rasterProjection =
        reflected ? reflected->ClipProjection(projection, lighting.world_to_view_) : projection;
    const Matrix viewProjection = viewportAdjust * (rasterProjection * lighting.world_to_view_);
    lighting.world_to_clip_     = viewProjection;
    if (background) {
        // Project a unit cube centered on the eye. Local cube positions supply the world
        // lookup rays. Moving the camera alone cannot change the visible environment.
        auto sky       = *background;
        sky.transform_ = viewportAdjust * projection * Matrix{glm::mat3{lighting.world_to_view_}};
        // Pin every projected vertex to the far plane before backend-specific depth remapping.
        for (int column = 0; column < 4; ++column) {
            sky.transform_[column].z = sky.transform_[column].w;
        }
        draws.push_back(std::move(sky));
    }
    // The sky is already projected and always precedes the camera geometry queues.
    const auto first = draws.size();
    // The culler and draw shaders reconstruct the same eye-space stroke from clip coordinates.
    // For an orthographic camera the shared eye-space translation cancels in line distances.
    lighting.line_projection_ = {
        viewport.scale_x_ * projection[0][0],
        viewport.scale_y_ * projection[1][1],
        camera.IsOrthographic() ? 1.0f / projection[2][2]
                                : viewport.offset_x_ - viewport.scale_x_ * projection[2][0],
        viewport.offset_y_ - viewport.scale_y_ * projection[2][1]};
    if (const auto planes = scene.ClippingPlanes(); !planes.empty()) {
        const auto toClip          = glm::transpose(glm::inverse(glm::dmat4{viewProjection}));
        lighting.raster_.clipping_ = PackRasterClipping(planes, toClip, targetSize);
    } else {
        lighting.raster_.clipping_.SetRaster(targetSize);
    }
    if (!coverageOnly) {
        lighting.raster_.fog_ = PackSceneFog(
            scene, camera.IsOrthographic(), viewportAdjust * rasterProjection, targetSize);
    }
    const CameraFrustum frustum{viewProjection, raster};
    // A sampled pass can rasterize into a smaller scratch target. Bound each axis by the
    // smaller extent so these retained instance ranges stay valid for every sample.
    const PixelSize minimumRaster{
        std::min(raster.width_, targetSize.width_), std::min(raster.height_, targetSize.height_)};
    const WideLineCulling lineCulling{minimumRaster, pixelRatio};
    const PointCulling    pointCulling{
        minimumRaster, pixelRatio, camera.IsOrthographic() ? 0.0f : logicalHeight * 0.5f};
    const auto*    replacement = workbench ? workbench : scene.override_material_.get();
    const auto*    override    = replacement && !coverageOnly ? &replacement->Published() : nullptr;
    CameraMaterial cameraMaterial{
        override,
        {},
        override || coverageOnly || capture ? 0 : volumeExtent,
        capture,
        scene.ambient_occlusion_distance_};
    DrawMaterialPool         materialPool;
    std::vector<std::size_t> scatterPairs;
    // Cache frame-local pose data before any camera or light pass can borrow its storage.
    JointPaletteCache      jointPalettes;
    InstancePlacementCache instancePlacements;
    // Large opaque ranges may already have their final clip transforms from collection.
    std::vector<DrawInterval> projected;
    // Casters outside this camera can still cover receivers when viewed by a light.
    std::vector<Draw> shadowOnly;
    Collect(
        scene,
        identity,
        1.0f,
        camera,
        aspect,
        previousLods,
        nextLods,
        draws,
        shadowOnly,
        projected,
        lighting,
        shadowPlan.get(),
        preserveOffscreen || capture ? nullptr : &frustum,
        lineCulling,
        pointCulling,
        cameraMaterial,
        materialPool,
        scatterPairs,
        jointPalettes,
        instancePlacements,
        targetSize,
        0.0f,
        coverageOnly,
        reflected,
        /*
         * The cone falloff belongs to the light distribution, including when
         * a path tracer captures the scene without allocating shadow maps.
         */
        scene.IsHighQualityRenderingEnabled());
    for (const auto index : scatterPairs) {
        BindForwardScatter(
            draws[index],
            draws[index + 1],
            materialPool,
            lighting,
            camera.NearPlane(),
            scene.volume_shadows_enabled_);
    }
    const auto count = draws.size() - first;
    /*
     * Freeze one camera-depth input after applying material overrides.
     * Exclude shadow-only packets and never mutate the source graph or a
     * material that may already be in flight on another view.
     */
    const auto bindVisibility = [&] {
        if ((!cameraMaterial.needs_depth_ && !cameraMaterial.needs_raycast_) ||
            !cameraMaterial.Forward() || !count || coverageOnly) {
            return;
        }
        auto                           packets = std::span{draws}.subspan(first, count);
        std::shared_ptr<const Texture> rays;
        const auto                     depth = BuildVisibilityDepth(
            packets,
            lighting.world_to_view_,
            rasterProjection,
            raster,
            scene.ClippingPlanes(),
            scene.local_clipping_enabled_,
            cameraMaterial.needs_raycast_ ? &rays : nullptr);
        BindVisibilityDepth(packets, depth, rays, materialPool);
    };
    if (capture && (!shadowPlan || !shadowPlan->faces_)) {
        /*
         * Preserve the original capture order and apply camera overrides
         * directly when no light needs the authored caster packets.
         */
        for (auto& draw : std::span{draws}.subspan(first)) {
            if (draw.override_material_) {
                cameraMaterial.Apply(draw, lighting.world_to_view_);
            }
        }
        bindVisibility();
        return {count, std::nullopt};
    }
    if (count == 0) {
        return {std::size_t(background != nullptr), std::nullopt};
    }
    // Update a disjoint range so oneTBB tasks can write directly into the output.
    const auto&     view = lighting.world_to_view_;
    const glm::vec4 eyeZ{view[0][2], view[1][2], view[2][2], view[3][2]};
    const auto      apply = [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            auto& item      = draws[i];
            item.transform_ = viewProjection * item.transform_;
            if (!coverageOnly &&
                (item.Material().Transparent() || item.Material().Transmissive())) {
                if (!item.Material().SpriteSettings()) {
                    // Eye depth also works for reflected cameras with an oblique projection.
                    const auto center = item.geometry_->SortCenter();
                    item.sort_depth_  = -glm::dot(
                        eyeZ, item.model_ * glm::vec4{center.x_, center.y_, center.z_, 1});
                }
                if (!std::isfinite(item.sort_depth_)) {
                    item.sort_depth_ = -std::numeric_limits<float>::infinity();
                }
            }
        }
    };
    const auto applyPending = [&](std::size_t begin, std::size_t end) {
        /*
         * Captures use the model transform for both projections. Keep draw
         * indices in collection order when pairing the two vertex streams.
         */
        if (capture) {
            return;
        }
        if (end - begin < 256) {
            apply(begin, end);
        } else {
            ParallelForRanges(begin, end, 128, apply);
        }
    };
    // Apply the original transform and blend-depth rules to the gaps between opaque batches.
    auto pending = first;
    for (const auto& [begin, end] : projected) {
        applyPending(pending, begin);
        pending = end;
    }
    applyPending(pending, draws.size());
    // Every surviving fragment stamps the same coverage bit. There is no blend ordering.
    if (coverageOnly) {
        if (scene.local_clipping_enabled_ ||
            std::ranges::any_of(std::span{draws}.subspan(first), &Draw::HasRasterCoverage)) {
            PackRasterMaterials(
                std::span{draws}.subspan(first),
                viewProjection,
                targetSize,
                nullptr,
                clipping,
                first,
                scene.local_clipping_enabled_);
        }
        return {count, std::nullopt};
    }

    // Alpha blending is ordered after all depth writers and remains stable at equivalent depths.
    const auto pass = std::span{draws}.subspan(first);
    /*
     * Give authored shadow maps priority when the atlas is nearly full.
     */
    if (shadowPlan && validShadowSize && environmentShadows) {
        AddEnvironmentShadows(scene, lighting, *shadowPlan, pass, shadowOnly);
    }
    if (shadowPlan && shadowPlan->faces_ != 0 && std::ranges::any_of(pass, [&](const Draw& draw) {
            return draw.receive_shadow_ && cameraMaterial.Surface(draw).ReceivesShadows();
        })) {
        if (!validShadowSize) {
            throw std::invalid_argument("Shadow map size must be a power of two from 64 to 2048");
        }
        // Collect caster indices after the color-order sort below.
        shadows = std::move(shadowPlan);
    }

    // A single preprojected range is opaque and all of its placements have the same priority.
    const bool orderedBatch =
        projected.size() == 1 && projected.front() == std::pair{first, draws.size()};
    auto transmissionStart = capture || orderedBatch ? std::nullopt : OrderDraws(pass);
    if (cameraMaterial.material_) {
        // The reference skips its backdrop capture whenever an override is present.
        transmissionStart.reset();
    } else if (transmissionStart) {
        *transmissionStart += first;
    }
    bool hasAuthoredCasters = false;
    if (shadows || !cameraMaterial.overrides_.empty()) {
        // Visible casters usually share their camera packet. Preserve the authored silhouette
        // for camera overrides and retain proven offscreen casters outside the camera range.
        std::vector<Draw> originalCasters;
        const auto        faceMasks =
            shadows ? BuildShadowFaceMasks(pass, *shadows) : std::vector<ShadowPlan::FaceMask>{};
        const auto offscreenMasks = shadows ? BuildShadowFaceMasks(shadowOnly, *shadows)
                                            : std::vector<ShadowPlan::FaceMask>{};
        const bool useFaceMasks   = !faceMasks.empty() || !offscreenMasks.empty();
        const auto end            = first + count;
        for (std::size_t index = first; index < end; ++index) {
            auto&      draw    = draws[index];
            const bool replace = draw.override_material_ != 0;
            if (shadows && draw.cast_shadow_) {
                hasAuthoredCasters = true;
                const auto faces =
                    faceMasks.empty() ? shadows->AllFaces() : faceMasks[index - first];
                if (faces) {
                    if (useFaceMasks) {
                        shadows->caster_faces_.push_back(faces);
                    }
                    if (replace) {
                        shadows->casters_.push_back(end + originalCasters.size());
                        originalCasters.push_back(draw);
                        originalCasters.back().override_material_ = 0;
                    } else {
                        shadows->casters_.push_back(index);
                    }
                }
                // A camera-only material must never become the caster's silhouette.
                if (replace) {
                    draw.cast_shadow_ = false;
                }
            }
            if (replace) {
                cameraMaterial.Apply(draw, lighting.world_to_view_);
            }
        }
        if (shadows) {
            // Append only after the loop so growing the buffer cannot invalidate a live packet.
            draws.insert(
                draws.end(),
                std::make_move_iterator(originalCasters.begin()),
                std::make_move_iterator(originalCasters.end()));
            // Each light rejects its own candidates independently of camera visibility.
            hasAuthoredCasters |= !shadowOnly.empty();
            for (std::size_t index = 0; index < shadowOnly.size(); ++index) {
                const auto faces =
                    offscreenMasks.empty() ? shadows->AllFaces() : offscreenMasks[index];
                if (!faces) {
                    continue;
                }
                if (useFaceMasks) {
                    shadows->caster_faces_.push_back(faces);
                }
                shadows->casters_.push_back(draws.size());
                draws.push_back(std::move(shadowOnly[index]));
            }
            shadows->standalone_first_ = end;
            shadows->standalone_count_ = draws.size() - end;
        }
    }
    if (shadows) {
        if (!hasAuthoredCasters) {
            shadows.reset();
        } else {
            // Even an empty culled atlas is cleared and sampled with the authored bias settings.
            const auto extent         = shadows->Extent();
            shadows->uniforms_.atlas_ = {
                static_cast<float>(extent.width_ / shadows->tile_size_),
                1.0f / static_cast<float>(extent.width_),
                1.0f / static_cast<float>(extent.height_),
                static_cast<float>(shadows->tile_size_)};
            PackShadowSampleBounds(draws, *shadows);
        }
    }
    bindVisibility();
    const auto allDraws = std::span{draws}.subspan(first);
    // All placements in the one-group case share the same clipping and coverage controls.
    const auto coverage = orderedBatch && allDraws.size() == count ? allDraws.first(1) : allDraws;
    if (scene.local_clipping_enabled_ || std::ranges::any_of(coverage, &Draw::HasRasterCoverage)) {
        PackRasterMaterials(
            allDraws,
            viewProjection,
            targetSize,
            shadows.get(),
            clipping,
            first,
            scene.local_clipping_enabled_);
    }
    return {count + std::size_t(background != nullptr), transmissionStart};
}

/**
 * @brief Build an XY scale and translation matrix while retaining the Z coordinate.
 * @param left Horizontal origin of the rectangle.
 * @param top Vertical origin of the rectangle.
 * @param scaleX Horizontal scale of the rectangle.
 * @param scaleY Vertical scale of the rectangle.
 * @return Transform mapping the rectangle into the destination coordinates.
 */
Matrix RectangleMatrix(float left, float top, float scaleX, float scaleY) noexcept {
    // Start with identity to preserve clip-space depth and the homogeneous coordinate.
    Matrix transform{1.0f};
    transform[0][0] = scaleX;
    transform[1][1] = scaleY;
    transform[3]    = {left, top, 0.0f, 1.0f};
    return transform;
}

}  // namespace XOS::Nerion::Detail

namespace XOS::Nerion {

/**
 * @brief Traverse visible meshes under root and bound their transformed base vertices.
 * @param root Root of the scene or view tree to traverse.
 * @return Empty for a subtree without visible geometry.
 */
std::optional<SceneBounds> SceneBounds::From(const Object3D& root) {
    return From(root, nullptr);
}

/**
 * @brief Measure visible base geometry while ignoring an optional helper subtree.
 * @param root Node to traverse, including the transforms of its ancestors.
 * @param excluded Optional subtree excluded before its children enter the work list.
 * @return World bounds or no value if every drawable is hidden or excluded.
 */
std::optional<SceneBounds> SceneBounds::From(const Object3D& root, const Object3D* excluded) {
    // Start from the actual parent transform so the result is in world space.
    const auto*                                             parent = root.Parent();
    std::vector<std::pair<const Object3D*, Detail::Matrix>> pending{
        {&root, parent ? Detail::WorldTransform(*parent) : Detail::Matrix{1}}
    };
    constexpr float infinity = std::numeric_limits<float>::infinity();
    glm::vec3       minimum{infinity};
    glm::vec3       maximum{-infinity};
    // Carry the accumulated parent matrix with each queued node so bounds include inherited
    // transforms.
    while (!pending.empty()) {
        const auto [node, parentMatrix] = pending.back();
        pending.pop_back();
        if (node == excluded || !node->visible_) {
            continue;
        }
        const auto world  = parentMatrix * Detail::LocalTransform(*node);
        const auto extend = [&](Vec3 local) {
            const glm::vec3 point{
                world * glm::vec4{local.x_, local.y_, local.z_, 1}
            };
            minimum = glm::min(minimum, point);
            maximum = glm::max(maximum, point);
        };
        const auto extendInstances = [&](const InstancedMesh* instanced) {
            // Transform the local bound rather than visiting every vertex of each placement.
            const auto& bounds = instanced->GetGeometry()->LocalBounds();
            if (bounds) {
                const auto& lo    = bounds->minimum_;
                const auto& hi    = bounds->maximum_;
                const auto  begin = glm::vec3{lo.x_, lo.y_, lo.z_};
                const auto  end   = glm::vec3{hi.x_, hi.y_, hi.z_};
                const auto  half  = (end - begin) * 0.5f;
                for (const auto& instance : instanced->Instances()) {
                    const auto      model = world * glm::make_mat4(instance.matrix_.data());
                    const glm::vec3 center{
                        model * glm::vec4{begin + half, 1}
                    };
                    const auto extent = glm::abs(glm::vec3{model[0]}) * half.x +
                                        glm::abs(glm::vec3{model[1]}) * half.y +
                                        glm::abs(glm::vec3{model[2]}) * half.z;
                    minimum = glm::min(minimum, center - extent);
                    maximum = glm::max(maximum, center + extent);
                }
            }
        };
        if (const auto* instanced = dynamic_cast<const InstancedMesh*>(node)) {
            extendInstances(instanced);
        } else if (const auto* batch = dynamic_cast<const BatchedMesh*>(node)) {
            batch->ForEachGroup([&](const InstancedMesh& mesh, auto) { extendInstances(&mesh); });
        } else if (const auto* mesh = dynamic_cast<const Mesh*>(node)) {
            for (const auto& vertex : mesh->GetGeometry()->Vertices()) {
                extend(vertex.position_);
            }
        } else if (const auto* line = dynamic_cast<const Line*>(node)) {
            for (const auto& vertex : line->GetGeometry()->Vertices()) {
                extend(vertex.position_);
            }
        } else if (const auto* wide = dynamic_cast<const Line2*>(node)) {
            for (const auto& segment : wide->GetGeometry()->WideLineSegments()) {
                extend(segment.start_);
                extend(segment.end_);
            }
        } else if (const auto* sprite = dynamic_cast<const Sprite*>(node)) {
            if (sprite->material_.size_attenuation_) {
                // The camera can rotate any corner around the anchor, so bound the full radius.
                const auto  size   = Detail::SpriteWorldScale(world);
                const auto& anchor = sprite->center_;
                const auto  edge   = glm::max(
                    glm::abs(glm::vec2{anchor.x_, anchor.y_}),
                    glm::abs(glm::vec2{1 - anchor.x_, 1 - anchor.y_}));
                const float radius = glm::length(edge * size);
                if (std::isfinite(radius)) {
                    const glm::vec3 center{world[3]};
                    minimum = glm::min(minimum, center - glm::vec3{radius});
                    maximum = glm::max(maximum, center + glm::vec3{radius});
                }
            } else {
                // This sprite's real size depends on the viewing camera. Bound its anchor.
                extend({});
            }
        } else if (const auto* gaussians = dynamic_cast<const GaussianSplats*>(node)) {
            // A bounding sphere around each ellipsoid stays conservative under object rotation.
            for (const auto& splat : gaussians->Splats()) {
                const float radius =
                    3 * std::max({splat.scale_.x_, splat.scale_.y_, splat.scale_.z_});
                const auto& p = splat.position_;
                for (const float x : {-radius, radius}) {
                    for (const float y : {-radius, radius}) {
                        for (const float z : {-radius, radius}) {
                            extend({p.x_ + x, p.y_ + y, p.z_ + z});
                        }
                    }
                }
            }
        } else if (const auto* cloud = dynamic_cast<const Points*>(node)) {
            // World bounds describe the point centers; sprite size is in camera pixels.
            for (const auto& point : cloud->GetGeometry()->PointVertices()) {
                extend(point.position_);
            }
        }
        for (const auto& child : node->Children()) {
            pending.emplace_back(child.get(), world);
        }
    }
    if (minimum.x == infinity) {
        return std::nullopt;
    }
    return SceneBounds{
        {minimum.x, minimum.y, minimum.z},
        {maximum.x, maximum.y, maximum.z}
    };
}

}  // namespace XOS::Nerion
