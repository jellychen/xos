/**
 * @file gles-functions.h
 * @brief GLES 3 entry points selected once for each current context.
 */

#ifndef XOS_PICASSO_XPU_PLATFORM_GLES_FUNCTIONS_H
#define XOS_PICASSO_XPU_PLATFORM_GLES_FUNCTIONS_H

#include "../backend/host-context.h"

#include <stdexcept>
#include <string>

#if __has_include(<GLES3/gl3.h>)
#include <GLES3/gl3.h>
#else
#include <OpenGLES/ES3/gl.h>
#endif

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Resolve a required function without referring to driver symbols in external builds.
 * @param host Synchronous resolver and optional caller data.
 * @param name Null-terminated GL procedure name.
 * @param linked Direct address in linked builds, otherwise null.
 * @return Typed procedure for the lifetime of the provider.
 * @throws std::invalid_argument When lookup fails.
 */
template <class Pointer>
[[nodiscard]] Pointer Resolve(const HostContext& host, const char* name, Pointer linked) {
    /*
     * An explicit provider is authoritative, even if the binary also links GLES.
     */
    if (!host.get_proc_ && linked) {
        return linked;
    }
    const auto address = host.get_proc_ ? host.get_proc_(host.context_, name) : nullptr;
    if (!address) {
        throw std::invalid_argument(std::string("Missing GLES procedure: ") + name);
    }
    return reinterpret_cast<Pointer>(address);
}

#if defined(XOS_XPU_LINK_GLES)
#define XOS_XPU_RESOLVE(name) Resolve(host, #name, &name)
#else
#define XOS_XPU_RESOLVE(name) Resolve<decltype(&name)>(host, #name, nullptr)
#endif

/**
 * @brief Immutable dispatch per provider. No global state or dynamic loader is required.
 */
struct Functions {
    /**
     * @brief Resolve all calls before creating private objects.
     * @param host Current context and address provider.
     * @throws std::invalid_argument On an absent entry point.
     * @throws std::runtime_error Without a current GLES 3 context.
     */
    explicit Functions(const HostContext& host) {
        get_error_                  = XOS_XPU_RESOLVE(glGetError);
        get_integerv_               = XOS_XPU_RESOLVE(glGetIntegerv);
        create_shader_              = XOS_XPU_RESOLVE(glCreateShader);
        shader_source_              = XOS_XPU_RESOLVE(glShaderSource);
        compile_shader_             = XOS_XPU_RESOLVE(glCompileShader);
        get_shaderiv_               = XOS_XPU_RESOLVE(glGetShaderiv);
        delete_shader_              = XOS_XPU_RESOLVE(glDeleteShader);
        create_program_             = XOS_XPU_RESOLVE(glCreateProgram);
        attach_shader_              = XOS_XPU_RESOLVE(glAttachShader);
        link_program_               = XOS_XPU_RESOLVE(glLinkProgram);
        get_programiv_              = XOS_XPU_RESOLVE(glGetProgramiv);
        delete_program_             = XOS_XPU_RESOLVE(glDeleteProgram);
        use_program_                = XOS_XPU_RESOLVE(glUseProgram);
        gen_buffers_                = XOS_XPU_RESOLVE(glGenBuffers);
        bind_buffer_                = XOS_XPU_RESOLVE(glBindBuffer);
        buffer_data_                = XOS_XPU_RESOLVE(glBufferData);
        delete_buffers_             = XOS_XPU_RESOLVE(glDeleteBuffers);
        gen_vertex_arrays_          = XOS_XPU_RESOLVE(glGenVertexArrays);
        bind_vertex_array_          = XOS_XPU_RESOLVE(glBindVertexArray);
        delete_vertex_arrays_       = XOS_XPU_RESOLVE(glDeleteVertexArrays);
        enable_vertex_attrib_array_ = XOS_XPU_RESOLVE(glEnableVertexAttribArray);
        vertex_attrib_pointer_      = XOS_XPU_RESOLVE(glVertexAttribPointer);
        vertex_attrib_i_pointer_    = XOS_XPU_RESOLVE(glVertexAttribIPointer);
        vertex_attrib_divisor_      = XOS_XPU_RESOLVE(glVertexAttribDivisor);
        gen_framebuffers_           = XOS_XPU_RESOLVE(glGenFramebuffers);
        bind_framebuffer_           = XOS_XPU_RESOLVE(glBindFramebuffer);
        delete_framebuffers_        = XOS_XPU_RESOLVE(glDeleteFramebuffers);
        gen_renderbuffers_          = XOS_XPU_RESOLVE(glGenRenderbuffers);
        bind_renderbuffer_          = XOS_XPU_RESOLVE(glBindRenderbuffer);
        renderbuffer_storage_       = XOS_XPU_RESOLVE(glRenderbufferStorage);
        framebuffer_renderbuffer_   = XOS_XPU_RESOLVE(glFramebufferRenderbuffer);
        delete_renderbuffers_       = XOS_XPU_RESOLVE(glDeleteRenderbuffers);
        check_framebuffer_status_   = XOS_XPU_RESOLVE(glCheckFramebufferStatus);
        disable_                    = XOS_XPU_RESOLVE(glDisable);
        enable_                     = XOS_XPU_RESOLVE(glEnable);
        viewport_                   = XOS_XPU_RESOLVE(glViewport);
        color_mask_                 = XOS_XPU_RESOLVE(glColorMask);
        blend_equation_             = XOS_XPU_RESOLVE(glBlendEquation);
        blend_func_                 = XOS_XPU_RESOLVE(glBlendFunc);
        clear_color_                = XOS_XPU_RESOLVE(glClearColor);
        clear_                      = XOS_XPU_RESOLVE(glClear);
        draw_arrays_instanced_      = XOS_XPU_RESOLVE(glDrawArraysInstanced);
        pixel_storei_               = XOS_XPU_RESOLVE(glPixelStorei);
        read_pixels_                = XOS_XPU_RESOLVE(glReadPixels);
        finish_                     = XOS_XPU_RESOLVE(glFinish);
        flush_                      = XOS_XPU_RESOLVE(glFlush);
        draw_buffers_               = XOS_XPU_RESOLVE(glDrawBuffers);
        read_buffer_                = XOS_XPU_RESOLVE(glReadBuffer);

        /*
         * A resolver may return valid addresses even with no current context.
         */
        GLint major = 0;
        get_integerv_(GL_MAJOR_VERSION, &major);
        if (major < 3) {
            throw std::runtime_error("A current GLES 3 context is required");
        }
    }

