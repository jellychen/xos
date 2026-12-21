/**
 * @file ambient-occlusion.cc
 * @brief Execute the GLES AO stages in the renderer's existing EGL command stream.
 */

#include "ambient-occlusion.h"
#include "../../pass/draw-pass.h"
#include "../../scene-lighting.h"
#include "../../screen-diffuse-uniforms.h"
#include "../../screen-reflection-uniforms.h"
#include "../../indirect-history-uniforms.h"
#include "../../../postprocess/pass/emissive-lighting.h"

#include <glm/gtc/type_ptr.hpp>

#include <cstring>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Bind shader inputs once so each View only streams the reconstruction parameters.
 * @param stage Pipeline index in execution order.
 * @param program Linked shader owned by this cache after binding.
 */
void GlesAmbientOcclusion::SetProgram(std::size_t stage, GLuint program) {
    programs_[stage] = program;
    constexpr std::array kSamplers{"obscuranceImage", "depthImage", "normalImage", "responseImage"};
    constexpr std::array kControls{"clipToWorld", "trace", "resolve"};
    api_.gl_use_program_(program);
    for (std::size_t unit = 0; unit < kSamplers.size(); ++unit) {
        api_.gl_uniform1i_(
            api_.gl_get_uniform_location_(program, kSamplers[unit]), static_cast<GLint>(unit));
    }
    for (std::size_t index = 0; index < kControls.size(); ++index) {
        uniforms_[stage][index] = api_.gl_get_uniform_location_(program, kControls[index]);
    }
}

/**
 * @brief Attach the full-resolution opaque guides only for the length of the scene prefix.
 * @param target View framebuffer whose color and depth will remain attached.
 * @param fullResponse Whether GI or SSR will consume the extra response channels.
 */
