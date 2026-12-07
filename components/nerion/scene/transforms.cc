/**
 * @file transforms.cc
 * @brief Builds scene draw transforms and batches large projection workloads.
 */

#include "transforms.h"
#include "../adapter/morph-deltas.h"
#include "../core/parallel-work.h"
#include "../renderable/gaussian-splats.h"
#include "../renderable/gaussian-projection-cache.h"
#include "../renderable/instanced-mesh.h"
#include "../renderable/line.h"
#include "../renderable/line-2.h"
#include "../renderable/points.h"
#include "../renderable/reflector.h"
#include "../renderable/sprite.h"
#include "light/ambient.h"
#include "light/directional.h"
#include "light/hemisphere.h"
#include "group.h"
#include "lod-history.h"
#include "lod.h"
#include "mesh.h"
#include "object-transform.h"
#include "scene-bounds.h"
#include "wide-line-culling.h"
#include "camera/frustum.h"
#include "camera/reflected.h"
#include "light/point.h"
#include "light/probe.h"
#include "light/spot.h"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Encode fog for a perspective or parallel projection with zero-to-one clip depth.
 * @param scene Scene that owns the optional fog configuration.
 * @param parallel Whether the projection uses orthographic rays.
 * @param projection Projective mapping from view coordinates to the raster target.
 * @param targetSize Physical viewport size.
 * @return Packed color, falloff, and depth reconstruction.
 */
FogUniforms PackSceneFog(
    const Scene& scene, bool parallel, const Matrix& projection, PixelSize targetSize) {
    FogUniforms result;
    if (const auto* linear = std::get_if<Fog>(&scene.fog_);
        linear && std::isfinite(linear->near_) && std::isfinite(linear->far_) &&
        linear->far_ > linear->near_) {
        const auto& color = linear->color_;
        result.color_ = {color.r_, color.g_, color.b_, 1};
        result.range_ = {linear->near_, linear->far_, 0, 0};
    } else if (const auto* exponential = std::get_if<FogExp2>(&scene.fog_);
               exponential && std::isfinite(exponential->density_) && exponential->density_ > 0) {
        const auto& color = exponential->color_;
        result.color_ = {color.r_, color.g_, color.b_, 2};
        result.range_.z = exponential->density_;
    }
    if (parallel && result.color_.w > 0 && targetSize.width_ > 0 && targetSize.height_ > 0) {
        // Inverse z of an affine projection also handles the oblique near plane of a mirror.
        const Matrix inverse = glm::inverse(projection);
        const glm::vec4 row{-inverse[0][2], -inverse[1][2], -inverse[2][2], -inverse[3][2]};
        result.depth_ = {2 * row.x / targetSize.width_, -2 * row.y / targetSize.height_,
                         row.z, row.w - row.x + row.y};
        result.range_.w = static_cast<float>(targetSize.height_);
    }
    return result;
}

/**
 * @brief Initial parent transform when entering a scene tree.
 */
constexpr Matrix identity{1.0f};

/**
 * @brief Build local joint matrices so the common mesh model transform can be applied on the GPU.
 * @param skin Skin binding used to compute joint transforms.
 * @param model Model transform used to express results in the required coordinate space.
 * @return Joint deformation matrices in the skin’s joint order.
 */
