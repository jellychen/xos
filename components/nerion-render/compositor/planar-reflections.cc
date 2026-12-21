/**
 * @file planar-reflections.cc
 * @brief Raster a mirrored scene into GPU attachments read by depth-tested reflector meshes.
 */

#include "planar-reflections.h"
#include "../adapter/scene-raster.h"
#include "../adapter/frame.h"
#include "../renderable/reflector.h"
#include "../scene/camera/reflected.h"
#include "../scene/lod-history.h"
#include "../scene/transforms.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Describe one reflected view that is still live for the current SceneView draw.
 */
struct PlanarCapture {
    /**
     * @brief Oriented unit normal and signed plane offset in world space.
     */
    glm::vec4 plane_;

    /**
     * @brief Desired clip adjustment for the capture projection.
     */
    float bias_;

    /**
     * @brief Target reserved for this capture until the receiver draws have consumed it.
     */
    unsigned target_;

    /**
     * @brief Clip-to-world transform for a capture that preserved sampleable depth.
     */
    Matrix inverse_{};

    /**
     * @brief Reciprocal depth of the original perspective projection's background plane.
     */
    float inverse_far_{};
};

/**
 * @brief Reserve a compatible color and depth target for a new reflected view.
 * @param frame Current submission's native attachment table.
 * @param extent Requested resolved image dimensions.
 * @param samples Scene coverage sample count.
 * @param depth Whether the mirror shader needs the capture's depth attachment.
 * @param mirroredSamples Whether to mirror the four-sample grid along Y.
 * @param live Targets reserved by earlier reflectors in the same SceneView.
 * @return Reusable attachment index, safe to overwrite at this point in the pass list.
 */
unsigned AcquirePlanarTarget(
    Frame&                         frame,
    PixelSize                      extent,
    unsigned                       samples,
    bool                           depth,
    bool                           mirroredSamples,
    std::span<const PlanarCapture> live) {
    const auto found = std::ranges::find_if(frame.planar_scratch_, [&](unsigned index) {
        const auto& target = frame.targets_[index];
        return target.size_ == extent && target.samples_ == samples &&
               target.sample_depth_ == depth && target.mirrored_msaa_ == mirroredSamples &&
               std::ranges::find(live, index, &PlanarCapture::target_) == live.end();
    });
    if (found != frame.planar_scratch_.end()) {
        return *found;
    }
    const auto index = static_cast<unsigned>(frame.targets_.size());
    frame.targets_.push_back(
        {.size_          = extent,
         .image_         = {},
         .hdr_           = true,
         .sample_depth_  = depth,
         .samples_       = samples,
         .mirrored_msaa_ = mirroredSamples});
    frame.planar_scratch_.push_back(index);
    return index;
}

/**
 * @brief Bind a capture's color and optional plane-relative depth controls to one receiver.
 * @param frame Submission owning the draw and optional depth uniforms.
 * @param receiver Index of the draw to update after capture planning.
 * @param capture Completed or shared planar capture.
 * @param options Authored receiver tint and fade.
 * @param toEye Vector from the receiver origin to the main camera.
 */
void BindCapture(
    Frame&                  frame,
    std::size_t             receiver,
    const PlanarCapture&    capture,
    const ReflectorOptions& options,
    glm::vec3               toEye) {
    auto& item       = frame.draws_[receiver];
    item.reflection_ = capture.target_;
    // A reflected capture owns its final tint independently of the scene material snapshot.
    auto material   = item.Material();
    material.color_ = options.color_;
    item.material_  = std::move(material);
    if (const auto& fade = options.depth_fade_) {
        // The plane and homogeneous W rows recover height even with oblique near clipping.
        const auto  rows       = glm::transpose(capture.inverse_);
        const auto  facing     = glm::dot(glm::normalize(toEye), glm::vec3{capture.plane_});
        const float grazing    = std::clamp(1 - facing * facing, 0.0f, 1.0f);
        item.reflection_depth_ = static_cast<unsigned>(frame.planar_depth_.size());
        frame.planar_depth_.push_back(
            {rows * capture.plane_,
             rows[3],
             fade->distance_attenuation_ ? fade->max_distance_ : -fade->max_distance_,
             fade->opacity_ * (fade->fresnel_ ? grazing : 1),
             capture.inverse_far_});
    }
}

}  // namespace