void GlesAmbientOcclusion::BeginGuides(const GlesRenderTarget& target, bool fullResponse) {
    const auto size      = target.size_;
    auto&      resources = attachments_[{size.width_, size.height_}];
    resources.epoch_     = epoch_;
    api_.gl_active_texture_(GL_TEXTURE0);
    PrepareTexture(resources.normal_, size);
    auto& response = resources.responses_[fullResponse];
    PrepareTexture(response, size, fullResponse ? GL_RGBA32UI : GL_RG32UI);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
    api_.gl_framebuffer_texture2_d_(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, resources.normal_, 0);
    api_.gl_framebuffer_texture2_d_(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, response, 0);
    constexpr std::array<GLenum, 3> kOutputs{
        GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
    api_.gl_draw_buffers_(kOutputs.size(), kOutputs.data());
    auto& complete = resources.guides_complete_[unsigned(target.hdr_) + 2 * unsigned(fullResponse)];
    if (!complete) {
        // Later Views of this format use the same attachment dimensions and depth format.
        complete = api_.gl_check_framebuffer_status_(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (!complete) {
            EndGuides(target);
            throw std::runtime_error("Incomplete GLES ambient guide framebuffer");
        }
    }
}

/**
 * @brief Detach guides before any shader samples them and leave scene depth attached.
 * @param target View framebuffer used for the opaque pass.
 */
void GlesAmbientOcclusion::EndGuides(const GlesRenderTarget& target) noexcept {
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
    constexpr GLenum kOutput = GL_COLOR_ATTACHMENT0;
    api_.gl_draw_buffers_(1, &kOutput);
    api_.gl_framebuffer_texture2_d_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    api_.gl_framebuffer_texture2_d_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
}

/**
 * @brief Bind a color-only resolve target so sampling depth cannot feed back into its attachment.
 * @param target View with opaque coverage and sampled depth already drawn.
 * @param pass AO controls and View extent used for projection.
 * @param lighting Camera transform and projection mode.
 * @param vao Fullscreen-triangle vertex array from the device.
 */
void GlesAmbientOcclusion::Resolve(
    const GlesRenderTarget& target,
    const DrawPass&         pass,
    const SceneLighting&    lighting,
    GLuint                  vao) {
    const auto      size     = target.size_;
    const auto&     effects  = *pass.screen_lighting_;
    const auto&     settings = *effects.occlusion_;
    const int       stride   = static_cast<int>(settings.downsample_);
    const PixelSize reduced{
        (size.width_ + stride - 1) / stride, (size.height_ + stride - 1) / stride};
    auto& storage      = attachments_[{reduced.width_, reduced.height_}];
    storage.epoch_     = epoch_;
    const auto& guides = attachments_.at({size.width_, size.height_});
    api_.gl_active_texture_(GL_TEXTURE0);
    for (auto& scratch : storage.scratch_) {
        PrepareScratch(scratch, reduced);
    }
    if (!resolve_framebuffer_) {
        api_.gl_gen_framebuffers_(1, &resolve_framebuffer_);
    }
    // Convert world radius to screen pixels without losing the original depth projection.
    const auto& projection = lighting.world_to_clip_;
    const auto  inverse    = glm::inverse(projection);
    const float pixelScale =
        0.5f * pass.clip_.height_ *
        glm::length(glm::vec3{projection[0][1], projection[1][1], projection[2][1]});
    const std::array trace{
        effects.near_plane_, effects.far_plane_, settings.radius_, settings.bias_};
    const std::array resolve{
        settings.strength_,
        settings.horizon_visibility_ ? -pixelScale : pixelScale,
        float(stride),
        lighting.eye_direction_.w};

    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_disable_(GL_DEPTH_TEST);
    api_.gl_disable_(GL_BLEND);
    api_.gl_bind_vertex_array_(vao);
    const std::array inputs{
        GLuint{},
        target.depth_texture_,
        guides.normal_,
        guides.responses_[effects.indirect_ || effects.reflections_]};
    for (std::size_t unit = 1; unit < inputs.size(); ++unit) {
        api_.gl_active_texture_(GL_TEXTURE0 + unit);
        api_.gl_bind_sampler_(unit, 0);
        api_.gl_bind_texture_(GL_TEXTURE_2D, inputs[unit]);
    }
    api_.gl_active_texture_(GL_TEXTURE0);
    api_.gl_bind_sampler_(0, 0);
    for (std::size_t stage = 0; stage < programs_.size(); ++stage) {
        // Each pass samples only the previous stage, which is attached to a different FBO.
        const bool final = stage == storage.scratch_.size();
        if (final) {
            api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, resolve_framebuffer_);
            api_.gl_framebuffer_texture2_d_(
                GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.color_, 0);
            api_.gl_viewport_(0, 0, size.width_, size.height_);
            api_.gl_enable_(GL_BLEND);
            api_.gl_blend_equation_(GL_FUNC_REVERSE_SUBTRACT);
            // The shader's zero alpha leaves the existing coverage unchanged.
            api_.gl_blend_func_(GL_ONE, GL_ONE);
        } else {
            api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, storage.scratch_[stage].framebuffer_);
            api_.gl_viewport_(0, 0, reduced.width_, reduced.height_);
        }
        api_.gl_use_program_(programs_[stage]);
        api_.gl_bind_texture_(
            GL_TEXTURE_2D, stage == 0 ? guides.normal_ : storage.scratch_[stage - 1].color_);
        const auto& locations = uniforms_[stage];
        api_.gl_uniform_matrix4fv_(locations[0], 1, GL_FALSE, glm::value_ptr(inverse));
        api_.gl_uniform4fv_(locations[1], 1, trace.data());
        api_.gl_uniform4fv_(locations[2], 1, resolve.data());
        api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
    }
    api_.gl_framebuffer_texture2_d_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    api_.gl_disable_(GL_BLEND);
    api_.gl_blend_equation_(GL_FUNC_ADD);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
}

/**
 * @brief Fix the diffuse program's image units and camera uniform locations at program link time.
 * @param stage Gather, filter or resolve program slot.
 * @param program Linked native program.
 */
void GlesAmbientOcclusion::SetIndirectProgram(std::size_t stage, GLuint program) {
    indirect_programs_[stage] = program;
    constexpr std::array names{
        "inputImage", "depthImage", "normalImage", "responseImage", "emitterImage"};
    constexpr std::array controls{"worldToClip", "clipToWorld", "trace", "resolve", "filterAxis"};
    api_.gl_use_program_(program);
    for (std::size_t index = 0; index < names.size(); ++index) {
        api_.gl_uniform1i_(
            api_.gl_get_uniform_location_(program, names[index]), static_cast<GLint>(index));
    }
    // The temporal shader reads history in place of the diffuse material response.
    api_.gl_uniform1i_(api_.gl_get_uniform_location_(program, "previousImage"), 3);
    for (std::size_t index = 0; index < controls.size(); ++index) {
        indirect_uniforms_[stage][index] = api_.gl_get_uniform_location_(program, controls[index]);
    }
}

