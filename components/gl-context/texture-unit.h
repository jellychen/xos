/**
 * @file texture-unit.h
 * @brief Bindings selected by the active texture unit.
 */

#ifndef XOS_GL_CONTEXT_TEXTURE_UNIT_H
#define XOS_GL_CONTEXT_TEXTURE_UNIT_H

#include <xos-gl-profile.h>

#if XOS_GLES != 10
namespace XOS::GL::Detail {
/**
 * @brief Bindings selected by the active texture unit.
 */

struct TextureUnit {
    /**
     * @brief Compares all captured members without inspecting padding.
     * @param other Reference value from the same native context.
     * @return True when the members match.
     */
    bool operator==(const TextureUnit& other) const noexcept = default;

#if XOS_GL >= 11
    /**
     * @brief 1D texture object.
     */
    GLint texture_1d_{};
#endif
#if XOS_GL >= 11 || XOS_GLES
    /**
     * @brief 2D texture object.
     */
    GLint texture_2d_{};
#endif
#if XOS_GL >= 12 || XOS_GLES >= 30
    /**
     * @brief 3D texture object.
     */
    GLint texture_3d_{};
#endif
#if XOS_GL >= 13 || XOS_GLES >= 20
    /**
     * @brief CUBE_MAP texture object.
     */
    GLint texture_cube_map_{};
#endif
#if XOS_GL >= 30
    /**
     * @brief 1D_ARRAY texture object.
     */
    GLint texture_1d_array_{};
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief 2D_ARRAY texture object.
     */
    GLint texture_2d_array_{};
#endif
#if XOS_GL >= 31
    /**
     * @brief RECTANGLE texture object.
     */
    GLint texture_rectangle_{};
#endif
#if XOS_GL >= 31 || XOS_GLES >= 32
    /**
     * @brief BUFFER texture object.
     */
    GLint texture_buffer_{};
#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
    /**
     * @brief 2D_MULTISAMPLE texture object.
     */
    GLint texture_2d_multisample_{};
#endif
#if XOS_GL >= 32 || XOS_GLES >= 32
    /**
     * @brief 2D_MULTISAMPLE_ARRAY texture object.
     */
    GLint texture_2d_multisample_array_{};
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
    /**
     * @brief CUBE_MAP_ARRAY texture object.
     */
    GLint texture_cube_map_array_{};
#endif
#if XOS_GL >= 33 || XOS_GLES >= 30
    /**
     * @brief Sampler object.
     */
    GLint sampler_{};
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Per-unit matrix and 2D texturing.
     */
    bool      fixed_{};
    GLfloat   matrix_[16]{};
    GLboolean enabled_{};
#endif
};
}
#endif
#endif
