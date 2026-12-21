/**
 * @file api.h
 * @brief Native EGL and GLES function table for a single driver provider.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_API_H
#define NXR_RENDER_ADAPTER_GLES_API_H

#include "dynamic-library.h"
#include "gles-binding.h"

#include "gl.h"

#if !defined(NXR_RENDER_GLES_EAGL)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif

#include <filesystem>
#include <memory>

namespace XOS::Nerion::Detail {

// Keep one function per line so the EGL and GLES tables remain easy to audit.
// clang-format off
#define NXR_RENDER_EGL_FUNCTIONS(F)                                       \
    F(eglGetDisplay, egl_get_display_)                             \
    F(eglInitialize, egl_initialize_)                              \
    F(eglQueryString, egl_query_string_)                           \
    F(eglTerminate, egl_terminate_)                                \
    F(eglBindAPI, egl_bind_api_)                                   \
    F(eglChooseConfig, egl_choose_config_)                         \
    F(eglGetConfigAttrib, egl_get_config_attrib_)                  \
    F(eglCreateContext, egl_create_context_)                       \
    F(eglDestroyContext, egl_destroy_context_)                     \
    F(eglCreatePbufferSurface, egl_create_pbuffer_surface_)        \
    F(eglCreateWindowSurface, egl_create_window_surface_)          \
    F(eglDestroySurface, egl_destroy_surface_)                     \
    F(eglMakeCurrent, egl_make_current_)                           \
    F(eglGetCurrentContext, egl_get_current_context_)              \
    F(eglGetCurrentSurface, egl_get_current_surface_)              \
    F(eglSwapBuffers, egl_swap_buffers_)                           \
    F(eglGetError, egl_get_error_)                                 \
    F(eglGetProcAddress, egl_get_proc_address_)

#define NXR_RENDER_GL_FUNCTIONS(F)                                        \
    F(glGetString, gl_get_string_)                                 \
    F(glGetIntegerv, gl_get_integerv_)                             \
    F(glGetFloatv, gl_get_floatv_)                                 \
    F(glGetError, gl_get_error_)                                   \
    F(glCreateShader, gl_create_shader_)                           \
    F(glShaderSource, gl_shader_source_)                           \
    F(glCompileShader, gl_compile_shader_)                         \
    F(glGetShaderiv, gl_get_shaderiv_)                             \
    F(glGetShaderInfoLog, gl_get_shader_info_log_)                 \
    F(glDeleteShader, gl_delete_shader_)                           \
    F(glCreateProgram, gl_create_program_)                         \
    F(glAttachShader, gl_attach_shader_)                           \
    F(glLinkProgram, gl_link_program_)                             \
    F(glGetProgramiv, gl_get_programiv_)                           \
    F(glGetProgramInfoLog, gl_get_program_info_log_)               \
    F(glDeleteProgram, gl_delete_program_)                         \
    F(glUseProgram, gl_use_program_)                               \
    F(glGetUniformLocation, gl_get_uniform_location_)              \
    F(glGetUniformBlockIndex, gl_get_uniform_block_index_)         \
    F(glUniformBlockBinding, gl_uniform_block_binding_)            \
    F(glUniformMatrix4fv, gl_uniform_matrix4fv_)                   \
    F(glUniform4f, gl_uniform4f_)                                  \
    F(glUniform4fv, gl_uniform4fv_)                                \
    F(glUniform2f, gl_uniform2f_)                                  \
    F(glTexSubImage2D, gl_tex_sub_image2_d_)                         \
    F(glUniform1f, gl_uniform1f_)                                  \
    F(glUniform1i, gl_uniform1i_)                                  \
    F(glGenVertexArrays, gl_gen_vertex_arrays_)                    \
    F(glBindVertexArray, gl_bind_vertex_array_)                    \
    F(glDeleteVertexArrays, gl_delete_vertex_arrays_)              \
    F(glEnableVertexAttribArray, gl_enable_vertex_attrib_array_)   \
    F(glDisableVertexAttribArray, gl_disable_vertex_attrib_array_) \
    F(glVertexAttribPointer, gl_vertex_attrib_pointer_)            \
    F(glVertexAttrib4f, gl_vertex_attrib4f_)                        \
    F(glVertexAttribDivisor, gl_vertex_attrib_divisor_)            \
    F(glGenBuffers, gl_gen_buffers_)                               \
    F(glBindBuffer, gl_bind_buffer_)                               \
    F(glBindBufferBase, gl_bind_buffer_base_)                      \
    F(glBindBufferRange, gl_bind_buffer_range_)                    \
    F(glBufferData, gl_buffer_data_)                               \
    F(glBufferSubData, gl_buffer_sub_data_)                        \
    F(glDeleteBuffers, gl_delete_buffers_)                         \
    F(glFenceSync, gl_fence_sync_)                                 \
    F(glClientWaitSync, gl_client_wait_sync_)                       \
    F(glDeleteSync, gl_delete_sync_)                               \
    F(glGenTextures, gl_gen_textures_)                             \
    F(glBindTexture, gl_bind_texture_)                             \
    F(glTexImage2D, gl_tex_image2_d_)                              \
    F(glTexImage3D, gl_tex_image3_d_)                              \
    F(glGenerateMipmap, gl_generate_mipmap_)                       \
    F(glTexParameteri, gl_tex_parameteri_)                         \
    F(glDeleteTextures, gl_delete_textures_)                       \
    F(glActiveTexture, gl_active_texture_)                         \
    F(glGenSamplers, gl_gen_samplers_)                             \
    F(glBindSampler, gl_bind_sampler_)                             \
    F(glSamplerParameteri, gl_sampler_parameteri_)                 \
    F(glDeleteSamplers, gl_delete_samplers_)                       \
    F(glPixelStorei, gl_pixel_storei_)                             \
    F(glGenFramebuffers, gl_gen_framebuffers_)                     \
    F(glDrawBuffers, gl_draw_buffers_)                             \
    F(glReadBuffer, gl_read_buffer_)                               \
    F(glCullFace, gl_cull_face_)                                   \
    F(glBindFramebuffer, gl_bind_framebuffer_)                     \
    F(glFramebufferTexture2D, gl_framebuffer_texture2_d_)          \
    F(glInvalidateFramebuffer, gl_invalidate_framebuffer_)        \
    F(glBlitFramebuffer, gl_blit_framebuffer_)                     \
    F(glCheckFramebufferStatus, gl_check_framebuffer_status_)      \
    F(glDeleteFramebuffers, gl_delete_framebuffers_)               \
    F(glGenRenderbuffers, gl_gen_renderbuffers_)                   \
    F(glBindRenderbuffer, gl_bind_renderbuffer_)                   \
    F(glRenderbufferStorage, gl_renderbuffer_storage_)             \
    F(glRenderbufferStorageMultisample, gl_renderbuffer_storage_multisample_) \
    F(glGetInternalformativ, gl_get_internalformativ_)             \
    F(glFramebufferRenderbuffer, gl_framebuffer_renderbuffer_)     \
    F(glDeleteRenderbuffers, gl_delete_renderbuffers_)             \
    F(glViewport, gl_viewport_)                                    \
    F(glScissor, gl_scissor_)                                      \
    F(glEnable, gl_enable_)                                        \
    F(glIsTexture, gl_is_texture_)                                 \
    F(glDepthRangef, gl_depth_rangef_)                             \
    F(glIsEnabled, gl_is_enabled_)                                 \
    F(glDisable, gl_disable_)                                      \
    F(glColorMask, gl_color_mask_)                                 \
    F(glDepthMask, gl_depth_mask_)                                 \
    F(glDepthFunc, gl_depth_func_)                                 \
    F(glPolygonOffset, gl_polygon_offset_)                         \
    F(glLineWidth, gl_line_width_)                                 \
    F(glFrontFace, gl_front_face_)                                 \
    F(glBlendFunc, gl_blend_func_)                                 \
    F(glBlendFuncSeparate, gl_blend_func_separate_)                \
    F(glBlendEquation, gl_blend_equation_)                         \
    F(glBlendEquationSeparate, gl_blend_equation_separate_)        \
    F(glBlendColor, gl_blend_color_)                               \
    F(glClearColor, gl_clear_color_)                               \
    F(glClearDepthf, gl_clear_depthf_)                             \
    F(glClear, gl_clear_)                                          \
    F(glClearBufferfv, gl_clear_bufferfv_)                          \
    F(glClearBufferuiv, gl_clear_bufferuiv_)                        \
    F(glDrawArrays, gl_draw_arrays_)                               \
    F(glDrawArraysInstanced, gl_draw_arrays_instanced_)            \
    F(glDrawElements, gl_draw_elements_)                           \
    F(glDrawElementsInstanced, gl_draw_elements_instanced_)        \
    F(glFinish, gl_finish_)                                       \
    F(glReadPixels, gl_read_pixels_)
// clang-format on

/**
 * @brief Native EGL and GLES function table for a single driver provider.
 */