/**
 * @brief Upload fresh emissive records and keep a single reusable float texture.
 * @param emission World-space scene records when an emissive surface is eligible.
 */
void GlesAmbientOcclusion::UploadEmitters(const std::shared_ptr<const EmissiveLighting>& emission) {
    constexpr GLsizei   width = 256;
    constexpr glm::vec4 empty{0};
    const auto    records = emission ? emission->Packed() : std::span<const glm::vec4>{&empty, 1};
    const auto    count   = static_cast<GLsizei>(records.size());
    const GLsizei rows    = (count + width - 1) / width;
    const auto    bytes   = std::as_bytes(records);
    // A fresh scene packet can describe the same static geometry. Reusing its GPU bytes avoids
    // an upload dependency between consecutive views or frames.
    const bool unchanged =
        emitter_texture_ && ((emission && emitter_source_.lock() == emission) ||
                             (emitter_bytes_.size() == bytes.size() &&
                              std::memcmp(emitter_bytes_.data(), bytes.data(), bytes.size()) == 0));
    if (!emitter_texture_) {
        api_.gl_gen_textures_(1, &emitter_texture_);
        api_.gl_bind_texture_(GL_TEXTURE_2D, emitter_texture_);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        api_.gl_bind_texture_(GL_TEXTURE_2D, emitter_texture_);
    }
    if (unchanged) {
        emitter_source_ = emission;
        return;
    }
    emitter_source_.reset();
    emitter_bytes_.clear();
    if (rows > emitter_rows_) {
        api_.gl_tex_image2_d_(
            GL_TEXTURE_2D, 0, GL_RGBA32F, width, rows, 0, GL_RGBA, GL_FLOAT, nullptr);
        if (api_.gl_get_error_() != GL_NO_ERROR) {
            throw std::runtime_error("Allocating GLES emissive record texture failed");
        }
        emitter_rows_ = rows;
    }
    const GLsizei fullRows  = count / width;
    const GLsizei remaining = count % width;
    if (fullRows) {
        api_.gl_tex_sub_image2_d_(
            GL_TEXTURE_2D, 0, 0, 0, width, fullRows, GL_RGBA, GL_FLOAT, records.data());
    }
    if (remaining) {
        api_.gl_tex_sub_image2_d_(
            GL_TEXTURE_2D,
            0,
            0,
            fullRows,
            remaining,
            1,
            GL_RGBA,
            GL_FLOAT,
            records.data() + width * fullRows);
    }
    if (api_.gl_get_error_() != GL_NO_ERROR) {
        throw std::runtime_error("Uploading GLES emissive records failed");
    }
    emitter_bytes_.assign(bytes.begin(), bytes.end());
    emitter_source_ = emission;
}

/**
 * @brief Gather diffuse radiance, denoise in two directions, and add linear RGB to the View.
 * @param target Main View color and sampled opaque depth.
 * @param pass Current scene lighting controls.
 * @param lighting Projection snapshot of the opaque raster.
 * @param opaque Color captured before SSR, or the unmodified View attachment.
 * @param vao Fullscreen-triangle vertex array.
 * @param historyTarget Alternate retained irradiance atlas when history is enabled.
 * @param previousHistory Texture of the published atlas when reusing the previous sample.
 */