/**
 * @brief Record mirror dependencies before recording their consumer.
 * @param frame Recorder that owns all attachment indices and appended draw packets.
 * @param scene Source scene, traversed anew from the reflected camera.
 * @param camera Source View's camera used to compute the reflected pose.
 * @param draw Main opaque and transparent draw ranges and clear color.
 * @param aspect Original View projection aspect.
 * @param viewport Original clip mapping from logical View to its raster extent.
 */
static void RecordReflections(
    Frame&                      frame,
    const Scene&                scene,
    const Camera&               camera,
    const DrawPass&             draw,
    float                       aspect,
    ClipScale                   viewport,
    std::vector<PlanarCapture>& live,
    bool                        nested) {
    // The mirror camera flips the horizontal basis while the shader samples counter-flipped UVs.
    viewport.offset_x_           = -viewport.offset_x_;
    const auto&     sourceLights = frame.lighting_[draw.lighting_];
    const auto&     pose         = sourceLights.world_to_view_;
    const glm::vec3 up{pose[0][1], pose[1][1], pose[2][1]};
    const glm::vec3 eye{sourceLights.camera_};
    /*
     * Bound the second bounce to an unambiguous pair. No extra captures
     * are allocated for a single reflector or an arbitrarily large array.
     * Never reuse an ancestor target for a different virtual camera.
     */
    const auto       base = live.size();
    const Reflector* pair[2]{};
    unsigned         count = 0;
    if (!nested) {
        for (std::size_t i = draw.first_; i < draw.first_ + draw.count_; ++i) {
            const auto* candidate = frame.draws_[i].reflector_;
            if (candidate && candidate != pair[0] && candidate != pair[1]) {
                if (count == 2) {
                    count = 0;
                    break;
                }
                pair[count++] = candidate;
            }
        }
    }
    for (std::size_t index = draw.first_; index < draw.first_ + draw.count_; ++index) {
        const auto& receiver = frame.draws_[index];
        const auto* mirror   = receiver.reflector_;
        if (!mirror) {
            continue;
        }
        const auto& bounds = receiver.geometry_->LocalBounds();
        if (!bounds || bounds->minimum_.z_ < -1e-5f || bounds->maximum_.z_ > 1e-5f) {
            // A shared position edit may make the source nonplanar. Keep its base material
            // visible and skip the camera capture until the geometry is planar again.
            continue;
        }
        const auto      model = receiver.model_;
        const glm::mat3 basis{model};
        const auto      determinant = glm::determinant(basis);
        if (!std::isfinite(determinant) || determinant == 0) {
            continue;
        }
        const glm::vec3 point{model[3]};
        const auto      normal = glm::normalize(glm::transpose(glm::inverse(basis))[2]);
        if (!(glm::dot(eye - point, normal) > 0)) {
            // Do not raster a capture for a back-facing mirror or an eye on its plane.
            continue;
        }
        const auto&     options = mirror->Options();
        const bool      depth   = options.depth_fade_.has_value();
        const unsigned  samples = depth ? 1u : options.samples_;
        const double    scale   = options.resolution_scale_;
        const auto      size    = draw.clip_.Size();
        const PixelSize extent{
            std::max(1, static_cast<int>(std::lround(size.width_ * scale))),
            std::max(1, static_cast<int>(std::lround(size.height_ * scale)))};
        const float pixelRatio =
            draw.pixel_ratio_ * static_cast<float>(extent.height_) / size.height_;
        const glm::vec4 plane{normal, -glm::dot(normal, point)};
        const auto      compatible = std::ranges::find_if(
            live.begin() + base, live.end(), [&](const PlanarCapture& capture) {
                const auto& target = frame.targets_[capture.target_];
                return capture.plane_ == plane && capture.bias_ == options.clip_bias_ &&
                       target.size_ == extent && target.samples_ == samples &&
                       target.sample_depth_ == depth;
            });
        if (compatible != live.end()) {
            // Separate mirror pieces on the same plane can sample one reflected view.
            BindCapture(frame, index, *compatible, options, eye - point);
            continue;
        }
        ReflectedCamera reflected(camera, aspect, up, point, normal, options.clip_bias_);
        if (count == 2) {
            reflected.secondary_ = mirror == pair[0] ? pair[1] : pair[0];
        }
        const auto capture =
            AcquirePlanarTarget(frame, extent, samples, depth, scene.mirrored_msaa_, live);
        live.push_back({plane, options.clip_bias_, capture});
        const auto                  first    = frame.draws_.size();
        const auto                  lighting = frame.lighting_.size();
        auto&                       lights   = frame.lighting_.emplace_back();
        std::unique_ptr<ShadowPlan> shadows;
        LodHistory                  lods;
        lods.Begin(scene, reflected);
        // Sample the same already resolved sky from the reflected camera.
        const auto* background = draw.count_ && frame.draws_[draw.first_].environment_background_
                                     ? &frame.draws_[draw.first_]
                                     : nullptr;
        const auto  range      = AppendSceneDraws(
            scene,
            reflected,
            aspect,
            viewport,
            extent,
            extent,
            false,
            pixelRatio,
            draw.logical_height_,
            frame.draws_,
            frame.raster_materials_,
            lights,
            shadows,
            LodHistory{},
            lods,
            false,
            background);
        // This secondary perspective reads the same accepted environment as its parent.
        lights.SetEnvironmentAtlas(
            draw.environment_target_ || draw.environment_,
            draw.environment_target_ || (draw.environment_ && draw.environment_->IsRgba16f()));
        if (range.transmission_start_) {
            lights.backdrop_uv_ = {1, 1, 0, 0};
        }
        const auto* shadowPlan = shadows.get();
        if (shadows) {
            // The reflection uses the same shadow filter selected by the parent View.
            shadows->uniforms_.raster_.x = static_cast<float>(extent.height_);
            shadows->uniforms_.raster_.w =
                draw.shadows_ ? draw.shadows_->uniforms_.raster_.w : 0.0f;
            frame.shadow_plans_.push_back(std::move(shadows));
        }
        const DrawPass pass{
            .target_                         = capture,
            .clip_                           = {0, 0, extent.width_, extent.height_},
            .first_                          = first,
            .count_                          = range.count_,
            .lighting_                       = lighting,
            .environment_                    = draw.environment_,
            .transmission_start_             = range.transmission_start_,
            .screen_lighting_                = std::nullopt,
            .shadows_                        = shadowPlan,
            .pixel_ratio_                    = pixelRatio,
            .logical_height_                 = draw.logical_height_,
            .clear_color_                    = draw.clear_color_,
            .transmission_backfaces_enabled_ = draw.transmission_backfaces_enabled_,
            .environment_target_             = draw.environment_target_
        };
        if (depth) {
            live.back().inverse_     = glm::inverse(lights.world_to_clip_);
            live.back().inverse_far_ = camera.IsOrthographic() ? 0 : 1 / camera.FarPlane();
        }
        if (reflected.secondary_) {
            /*
             * The nested pass can reallocate both vectors. Finish all work
             * using lights first and keep the parent attachment reserved
             * until its consumer has been recorded.
             */
            const auto parent = live.size();
            RecordReflections(frame, scene, reflected, pass, aspect, viewport, live, true);
            live.resize(parent);
        }
        AppendSceneRaster(frame, pass);
        BindCapture(frame, index, live.back(), options, eye - point);
    }
}

/**
 * @brief Resolve visible planar mirrors using frame-local scratch targets.
 */
void AppendPlanarReflections(
    Frame&          frame,
    const Scene&    scene,
    const Camera&   camera,
    const DrawPass& draw,
    float           aspect,
    ClipScale       viewport) {
    std::vector<PlanarCapture> live;
    RecordReflections(frame, scene, camera, draw, aspect, viewport, live, false);
}

}  // namespace XOS::Nerion::Detail
