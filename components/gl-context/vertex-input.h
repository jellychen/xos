/**
 * @file vertex-input.h
 * @brief Generic attribute formats, pointer state and binding associations.
 */

#ifndef XOS_GL_CONTEXT_VERTEX_INPUT_H
#define XOS_GL_CONTEXT_VERTEX_INPUT_H

#include "dispatch.h"

#if XOS_GL >= 20 || XOS_GLES >= 20
namespace XOS::GL::Detail {

/**
 * @brief One generic vertex input of the currently selected array.
 */
struct VertexInput {
#if XOS_GL < 30 && XOS_GLES < 30
    /**
     * @brief Generic constant used when the input array is disabled.
     */
    GLfloat current_[4]{};
#endif
    /**
     * @brief Enable flag, component count, scalar type and normalization flag.
     */
    GLint enabled_{}, size_{}, type_{}, normalized_{};

    /**
     * @brief Array source, legacy byte stride and borrowed pointer or buffer offset.
     */
    GLint buffer_{}, stride_{};
    void* pointer_{};
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief True for integer delivery to the shader.
     */
    GLint integer_{};
#endif
#if XOS_GL >= 43
    /**
     * @brief True for double precision delivery.
     */
    GLint long_{};
#endif
#if XOS_GL >= 33 || XOS_GLES >= 30
    /**
     * @brief Instance step rate on the associated source.
     */
    GLint divisor_{};
#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
    /**
     * @brief Source slot and byte offset relative to its base.
     */
    GLint binding_{}, relative_{};
#endif

    /**
     * @brief Captures the pointer without dereferencing client memory.
     * @param gl Current dispatch table.
     * @param index Generic attribute location.
     */
    void Capture(const Dispatch& gl, GLuint index) noexcept {
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled_);
#if XOS_GL < 30 && XOS_GLES < 30
        /*
         * Desktop attribute zero aliases the legacy vertex command.
         * Newer profiles require knowledge of the original scalar type.
         */
        for (auto& component : current_) {
            component = 0;
        }
        if ((XOS_GLES || index != 0) && !enabled_) {
            gl.GetVertexAttribfv_(index, GL_CURRENT_VERTEX_ATTRIB, current_);
        }
#endif
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_SIZE, &size_);
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_TYPE, &type_);
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &normalized_);
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &buffer_);
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &stride_);
        gl.GetVertexAttribPointerv_(index, GL_VERTEX_ATTRIB_ARRAY_POINTER, &pointer_);
#if XOS_GL >= 30 || XOS_GLES >= 30
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_INTEGER, &integer_);
#endif
#if XOS_GL >= 43
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_LONG, &long_);
#endif
#if XOS_GL >= 33 || XOS_GLES >= 30
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_ARRAY_DIVISOR, &divisor_);
#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_BINDING, &binding_);
        gl.GetVertexAttribiv_(index, GL_VERTEX_ATTRIB_RELATIVE_OFFSET, &relative_);
#endif
    }

    /**
     * @brief Reconstructs a legacy pointer using its original source.
     * @param gl Current dispatch table.
     * @param index Generic attribute location.
     */
    void ApplyPointer(const Dispatch& gl, GLuint index) const noexcept {
        gl.BindBuffer_(GL_ARRAY_BUFFER, buffer_);
#if XOS_GL >= 43
        if (long_) {
            gl.VertexAttribLPointer_(index, size_, type_, stride_, pointer_);
        } else
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
            if (integer_) {
            gl.VertexAttribIPointer_(index, size_, type_, stride_, pointer_);
        } else
#endif
        {
            gl.VertexAttribPointer_(index, size_, type_, normalized_, stride_, pointer_);
        }
#if XOS_GL >= 33 || XOS_GLES >= 30
        gl.VertexAttribDivisor_(index, divisor_);
#endif
    }

#if XOS_GL >= 43 || XOS_GLES >= 31
    /**
     * @brief Restores separate formats before shared buffer slots are rebound.
     * @param gl Current dispatch table.
     * @param index Generic attribute location.
     */
    void ApplyFormat(const Dispatch& gl, GLuint index) const noexcept {
#if XOS_GL >= 43
        if (long_) {
            gl.VertexAttribLFormat_(index, size_, type_, relative_);
        } else
#endif
            if (integer_) {
            gl.VertexAttribIFormat_(index, size_, type_, relative_);
        } else {
            gl.VertexAttribFormat_(index, size_, type_, normalized_, relative_);
        }
        gl.VertexAttribBinding_(index, binding_);
    }
#endif

    /**
     * @brief Compares attribute state without reading its buffer.
     * @param other Readback from the same location.
     * @return True if every attribute parameter matches.
     */
    bool operator==(const VertexInput& other) const noexcept = default;
};
}
#endif
#endif