void GlesAmbientOcclusion::ResolveIndirect(
    const GlesRenderTarget& target,
    const DrawPass&         pass,
    const SceneLighting&    lighting,
    GLuint                  opaque,
    GLuint                  vao,
    const GlesRenderTarget* historyTarget,
    GLuint                  previousHistory) {
    const auto      extent = target.size_;
    const int       stride = static_cast<int>(pass.screen_lighting_->indirect_->downsample_);
    const PixelSize reduced{
        (extent.width_ + stride - 1) / stride, (extent.height_ + stride - 1) / stride};
    auto& storage      = attachments_[{reduced.width_, reduced.height_}];
    storage.epoch_     = epoch_;
    const auto& guides = attachments_.at({extent.width_, extent.height_});
    api_.gl_active_texture_(GL_TEXTURE0);
    for (auto& scratch : storage.scratch_) {
        PrepareScratch(scratch, reduced);
    }
    if (!resolve_framebuffer_) {
        api_.gl_gen_framebuffers_(1, &resolve_framebuffer_);
    }

    const ScreenDiffuseUniforms controls{pass, lighting};
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_disable_(GL_DEPTH_TEST);
    api_.gl_disable_(GL_BLEND);
    api_.gl_bind_vertex_array_(vao);
    const std::array images{target.depth_texture_, guides.normal_, guides.responses_[true]};
    for (unsigned index = 0; index < images.size(); ++index) {
        api_.gl_active_texture_(GL_TEXTURE1 + index);
        api_.gl_bind_sampler_(index + 1, 0);
        api_.gl_bind_texture_(GL_TEXTURE_2D, images[index]);
    }
    api_.gl_active_texture_(GL_TEXTURE4);
    api_.gl_bind_sampler_(4, 0);
    UploadEmitters(pass.screen_lighting_->emitters_);
    api_.gl_active_texture_(GL_TEXTURE0);
    api_.gl_bind_sampler_(0, 0);

    // Both diffuse filters reuse the gather and filter attachments in opposite directions.
    constexpr std::array pipelineStages{0u, 1u, 1u, 3u, 2u};
    GLuint               source = opaque;
    for (unsigned stage = 0; stage < pipelineStages.size(); ++stage) {
        const unsigned pipeline = pipelineStages[stage];
        const bool     final    = pipeline == 2;
        const bool     temporal = pipeline == 3;
        if (temporal && !historyTarget) {
            continue;
        }
        const auto& destination = final      ? target
                                  : temporal ? *historyTarget
                                             : storage.scratch_[stage % 2];
        if (final) {
            api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, resolve_framebuffer_);
            api_.gl_framebuffer_texture2_d_(
                GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.color_, 0);
            api_.gl_viewport_(0, 0, extent.width_, extent.height_);
            api_.gl_enable_(GL_BLEND);
            api_.gl_blend_equation_(GL_FUNC_ADD);
            api_.gl_blend_func_(GL_ONE, GL_ONE);
        } else {
            api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, destination.framebuffer_);
            // Extent-keyed diffuse scratch does not store the size in its framebuffer record.
            const auto size = temporal ? destination.size_ : reduced;
            api_.gl_viewport_(0, 0, size.width_, size.height_);
        }
        api_.gl_use_program_(indirect_programs_[pipeline]);
        api_.gl_bind_texture_(GL_TEXTURE_2D, source);
        const auto& locations = indirect_uniforms_[pipeline];
        if (temporal) {
            const auto&                   history = *pass.screen_lighting_->history_;
            const IndirectHistoryUniforms data{
                history.previous_projection_,
                controls.clip_to_world_,
                history.previous_eye_weight_,
                {glm::vec3{lighting.camera_}, float(stride)}
            };
            api_.gl_active_texture_(GL_TEXTURE3);
            api_.gl_bind_texture_(GL_TEXTURE_2D, previousHistory ? previousHistory : source);
            api_.gl_uniform_matrix4fv_(
                locations[0], 1, GL_FALSE, glm::value_ptr(data.previous_projection_));
            api_.gl_uniform_matrix4fv_(
                locations[1], 1, GL_FALSE, glm::value_ptr(data.clip_to_world_));
            api_.gl_uniform4fv_(locations[2], 1, glm::value_ptr(data.previous_eye_weight_));
            api_.gl_uniform4fv_(locations[3], 1, glm::value_ptr(data.eye_stride_));
            api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            api_.gl_bind_texture_(GL_TEXTURE_2D, guides.responses_[true]);
            api_.gl_active_texture_(GL_TEXTURE0);
            source = destination.color_;
            continue;
        }
        api_.gl_uniform_matrix4fv_(
            locations[0], 1, GL_FALSE, glm::value_ptr(controls.world_to_clip_));
        api_.gl_uniform_matrix4fv_(
            locations[1], 1, GL_FALSE, glm::value_ptr(controls.clip_to_world_));
        api_.gl_uniform4fv_(locations[2], 1, glm::value_ptr(controls.trace_));
        api_.gl_uniform4fv_(locations[3], 1, glm::value_ptr(controls.resolve_));
        api_.gl_uniform2f_(locations[4], stage == 1 ? 1.0f : 0.0f, stage == 2 ? 1.0f : 0.0f);
        api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
        source = destination.color_;
    }
    api_.gl_framebuffer_texture2_d_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    api_.gl_disable_(GL_BLEND);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
}

/**
 * @brief Bind native reflection textures and cache its uniform locations.
 * @param program Linked GLES SSR shader.
 * @param composite True for the reconstruction shader.
 */
