/**
 * @file vertex-binding.h
 * @brief Independent VAO buffer slots on GL 4.3 and ES 3.1 or later.
 */

#ifndef XOS_GL_CONTEXT_VERTEX_BINDING_H
#define XOS_GL_CONTEXT_VERTEX_BINDING_H

#include "dispatch.h"

#if XOS_GL >= 43 || XOS_GLES >= 31
namespace XOS::GL::Detail {

/**
 * @brief A shared source for any number of vertex attributes.
 */
struct VertexBinding {
    /**
     * @brief Buffer name, byte stride and instance step rate.
     */
    GLint buffer_{}, stride_{}, divisor_{};

    /**
     * @brief Byte offset from the beginning of the buffer.
     */
    GLint64 offset_{};

    /**
     * @brief Reads one slot independently of its consumers.
     * @param gl Current dispatch table.
     * @param index Binding slot within the selected VAO.
     */
    void Capture(const Dispatch& gl, GLuint index) noexcept {
        gl.GetIntegeri_v_(GL_VERTEX_BINDING_BUFFER, index, &buffer_);
        gl.GetInteger64i_v_(GL_VERTEX_BINDING_OFFSET, index, &offset_);
        gl.GetIntegeri_v_(GL_VERTEX_BINDING_STRIDE, index, &stride_);
        gl.GetIntegeri_v_(GL_VERTEX_BINDING_DIVISOR, index, &divisor_);
    }

    /**
     * @brief Restores the source after any legacy pointer calls.
     * @param gl Current dispatch table.
     * @param index Binding slot within the selected VAO.
     */
    void Apply(const Dispatch& gl, GLuint index) const noexcept {
        gl.BindVertexBuffer_(index, buffer_, static_cast<GLintptr>(offset_), stride_);
        gl.VertexBindingDivisor_(index, divisor_);
    }

    /**
     * @brief Compares binding parameters.
     * @param other Readback from the same slot.
     * @return True if every source parameter matches.
     */
    bool operator==(const VertexBinding& other) const noexcept = default;
};
}
#endif
#endif