    /**
     * @brief Native entry point for glGetError.
     */
    decltype(&glGetError) get_error_;

    /**
     * @brief Native entry point for glGetIntegerv.
     */
    decltype(&glGetIntegerv) get_integerv_;

    /**
     * @brief Native entry point for glCreateShader.
     */
    decltype(&glCreateShader) create_shader_;

    /**
     * @brief Native entry point for glShaderSource.
     */
    decltype(&glShaderSource) shader_source_;

    /**
     * @brief Native entry point for glCompileShader.
     */
    decltype(&glCompileShader) compile_shader_;

    /**
     * @brief Native entry point for glGetShaderiv.
     */
    decltype(&glGetShaderiv) get_shaderiv_;

    /**
     * @brief Native entry point for glDeleteShader.
     */
    decltype(&glDeleteShader) delete_shader_;

    /**
     * @brief Native entry point for glCreateProgram.
     */
    decltype(&glCreateProgram) create_program_;

    /**
     * @brief Native entry point for glAttachShader.
     */
    decltype(&glAttachShader) attach_shader_;

    /**
     * @brief Native entry point for glLinkProgram.
     */
    decltype(&glLinkProgram) link_program_;

    /**
     * @brief Native entry point for glGetProgramiv.
     */
    decltype(&glGetProgramiv) get_programiv_;

    /**
     * @brief Native entry point for glDeleteProgram.
     */
    decltype(&glDeleteProgram) delete_program_;

    /**
     * @brief Native entry point for glUseProgram.
     */
    decltype(&glUseProgram) use_program_;

    /**
     * @brief Native entry point for glGenBuffers.
     */
    decltype(&glGenBuffers) gen_buffers_;

    /**
     * @brief Native entry point for glBindBuffer.
     */
    decltype(&glBindBuffer) bind_buffer_;

    /**
     * @brief Native entry point for glBufferData.
     */
    decltype(&glBufferData) buffer_data_;

    /**
     * @brief Native entry point for glDeleteBuffers.
     */
    decltype(&glDeleteBuffers) delete_buffers_;