void GlesAmbientOcclusion::SetReflectionProgram(GLuint program, bool composite) {
    reflection_programs_[composite] = program;
    constexpr std::array images{
        "sceneImage",
        "depthImage",
        "normalImage",
        "responseImage",
        "environmentImage",
        "previousImage",
        "emitterImage"};
    constexpr std::array controls{
        "worldToClip",
        "clipToWorld",
        "camera",
        "environment",
        "trace",
        "weights",
        "environmentBox[0]",
        "previousProjection",
        "previousEyeWeight",
        "eye",
        "emitterBounds[0]"};
    api_.gl_use_program_(program);
    for (unsigned index = 0; index < images.size(); ++index) {
        api_.gl_uniform1i_(api_.gl_get_uniform_location_(program, images[index]), index);
    }
    for (unsigned index = 0; index < controls.size(); ++index) {
        reflection_uniforms_[composite][index] =
            api_.gl_get_uniform_location_(program, controls[index]);
    }
}

/**
 * @brief Preserve IBL on failed rays and replace only valid specular hits in scene color.
 * @param target Opaque View color and the matching depth texture.
 * @param pass Scene reflection parameters.
 * @param lighting Projection and environment from the opaque prefix.
 * @param opaque Mipmapped color before adding screen-space light.
 * @param environment Sampled environment texture.
 * @param vao Native fullscreen triangle.
 * @param atlas Alternate reflection target, or null for the direct path.
 * @param history Published correction and receiver guides, or zero.
 */
void GlesAmbientOcclusion::ResolveReflections(
    const GlesRenderTarget& target,
    const DrawPass&         pass,
    const SceneLighting&    lighting,
    GLuint                  opaque,
    GLuint                  environment,
    GLuint                  vao,
    const GlesRenderTarget* atlas,
    GLuint                  history) {
    const auto  size   = target.size_;
    const auto& guides = attachments_.at({size.width_, size.height_});
    if (!resolve_framebuffer_) {
        api_.gl_gen_framebuffers_(1, &resolve_framebuffer_);
    }
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_disable_(GL_DEPTH_TEST);
    api_.gl_disable_(GL_BLEND);
    api_.gl_bind_vertex_array_(vao);
    const std::array images{
        opaque, target.depth_texture_, guides.normal_, guides.responses_[true], environment};
    for (unsigned index = 0; index < images.size(); ++index) {
        api_.gl_active_texture_(GL_TEXTURE0 + index);
        api_.gl_bind_sampler_(index, 0);
        api_.gl_bind_texture_(GL_TEXTURE_2D, images[index]);
    }
    const ScreenReflectionUniforms data{pass, lighting};
    const auto&                    emitters = pass.screen_lighting_->reflection_emitters_;
    api_.gl_active_texture_(GL_TEXTURE6);
    api_.gl_bind_sampler_(6, 0);
    if (emitters) {
        UploadEmitters(emitters);
    } else {
        // The shader disables geometry reads, but the declared sampler still needs a safe input.
        api_.gl_bind_texture_(GL_TEXTURE_2D, opaque);
    }
    const auto draw = [&](const GlesRenderTarget& destination, GLuint input, bool composite) {
        // Keep native depth detached from the destination to avoid a framebuffer feedback loop.
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, resolve_framebuffer_);
        api_.gl_framebuffer_texture2_d_(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, destination.color_, 0);
        api_.gl_viewport_(0, 0, destination.size_.width_, destination.size_.height_);
        api_.gl_active_texture_(GL_TEXTURE5);
        api_.gl_bind_sampler_(5, 0);
        api_.gl_bind_texture_(GL_TEXTURE_2D, input);
        api_.gl_use_program_(reflection_programs_[composite]);
        const auto& u = reflection_uniforms_[composite];
        api_.gl_uniform_matrix4fv_(u[0], 1, GL_FALSE, glm::value_ptr(data.world_to_clip_));
        api_.gl_uniform_matrix4fv_(u[1], 1, GL_FALSE, glm::value_ptr(data.clip_to_world_));
        api_.gl_uniform4fv_(u[2], 1, glm::value_ptr(data.camera_));
        api_.gl_uniform4fv_(u[3], 1, glm::value_ptr(data.environment_));
        api_.gl_uniform4fv_(u[4], 1, glm::value_ptr(data.trace_));
        api_.gl_uniform4fv_(u[5], 1, glm::value_ptr(data.weights_));
        api_.gl_uniform4fv_(u[6], 3, glm::value_ptr(data.environment_box_.front()));
        api_.gl_uniform_matrix4fv_(u[7], 1, GL_FALSE, glm::value_ptr(data.previous_projection_));
        api_.gl_uniform4fv_(u[8], 1, glm::value_ptr(data.previous_eye_weight_));
        api_.gl_uniform4fv_(u[9], 1, glm::value_ptr(data.eye_));
        api_.gl_uniform4fv_(u[10], 2, glm::value_ptr(data.emitter_bounds_.front()));
        api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
    };
    draw(atlas ? *atlas : target, history ? history : opaque, false);
    if (atlas) {
        draw(target, atlas->color_, true);
    }
    api_.gl_framebuffer_texture2_d_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
}