struct GlesApi final {
    /**
     * @brief Load matching driver libraries and bind the EGL entry points.
     */
    explicit GlesApi(GlesBinding binding, const std::filesystem::path& directory);

    /**
     * @brief Bind GLES symbols after the real EGL context is current.
     */
    void LoadGles();

    /**
     * @brief Delete a created program during teardown. Unused lazy variants have name zero.
     * @param program Linked name, or zero when no program was allocated.
     */
    void DeleteProgram(GLuint program) const noexcept {
        if (program) {
            gl_delete_program_(program);
        }
    }

    /**
     * @brief Resolve optional commands from the same provider as the current context.
     * @param name Null-terminated GLES or window-system procedure name.
     * @return Entry point, or null when the provider does not export the command.
     */
    [[nodiscard]] void* Resolve(const char* name) const noexcept;

    /**
     * @brief Decide whether this provider should probe ANGLE translation platforms.
     */
    [[nodiscard]] bool AllowsAnglePlatform() const noexcept {
        return angle_platform_;
    }

    /**
     * @brief Library owner for all EGL dispatch pointers.
     */
    std::unique_ptr<DynamicLibrary> egl_;

    /**
     * @brief Library owner for all GLES dispatch pointers.
     */
    std::unique_ptr<DynamicLibrary> gles_;
#define NXR_RENDER_DECLARE(function, member) decltype(&::function) member{};
#if !defined(NXR_RENDER_GLES_EAGL)
    NXR_RENDER_EGL_FUNCTIONS(NXR_RENDER_DECLARE)
#endif
    NXR_RENDER_GL_FUNCTIONS(NXR_RENDER_DECLARE)
#undef NXR_RENDER_DECLARE

private:

    /**
     * @brief Android and OpenHarmony system EGL retain their native provider paths.
     */
#if defined(__ANDROID__) || defined(NXR_RENDER_PLATFORM_OHOS)
    bool angle_platform_{};
#else
    bool angle_platform_{true};
#endif
};

}  // namespace XOS::Nerion::Detail
#endif