    /**
     * @brief Native entry point for glGenVertexArrays.
     */
    decltype(&glGenVertexArrays) gen_vertex_arrays_;

    /**
     * @brief Native entry point for glBindVertexArray.
     */
    decltype(&glBindVertexArray) bind_vertex_array_;

    /**
     * @brief Native entry point for glDeleteVertexArrays.
     */
    decltype(&glDeleteVertexArrays) delete_vertex_arrays_;

    /**
     * @brief Native entry point for glEnableVertexAttribArray.
     */
    decltype(&glEnableVertexAttribArray) enable_vertex_attrib_array_;

    /**
     * @brief Native entry point for glVertexAttribPointer.
     */
    decltype(&glVertexAttribPointer) vertex_attrib_pointer_;

    /**
     * @brief Native entry point for glVertexAttribIPointer.
     */
    decltype(&glVertexAttribIPointer) vertex_attrib_i_pointer_;

    /**
     * @brief Native entry point for glVertexAttribDivisor.
     */
    decltype(&glVertexAttribDivisor) vertex_attrib_divisor_;

    /**
     * @brief Native entry point for glGenFramebuffers.
     */
    decltype(&glGenFramebuffers) gen_framebuffers_;

    /**
     * @brief Native entry point for glBindFramebuffer.
     */
    decltype(&glBindFramebuffer) bind_framebuffer_;

    /**
     * @brief Native entry point for glDeleteFramebuffers.
     */
    decltype(&glDeleteFramebuffers) delete_framebuffers_;

    /**
     * @brief Native entry point for glGenRenderbuffers.
     */
    decltype(&glGenRenderbuffers) gen_renderbuffers_;

    /**
     * @brief Native entry point for glBindRenderbuffer.
     */
    decltype(&glBindRenderbuffer) bind_renderbuffer_;

    /**
     * @brief Native entry point for glRenderbufferStorage.
     */
    decltype(&glRenderbufferStorage) renderbuffer_storage_;

    /**
     * @brief Native entry point for glFramebufferRenderbuffer.
     */
    decltype(&glFramebufferRenderbuffer) framebuffer_renderbuffer_;

    /**
     * @brief Native entry point for glDeleteRenderbuffers.
     */
    decltype(&glDeleteRenderbuffers) delete_renderbuffers_;

    /**
     * @brief Native entry point for glCheckFramebufferStatus.
     */
    decltype(&glCheckFramebufferStatus) check_framebuffer_status_;

    /**
     * @brief Native entry point for glDisable.
     */
    decltype(&glDisable) disable_;

    /**
     * @brief Native entry point for glEnable.
     */
    decltype(&glEnable) enable_;

    /**
     * @brief Native entry point for glViewport.
     */
    decltype(&glViewport) viewport_;

    /**
     * @brief Native entry point for glColorMask.
     */
    decltype(&glColorMask) color_mask_;

    /**
     * @brief Native entry point for glBlendEquation.
     */
    decltype(&glBlendEquation) blend_equation_;

    /**
     * @brief Native entry point for glBlendFunc.
     */
    decltype(&glBlendFunc) blend_func_;

    /**
     * @brief Native entry point for glClearColor.
     */
    decltype(&glClearColor) clear_color_;

    /**
     * @brief Native entry point for glClear.
     */
    decltype(&glClear) clear_;

    /**
     * @brief Native entry point for glDrawArraysInstanced.
     */
    decltype(&glDrawArraysInstanced) draw_arrays_instanced_;

    /**
     * @brief Native entry point for glPixelStorei.
     */
    decltype(&glPixelStorei) pixel_storei_;

    /**
     * @brief Native entry point for glReadPixels.
     */
    decltype(&glReadPixels) read_pixels_;

    /**
     * @brief Native entry point for glFinish.
     */
    decltype(&glFinish) finish_;

    /**
     * @brief Native entry point for glFlush.
     */
    decltype(&glFlush) flush_;

    /**
     * @brief Native entry point for glDrawBuffers.
     */
    decltype(&glDrawBuffers) draw_buffers_;

    /**
     * @brief Native entry point for glReadBuffer.
     */
    decltype(&glReadBuffer) read_buffer_;
};

#undef XOS_XPU_RESOLVE

}

#endif