/**
 * @brief Allocate one sampleable half-float texture with the default image origin.
 * @param name Cached texture name, initialized on first use.
 * @param size Physical pixel extent of the texture.
 */
void GlesAmbientOcclusion::PrepareTexture(GLuint& name, PixelSize size, GLenum format) {
    if (name) {
        return;
    }
    api_.gl_gen_textures_(1, &name);
    api_.gl_bind_texture_(GL_TEXTURE_2D, name);
    api_.gl_tex_image2_d_(
        GL_TEXTURE_2D,
        0,
        format,
        size.width_,
        size.height_,
        0,
        format == GL_RG32UI     ? GL_RG_INTEGER
        : format == GL_RGBA32UI ? GL_RGBA_INTEGER
                                : GL_RGBA,
        format == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_INT,
        nullptr);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (api_.gl_get_error_() != GL_NO_ERROR) {
        api_.gl_delete_textures_(1, &name);
        name = 0;
        throw std::runtime_error("Allocating GLES ambient texture failed");
    }
}

/**
 * @brief Keep each scratch framebuffer with its reusable color texture.
 * @param target Cache entry for one stage's output.
 * @param size Reduced physical pixel extent.
 */
void GlesAmbientOcclusion::PrepareScratch(GlesRenderTarget& target, PixelSize size) {
    if (target.framebuffer_) {
        return;
    }
    PrepareTexture(target.color_, size);
    api_.gl_gen_framebuffers_(1, &target.framebuffer_);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
    api_.gl_framebuffer_texture2_d_(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.color_, 0);
    if (api_.gl_check_framebuffer_status_(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        api_.gl_delete_framebuffers_(1, &target.framebuffer_);
        target.framebuffer_ = 0;
        throw std::runtime_error("Incomplete GLES ambient scratch framebuffer");
    }
}

/**
 * @brief Retire extent-local resources only when they are absent from the submitted frame.
 */
void GlesAmbientOcclusion::EndFrame() {
    std::erase_if(attachments_, [&](const auto& entry) {
        if (entry.second.epoch_ == epoch_) {
            return false;
        }
        Destroy(entry.second);
        return true;
    });
}

/**
 * @brief Drop scene guides and reduced-size color targets for one extent.
 * @param resources Context-owned texture and framebuffer names to delete.
 */
void GlesAmbientOcclusion::Destroy(const GlesAmbientAttachments& resources) noexcept {
    api_.gl_delete_textures_(1, &resources.normal_);
    api_.gl_delete_textures_(resources.responses_.size(), resources.responses_.data());
    for (const auto& target : resources.scratch_) {
        api_.gl_delete_framebuffers_(1, &target.framebuffer_);
        api_.gl_delete_textures_(1, &target.color_);
    }
}

/**
 * @brief Release all owned objects before the device abandons its current context.
 */
void GlesAmbientOcclusion::Reset() noexcept {
    for (auto& [size, resources] : attachments_) {
        Destroy(resources);
    }
    attachments_.clear();
    for (const auto program : programs_) {
        api_.DeleteProgram(program);
    }
    programs_ = {};
    for (const auto program : indirect_programs_) {
        api_.DeleteProgram(program);
    }
    indirect_programs_ = {};
    for (const auto program : reflection_programs_) {
        api_.DeleteProgram(program);
    }
    reflection_programs_ = {};
    api_.gl_delete_textures_(1, &emitter_texture_);
    emitter_texture_ = 0;
    emitter_rows_    = 0;
    emitter_source_.reset();
    emitter_bytes_.clear();
    api_.gl_delete_framebuffers_(1, &resolve_framebuffer_);
    resolve_framebuffer_ = 0;
}

}  // namespace XOS::Nerion::Detail
