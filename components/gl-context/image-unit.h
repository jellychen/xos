/**
 * @file image-unit.h
 * @brief Shader image binding including its subresource.
 */

#ifndef XOS_GL_CONTEXT_IMAGE_UNIT_H
#define XOS_GL_CONTEXT_IMAGE_UNIT_H

#include <xos-gl-profile.h>

#if XOS_GL >= 42 || XOS_GLES >= 31
namespace XOS::GL::Detail {
/**
 * @brief Shader image binding including its subresource.
 */

struct ImageUnit {
    /**
     * @brief Compares all captured members without inspecting padding.
     * @param other Reference value from the same native context.
     * @return True when the members match.
     */
    bool operator==(const ImageUnit& other) const noexcept = default;

    /**
     * @brief name of the bound image.
     */
    GLint name_{};
    /**
     * @brief level of the bound image.
     */
    GLint level_{};
    /**
     * @brief layered of the bound image.
     */
    GLint layered_{};
    /**
     * @brief layer of the bound image.
     */
    GLint layer_{};
    /**
     * @brief access of the bound image.
     */
    GLint access_{};
    /**
     * @brief format of the bound image.
     */
    GLint format_{};
};
}
#endif
#endif