std::vector<Matrix> JointPalette(const Skin& skin, const Matrix& model) {
    if (skin.joints_.size() != skin.inverse_bind_.size() || skin.joints_.size() > Skin::capacity_) {
        throw std::invalid_argument("Invalid joint palette");
    }
    const Matrix        inverseModel = glm::inverse(model);
    std::vector<Matrix> palette;
    palette.reserve(skin.joints_.size());
    for (std::size_t i = 0; i < skin.joints_.size(); ++i) {
        const auto joint = skin.joints_[i].lock();
        if (!joint) {
            throw std::invalid_argument("A skin refers to a joint outside its retained scene");
        }
        palette.push_back(
            inverseModel * WorldTransform(*joint) * glm::make_mat4(skin.inverse_bind_[i].data()));
    }
    return palette;
}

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
    SceneLighting& lighting, glm::vec4 placement, Color tint, float intensity, float decay = 2) {
    // The last component of the view's camera vector stores the current light count.
    const auto index = static_cast<unsigned>(lighting.camera_.w);
    if (index == SceneLighting::capacity_) {
        throw std::length_error("A view supports up to 64 punctual lights");
    }
    lighting.lights_[index] = placement;
    lighting.energy_[index] = glm::vec4{tint.r_, tint.g_, tint.b_, 0} * intensity;
    lighting.light_decay_[index / 4][index % 4] = std::isfinite(decay) ? decay : 2.0f;
    ++lighting.camera_.w;
    return index;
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
    const auto first      = AddShadow(plan, index, light.shadow_, std::size(directions));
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
    const auto term = [&](std::size_t index, float weight) {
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
 */
void CollectLight(
    const Object3D& node,
    const Matrix& parent,
    const Matrix& world,
    SceneLighting& lighting,
    ShadowPlan* shadows) {
    // A light with no emitted energy can still supply a mask to a shadow-only receiver.
    const bool casts = shadows && node.cast_shadow_;
    if (const auto* light = dynamic_cast<const DirectionalLight*>(&node)) {
        // Position and target are both relative to the light's parent node.
        const glm::vec4 target{light->target_.x_, light->target_.y_, light->target_.z_, 1};
        const glm::vec3 towardLight   = glm::vec3(world[3] - parent * target);
        const float     squaredLength = glm::dot(towardLight, towardLight);
        if ((light->intensity_ > 0 || (casts && light->intensity_ == 0)) &&
            squaredLength > 0 && std::isfinite(squaredLength)) {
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
        if ((light->intensity_ > 0 || (casts && light->intensity_ == 0)) &&
            squaredLength > 0 && std::isfinite(squaredLength) && light->angle_ > 0) {
            const auto      direction = glm::normalize(aim);
            const auto      angle     = std::min(light->angle_, glm::radians(89.99f));
            const glm::vec3 origin{world[3]};
            const auto      index = AddLight(
                lighting,
                {origin, std::max(0.0f, light->distance_)},
                light->color_,
                light->intensity_,
                light->decay_);
            lighting.cones_[index] = {direction, std::cos(angle)};
            lighting.energy_[index].w =
                std::cos(angle * (1.0f - std::clamp(light->penumbra_, 0.0f, 1.0f)));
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
 * @brief Test rigid camera culling without affecting contributors to shadow or indirect lighting.
 * @param mesh Candidate visible mesh whose local triangle bound may be used.
 * @param world Transform including ancestor transforms.
 * @param frustum Camera clip planes, or null when lighting requires offscreen geometry.
 * @param shadows Whether the scene may retain the mesh for light-space rendering.
 * @return True only if the triangle draw can be omitted from this frame.
 */
bool OutsideCamera(
    const Mesh&          mesh,
    const Matrix&        world,
    const CameraFrustum* frustum,
    bool                 shadows) noexcept {
    if (!frustum || !mesh.frustum_culled_ || (shadows && mesh.cast_shadow_) || mesh.skin_ ||
        mesh.GetMorphWeights()) {
        return false;
    }
    const auto& bounds  = mesh.GetGeometry()->LocalBounds();
    const auto* surface = mesh.material_.Surface();
    // Vertex displacement can move triangles beyond the immutable bounds.
    return bounds && (!surface || !surface->displacement_map_) && frustum->Excludes(*bounds, world);
}

/**
 * @brief Resolve the positive sprite dimensions after inherited transforms.
 * @param world Composed transform of the scene node.
 * @return Lengths of the local horizontal and vertical axes in world units.
 */
glm::vec2 SpriteWorldScale(const Matrix& world) noexcept {
    return {glm::length(glm::vec3{world[0]}), glm::length(glm::vec3{world[1]})};
}

/**
 * @brief Orient the shared unit rectangle to the current camera without rotating the Sprite node.
 * @param sprite Node supplying the anchor, rotation and attenuation.
 * @param world Composed transform containing the inherited origin and dimensions.
 * @param view World-to-camera transform for the current color or coverage pass.
 * @param orthographic Whether the projection already has depth-independent size.
 * @return Render model, or empty when the sprite has no finite coverage.
 */
std::optional<Matrix> SpriteModel(
    const Sprite& sprite, const Matrix& world, const Matrix& view, bool orthographic) noexcept {
    auto scale = SpriteWorldScale(world);
    if (!orthographic && !sprite.material_.size_attenuation_) {
        // Cancel the division by eye depth. Each vertex of the billboard shares that depth.
        scale *= -(view * world[3]).z;
    }
    const auto& anchor = sprite.center_;
    const float angle = sprite.material_.rotation_;
    if (!(scale.x > 0 && scale.y > 0) || !std::isfinite(scale.x) || !std::isfinite(scale.y) ||
        !std::isfinite(anchor.x_) || !std::isfinite(anchor.y_) || !std::isfinite(angle)) {
        return std::nullopt;
    }

    // The rows of a rigid view matrix are the camera's world axes.
    const glm::vec3 right{view[0][0], view[1][0], view[2][0]};
    const glm::vec3 up{view[0][1], view[1][1], view[2][1]};
    const glm::vec3 facing{view[0][2], view[1][2], view[2][2]};
    const float cosine = std::cos(angle);
    const float sine   = std::sin(angle);
    const auto  xAxis  = (cosine * right + sine * up) * scale.x;
    const auto  yAxis  = (cosine * up - sine * right) * scale.y;
    const auto  center = glm::vec3{world[3]} + (0.5f - anchor.x_) * xAxis +
                         (0.5f - anchor.y_) * yAxis;
    return Matrix{glm::vec4{xAxis, 0}, glm::vec4{yAxis, 0}, glm::vec4{facing, 0},
                  glm::vec4{center, 1}};
}

/**
 * @brief Traverse visible nodes parent-first to capture transforms, meshes, and lights.
 * @param node Scene or imported asset node being processed.
 * @param parent Parent node or asset element containing this object.
 * @param parentOpacity Product of all ancestor opacity factors.
 * @param camera Camera choosing layers and distance-ordered subtrees.
 * @param previousLods Accepted selections from the same retained View.
 * @param nextLods Selection history staged by this traversal.
 * @param draws Recorded draw commands to process.
 * @param lighting Lighting inputs used for the current pass.
 * @param shadows Shadow resources or configuration for the scene.
 * @param frustum Conservative camera culling planes, when offscreen geometry can be skipped.
 * @param lineCulling Conservative lateral coverage of thick screen-space strokes.
 * @param targetSize Full physical raster extent for projecting Gaussian covariance.
 * @param groupOrder Priority inherited from the closest Group on one of the camera's layers.
 * @param coverageOnly Whether to collect drawable silhouettes independently of opacity.
 * @param reflected Whether to exclude mirror surfaces from a planar capture.
 * @param selectedLevel Whether a multi-level LOD selected this subtree's root for the camera.
 */
void Collect(
    const Object3D&        node,
    const Matrix&          parent,
    float                  parentOpacity,
    const Camera&          camera,
    const LodHistory&      previousLods,
    LodHistory&            nextLods,
    std::vector<Draw>&     draws,
    SceneLighting&         lighting,
    ShadowPlan*            shadows,
    const CameraFrustum*   frustum,
    const WideLineCulling& lineCulling,
    PixelSize              targetSize,
    float                  groupOrder,
    bool                   coverageOnly,
    bool                   reflected,
    bool                   selectedLevel = false) {
    if (!node.visible_ && !selectedLevel) {
        return;
    }
    const bool match = node.layers_.Test(camera.layers_);
    if (!match && node.Children().empty()) {
        return;
    }
    const float order = std::isnan(node.render_order_) ? 0.0f : node.render_order_;
    const auto firstDraw = draws.size();
    // Resolve the transform and opacity for children once, including non-mesh group nodes.
    const Matrix world       = parent * LocalTransform(node);
    const float  nodeOpacity = parentOpacity * node.Opacity();
    if (const auto* mesh = dynamic_cast<const Mesh*>(&node); mesh && match) {
        const auto* mirror = dynamic_cast<const Reflector*>(mesh);
        const float opacity = nodeOpacity * mesh->material_.Opacity();
        // A fully faded mesh contributes neither fragments nor shadow depth. Its children still
        // use the node's transform and are collected below.
        if ((!reflected || !mirror) && (coverageOnly || opacity > 0.0f)) {
            const bool  depthMirror = mirror && mirror->Options().depth_fade_.has_value();
            const auto& weights     = mesh->GetMorphWeights();
            const auto append = [&](const Matrix& model, Vec3 tint, std::size_t instanceGroup) {
                // Each placement has its own bound and blend depth. Shadow and offscreen GI
                // consumers retain the same geometry as they do for ordinary mesh nodes.
                if (OutsideCamera(*mesh, model, frustum, shadows != nullptr)) {
                    return;
                }
                // Skin in the owning node's local space, then apply the placement transform.
                draws.push_back(
                    {mesh->GetGeometry(),
                     mesh->material_,
                     model,
                     model,
                     mesh->skin_ && !depthMirror ? JointPalette(*mesh->skin_, world)
                                                 : std::vector<Matrix>{},
                     weights && !depthMirror ? ActiveMorphs(*mesh->GetGeometry(), *weights)
                                             : std::vector<glm::uvec4>{},
                     mesh->cast_shadow_,
                     mesh->receive_shadow_});
                auto& draw = draws.back();
                draw.material_.opacity_  = opacity;
                draw.material_.color_.r_ *= tint.x_;
                draw.material_.color_.g_ *= tint.y_;
                draw.material_.color_.b_ *= tint.z_;
                draw.object_              = mesh;
                draw.instance_group_      = instanceGroup;
                draw.reflector_           = mirror;
                if (mirror) {
                    // Projective reflectors retain their original plane and coverage policy.
                    const bool transparent = mesh->material_.Transparent() || depthMirror;
                    draw.material_ = MeshBasicMaterial{{0, 0, 0, 1}};
                    draw.material_.opacity_ = opacity;
                    draw.material_.transparent_ = transparent;
                    draw.material_.blending_ = mesh->material_.blending_;
                    draw.material_.custom_blend_ = mesh->material_.custom_blend_;
                    draw.material_.depth_test_ = mesh->material_.depth_test_;
                    draw.material_.depth_func_ = mesh->material_.depth_func_;
                    draw.material_.depth_write_override_ = mesh->material_.depth_write_override_;
                    draw.material_.color_write_ = mesh->material_.color_write_;
                    draw.material_.polygon_offset_ = mesh->material_.polygon_offset_;
                    draw.material_.polygon_offset_factor_ = mesh->material_.polygon_offset_factor_;
                    draw.material_.polygon_offset_units_ = mesh->material_.polygon_offset_units_;
                    draw.material_.side_ = mesh->material_.side_;
                    draw.material_.shadow_side_ = mesh->material_.shadow_side_;
                    draw.material_.force_single_pass_ = mesh->material_.force_single_pass_;
                }
            };
            if (const auto* instanced = dynamic_cast<const InstancedMesh*>(mesh)) {
                // Each collection has its own material snapshot, including other views of this mesh.
                const auto group = draws.size() + 1;
                for (const auto& instance : instanced->Instances()) {
                    append(world * glm::make_mat4(instance.matrix_.data()), instance.color_, group);
                }
            } else {
                append(world, {1, 1, 1}, 0);
            }
        }
    } else if (const auto* cloud = dynamic_cast<const GaussianSplats*>(&node); cloud && match) {
        if (!coverageOnly && nodeOpacity > 0) {
            auto geometry = GaussianProjectionCache::Project(*cloud, lighting.world_to_clip_ * world,
                                                            lighting.world_to_view_ * world, targetSize);
            if (geometry) {
                MeshMaterial material{MeshBasicMaterial{}};
                material.transparent_ = true;
                material.opacity_ = nodeOpacity;
                draws.push_back({std::move(geometry), std::move(material), world, world});
                draws.back().object_ = cloud;
            }
        }
    } else if (const auto* sprite = dynamic_cast<const Sprite*>(&node); sprite && match) {
        MeshMaterial material{sprite->material_};
        material.opacity_ = material.Opacity() * nodeOpacity;
        material.wireframe_ = false;
        if (coverageOnly || material.opacity_ > 0.0f) {
            // All sprites share one indexed quad. The model carries the camera-specific placement.
            static const auto quad = Geometry::Plane(1, 1);
            const auto model = SpriteModel(*sprite, world, lighting.world_to_view_,
                                           camera.IsOrthographic());
            if (model && (!frustum || !sprite->frustum_culled_ ||
                          !frustum->Excludes(*quad->LocalBounds(), *model))) {
                draws.push_back({quad, std::move(material), *model, *model});
                draws.back().object_ = sprite;
                // Anchor shifts only change the quad's position in the camera plane.
                draws.back().sort_depth_ = -(lighting.world_to_view_ * world[3]).z;
            }
        }
    } else if (const auto* wide = dynamic_cast<const Line2*>(&node); wide && match) {
        const auto& style = wide->material_;
        MeshMaterial material{style.color_, nullptr};
        material.fog_        = style.fog_;
        material.depth_test_ = style.depth_test_;
        material.depth_func_ = style.depth_func_;
        material.color_write_ = style.color_write_;
        material.polygon_offset_        = style.polygon_offset_;
        material.polygon_offset_factor_ = style.polygon_offset_factor_;
        material.polygon_offset_units_  = style.polygon_offset_units_;
        material.opacity_    = style.opacity_;
        material.opacity_    = material.Opacity() * nodeOpacity;
        // Fractional edge coverage needs the color of opaque objects behind the stroke.
        material.transparent_ = style.transparent_ || style.antialias_;
        material.blending_    = style.blending_;
        material.custom_blend_ = style.custom_blend_;
        if ((coverageOnly || material.opacity_ > 0) && style.width_ > 0 &&
            std::isfinite(style.width_)) {
            // A zero-length period cannot be reduced modulo the cumulative path distance.
            if (style.dashed_ &&
                (!(style.dash_size_ > 0) || !(style.gap_size_ >= 0) ||
                 !std::isfinite(style.dash_size_ + style.gap_size_) ||
                 !std::isfinite(style.dash_scale_) || !std::isfinite(style.dash_offset_))) {
                throw std::invalid_argument("Invalid wide line dash pattern");
            }
            const auto& geometry = wide->GetGeometry();
            // Screen-space expansion is bounded in pixels. World widths keep the full draw
            // because the shader expands them in eye space before projection.
            auto ranges = wide->frustum_culled_ && !style.world_units_
                ? lineCulling.Select(*geometry, lighting.world_to_clip_ * world, style.width_)
                : std::nullopt;
            if (!ranges || !ranges->empty()) {
                draws.push_back({geometry, std::move(material), world, world});
                draws.back().wide_line_ = style;
                if (ranges) {
                    draws.back().wide_line_ranges_ = std::move(*ranges);
                }
            }
        }
    } else if (const auto* line = dynamic_cast<const Line*>(&node); line && match) {
        MeshMaterial material{line->material_};
        material.opacity_             = material.Opacity() * nodeOpacity;
        material.unlit_.double_sided_ = true;
        // Native lines use the same color, texture and deformation data as an unlit mesh.
        if (coverageOnly || material.opacity_ > 0) {
            const auto& geometry = line->GetGeometry();
            const auto& weights  = line->GetMorphWeights();
            draws.push_back(
                {geometry,
                 std::move(material),
                 world,
                 world,
                 {},
                 weights ? ActiveMorphs(*geometry, *weights) : std::vector<glm::uvec4>{}});
            draws.back().cast_shadow_      = line->cast_shadow_;
            draws.back().line_depth_write_ = line->depth_write_;
        }
    } else if (const auto* points = dynamic_cast<const Points*>(&node); points && match) {
        const auto& authored = points->material_;
        MeshMaterial material{authored.color_, authored.map_};
        material.fog_         = authored.fog_;
        material.depth_test_  = authored.depth_test_;
        material.depth_func_  = authored.depth_func_;
        material.color_write_ = authored.color_write_;
        material.opacity_     = authored.opacity_;
        material.transparent_ = authored.transparent_;
        material.blending_    = authored.blending_;
        material.custom_blend_ = authored.custom_blend_;
        material.opacity_ = material.Opacity() * nodeOpacity;
        // A cloud is one sortable draw. Point instances preserve their input order within it.
        if ((coverageOnly || material.opacity_ > 0) && authored.size_ > 0 &&
            std::isfinite(authored.size_)) {
            draws.push_back({points->GetGeometry(), std::move(material), world, world});
            // Only copy small active weight records. The point and delta streams stay on the GPU.
            if (const auto& weights = points->GetMorphWeights()) {
                draws.back().morph_ = ActiveMorphs(*points->GetGeometry(), *weights);
            }
            draws.back().points_ = {
                authored.size_,
                std::clamp(authored.alpha_test_, 0.0f, 1.0f),
                authored.size_attenuation_,
                authored.vertex_colors_,
                authored.depth_write_,
                false,
                authored.alpha_map_};
        }
    } else if (const auto* lod = dynamic_cast<const LOD*>(&node); lod && !lod->Levels().empty()) {
        // Use the same selected subtree for color, transmission, deformations and shadow casters.
        const auto& levels = lod->Levels();
        const auto& position = world[3];
        const auto& eye = lighting.camera_;
        const auto* selected = nextLods.Select(
            *lod, {position.x, position.y, position.z}, camera, {eye.x, eye.y, eye.z}, match,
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
                    previousLods,
                    nextLods,
                    draws,
                    lighting,
                    shadows,
                    frustum,
                    lineCulling,
                    targetSize,
                    groupOrder,
                    coverageOnly,
                    reflected,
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
                            previousLods,
                            nextLods,
                            draws,
                            lighting,
                            shadows,
                            frustum,
                            lineCulling,
                            targetSize,
                            groupOrder,
                            coverageOnly,
                            reflected,
                            active && managedVisibility);
                    }
                }
            }
            return;
        }
    } else if (match && dynamic_cast<const Group*>(&node)) {
        groupOrder = order;
    } else if (match && !coverageOnly) {
        CollectLight(node, parent, world, lighting, shadows);
    }
    // Every placement recorded for this node shares its authored priority and ID.
    for (auto index = firstDraw; index < draws.size(); ++index) {
        auto& draw = draws[index];
        draw.group_order_ = groupOrder;
        draw.render_order_ = order;
        draw.sort_id_ = node.Id();
    }
    // A parent's layer decides its own contribution. Its children are tested independently.
    for (const auto& child : node.Children()) {
        Collect(
            *child,
            world,
            nodeOpacity,
            camera,
            previousLods,
            nextLods,
            draws,
            lighting,
            shadows,
            frustum,
            lineCulling,
            targetSize,
            groupOrder,
            coverageOnly,
            reflected);
    }
}

/**
 * @brief Compare the authored priorities shared by the three material queues.
 * @param left Candidate draw.
 * @param right Candidate drawn after left when the result is true.
 * @return True for a lower group priority, or a lower object priority within that group.
 */
bool LowerPriority(const Draw& left, const Draw& right) noexcept {
    return left.group_order_ != right.group_order_ ? left.group_order_ < right.group_order_
                                                   : left.render_order_ < right.render_order_;
}

/**
 * @brief Order beauty draws and return the relative start of the opaque backdrop consumer.
 * @param draws Mutable draw suffix for the current camera pass.
 * @return Offset of the first transmissive draw, or empty when there is no backdrop consumer.
 */
std::optional<std::size_t> OrderDraws(std::span<Draw> draws) {
    const auto opaque = [](const Draw& draw) {
        return !draw.material_.Transparent() && !draw.material_.Transmissive();
    };
    auto glass = std::ranges::find_if_not(draws, opaque);
    if (glass != draws.end()) {
        // Leave the existing opaque prefix alone and move later opaque packets to its end.
        glass = std::stable_partition(glass, draws.end(), opaque);
    }
    if (!std::is_sorted(draws.begin(), glass, LowerPriority)) {
        // Equal priorities keep the scene's opaque order, including consecutive instance batches.
        std::stable_sort(draws.begin(), glass, LowerPriority);
    }
    if (glass == draws.end()) {
        return std::nullopt;
    }

    // Transmission takes precedence over blended coverage and always samples the opaque prefix.
    const auto blended = std::stable_partition(glass, draws.end(), [](const Draw& draw) {
        return draw.material_.Transmissive();
    });
    const auto farFirst = [](const Draw& left, const Draw& right) {
        if (left.group_order_ != right.group_order_ || left.render_order_ != right.render_order_) {
            return LowerPriority(left, right);
        }
        if (left.sort_depth_ != right.sort_depth_) {
            return left.sort_depth_ > right.sort_depth_;
        }
        return left.sort_id_ < right.sort_id_;
    };
    std::stable_sort(glass, blended, farFirst);
    std::stable_sort(blended, draws.end(), farFirst);
    return glass != blended ? std::optional{static_cast<std::size_t>(glass - draws.begin())}
                             : std::nullopt;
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
 * @param previousLods Last accepted selections of this View.
 * @param nextLods New selections staged with the current image.
 * @param coverageOnly Collect all visible silhouettes with no lights, shadows or blend sort.
 * @return Start of the transmissive draw range, or no value when the scene has no transmission.
 */
std::optional<std::size_t> AppendSceneDraws(
    const Scene&                 scene,
    const XOS::Nerion::Camera&           camera,
    float                        aspect,
    ClipScale                    viewport,
    PixelSize                    raster,
    PixelSize                    targetSize,
    bool                         preserveOffscreen,
    float                        pixelRatio,
    std::vector<Draw>&           draws,
    SceneLighting&               lighting,
    std::unique_ptr<ShadowPlan>& shadows,
    const LodHistory&            previousLods,
    LodHistory&                  nextLods,
    bool                         coverageOnly) {
    // Start of this scene's independent draw range.
    const auto first = draws.size();
    if (!coverageOnly && scene.environment_) {
        lighting.environment_ = {
            std::max(0.0f, scene.environment_intensity_),
            std::cos(scene.environment_rotation_),
            std::sin(scene.environment_rotation_),
            0};
    }
    auto shadowPlan = !coverageOnly && scene.shadows_enabled_ ? std::make_unique<ShadowPlan>() : nullptr;
    if (scene.Children().empty() || !scene.visible_) {
        return std::nullopt;
    }
    // Viewport-adjusted projection shared by this entire draw range.
    const Matrix viewportAdjust = RectangleMatrix(
        viewport.offset_x_, viewport.offset_y_, viewport.scale_x_, viewport.scale_y_);
    const Matrix projection = CameraProjection(camera, aspect, lighting);
    const auto* reflected = dynamic_cast<const ReflectedCamera*>(&camera);
    const auto rasterProjection = reflected ? reflected->ClipProjection(projection, lighting.world_to_view_)
                                            : projection;
    const Matrix viewProjection = viewportAdjust * (rasterProjection * lighting.world_to_view_);
    lighting.world_to_clip_     = viewProjection;
    if (!coverageOnly) {
        lighting.fog_ = PackSceneFog(
            scene, camera.IsOrthographic(), viewportAdjust * rasterProjection, targetSize);
    }
    const CameraFrustum frustum{viewProjection, raster};
    // A sampled pass can rasterize into a smaller scratch target. Bound each axis by the
    // smaller extent so these retained instance ranges stay valid for every sample.
    const WideLineCulling lineCulling{
        {std::min(raster.width_, targetSize.width_), std::min(raster.height_, targetSize.height_)},
        pixelRatio};
    Collect(
        scene,
        identity,
        1.0f,
        camera,
        previousLods,
        nextLods,
        draws,
        lighting,
        shadowPlan.get(),
        preserveOffscreen ? nullptr : &frustum,
        lineCulling,
        targetSize,
        0.0f,
        coverageOnly,
        reflected != nullptr);
    if (first == draws.size()) {
        return std::nullopt;
    }
    // These coefficients reconstruct camera-space positions from endpoints that already carry clip
    // W. For orthographic projection the common eye-space translation cancels from line distances.
    lighting.line_projection_ = {
        viewport.scale_x_ * projection[0][0],
        viewport.scale_y_ * projection[1][1],
        camera.IsOrthographic() ? 1.0f / projection[2][2]
                                : viewport.offset_x_ - viewport.scale_x_ * projection[2][0],
        viewport.offset_y_ - viewport.scale_y_ * projection[2][1]};
    // Update a disjoint range so oneTBB tasks can write directly into the output.
    const auto& view = lighting.world_to_view_;
    const glm::vec4 eyeZ{view[0][2], view[1][2], view[2][2], view[3][2]};
    const auto apply = [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            auto& item = draws[i];
            item.transform_ = viewProjection * item.transform_;
            if (!coverageOnly && (item.material_.Transparent() || item.material_.Transmissive())) {
                if (!item.material_.SpriteSettings()) {
                    // Eye depth also works for reflected cameras with an oblique projection.
                    const auto center = item.geometry_->SortCenter();
                    item.sort_depth_ = -glm::dot(eyeZ, item.model_ *
                        glm::vec4{center.x_, center.y_, center.z_, 1});
                }
                if (!std::isfinite(item.sort_depth_)) {
                    item.sort_depth_ = -std::numeric_limits<float>::infinity();
                }
            }
            if (!item.geometry_->PointVertices().empty()) {
                auto& style = item.points_;
                // Native points preserve one-pixel coverage without expanding a quad. Maps
                // with a single authored UV need no interpolated sprite coordinates.
                const bool spriteMap =
                    (item.material_.map_ || style.alpha_map_) && item.geometry_->PointUvs().empty();
                style.native_unit_ = style.size_ * pixelRatio <= 1 &&
                                     (!style.attenuate_ || camera.IsOrthographic()) && !spriteMap;
            }
        }
    };
    if (draws.size() - first < 256) {
        apply(first, draws.size());
    } else {
        ParallelForRanges(first, draws.size(), 128, apply);
    }
    // Every surviving fragment stamps the same coverage bit. There is no blend ordering.
    if (coverageOnly) {
        return std::nullopt;
    }

    // Alpha blending is ordered after all depth writers and remains stable at equivalent depths.
    const auto pass = std::span{draws}.subspan(first);
    if (shadowPlan && shadowPlan->faces_ != 0 && std::ranges::any_of(pass, [](const Draw& draw) {
            return draw.receive_shadow_ && draw.material_.ReceivesShadows();
        })) {
        if (!std::has_single_bit(scene.shadow_map_size_) || scene.shadow_map_size_ < 64 ||
            scene.shadow_map_size_ > 2048) {
            throw std::invalid_argument("Shadow map size must be a power of two from 64 to 2048");
        }
        shadowPlan->tile_size_ = static_cast<int>(scene.shadow_map_size_);
        // Collect caster indices after the color-order sort below.
        shadows = std::move(shadowPlan);
    }

    auto transmissionStart = OrderDraws(pass);
    if (transmissionStart) {
        *transmissionStart += first;
    }
    if (shadows) {
        // Collect caster indices after sorting, so the shadow atlas refers to the same packets and
        // deformation as the color pass.
        for (std::size_t index = first; index < draws.size(); ++index) {
            if (draws[index].cast_shadow_) {
                shadows->casters_.push_back(index);
            }
        }
        if (shadows->casters_.empty()) {
            shadows.reset();
        } else {
            const auto extent         = shadows->Extent();
            shadows->uniforms_.atlas_ = {
                static_cast<float>(extent.width_ / shadows->tile_size_),
                1.0f / static_cast<float>(extent.width_),
                1.0f / static_cast<float>(extent.height_),
                static_cast<float>(shadows->tile_size_)};
        }
    }
    return transmissionStart;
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
        if (!node->visible_) {
            continue;
        }
        const auto world = parentMatrix * Detail::LocalTransform(*node);
        const auto extend = [&](Vec3 local) {
            const glm::vec3 point{world * glm::vec4{local.x_, local.y_, local.z_, 1}};
            minimum = glm::min(minimum, point);
            maximum = glm::max(maximum, point);
        };
        if (const auto* instanced = dynamic_cast<const InstancedMesh*>(node)) {
            // Transform the local bound rather than visiting every vertex of each placement.
            const auto& bounds = instanced->GetGeometry()->LocalBounds();
            if (bounds) {
                const auto& lo   = bounds->minimum_;
                const auto& hi   = bounds->maximum_;
                const auto begin = glm::vec3{lo.x_, lo.y_, lo.z_};
                const auto end   = glm::vec3{hi.x_, hi.y_, hi.z_};
                const auto half  = (end - begin) * 0.5f;
                for (const auto& instance : instanced->Instances()) {
                    const auto model = world * glm::make_mat4(instance.matrix_.data());
                    const glm::vec3 center{model * glm::vec4{begin + half, 1}};
                    const auto extent = glm::abs(glm::vec3{model[0]}) * half.x +
                                        glm::abs(glm::vec3{model[1]}) * half.y +
                                        glm::abs(glm::vec3{model[2]}) * half.z;
                    minimum = glm::min(minimum, center - extent);
                    maximum = glm::max(maximum, center + extent);
                }
            }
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
                const auto size = Detail::SpriteWorldScale(world);
                const auto& anchor = sprite->center_;
                const auto edge = glm::max(glm::abs(glm::vec2{anchor.x_, anchor.y_}),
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
                const float radius = 3 * std::max({splat.scale_.x_, splat.scale_.y_, splat.scale_.z_});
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
