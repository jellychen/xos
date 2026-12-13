/**
 * @file raster-state.h
 * @brief Profile-dependent hints, fixed function and raster settings.
 */

#ifndef XOS_GL_CONTEXT_RASTER_STATE_H
#define XOS_GL_CONTEXT_RASTER_STATE_H

#include "dispatch.h"

#include <vector>

namespace XOS::GL::Detail {

/**
 * @brief State independent of the bound program and vertex array.
 */
struct RasterState {
#if XOS_GL || XOS_GLES == 11
    /**
     * @brief Line antialiasing quality.
     */
    GLint line_smooth_hint_{};

#endif
#if XOS_GL
    /**
     * @brief Polygon antialiasing quality.
     */
    GLint polygon_smooth_hint_{};

#endif
#if XOS_GL >= 13
    /**
     * @brief Texture compression quality.
     */
    GLint texture_compression_hint_{};

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Fixed function quality hints.
     */
    GLint perspective_correction_hint_{};
    GLint point_smooth_hint_{};
    GLint fog_hint_{};

#endif
#if XOS_GL >= 20
    /**
     * @brief Origin of generated point coordinates.
     */
    GLint point_sprite_coord_origin_{};

#endif
#if XOS_GL >= 30
    /**
     * @brief Pixel readback clamp mode.
     */
    GLint clamp_read_color_{};

#endif
#if XOS_GL >= 42
    /**
     * @brief Block dimensions and byte counts for compressed pixel transfers.
     */
    GLint pack_compressed_block_width_{};
    GLint pack_compressed_block_height_{};
    GLint pack_compressed_block_depth_{};
    GLint pack_compressed_block_size_{};
    GLint unpack_compressed_block_width_{};
    GLint unpack_compressed_block_height_{};
    GLint unpack_compressed_block_depth_{};
    GLint unpack_compressed_block_size_{};

#endif
#if XOS_GL >= 32
    /**
     * @brief Flat shading vertex convention.
     */
    GLint provoking_{};
#endif
#if XOS_GL >= 14 || XOS_GLES == 11
    /**
     * @brief Point fade threshold in pixels.
     */
    GLfloat fade_{};
#endif
#if (XOS_GL >= 14 && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Point size limits and distance attenuation coefficients.
     */
    GLfloat minimum_{}, maximum_{}, attenuation_[3]{};
#endif
#if XOS_GLES == 11
    /**
     * @brief Embedded point size, line smoothing and logic operation.
     */
    GLfloat   point_{};
    GLboolean smooth_{}, logic_{};
    GLint     op_{};
#endif
#if (XOS_GL >= 13 && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Texture coordinate array selector independent of active server texture.
     */
    GLint client_texture_{};
#endif
#if (XOS_GL >= 12 && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Rescale normals when transforming fixed function geometry.
     */
    GLboolean rescale_{};
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Per-light enable flags, global ambient color and fog parameters.
     */
    std::vector<GLboolean> lights_;
    GLfloat                ambient_[4]{};
    GLint                  fog_mode_{};
    GLfloat                density_{}, start_{}, end_{}, color_[4]{};
#endif
#if XOS_GLES == 32
    /**
     * @brief Default primitive bounding box, minimum and maximum clip coordinates.
     */
    GLfloat box_[8]{};
#endif

    /**
     * @brief Reads the selectors legal for this profile.
     * @param gl Dispatch table for the current native context.
     * @throws std::bad_alloc If storage for per-light flags cannot grow.
     */
    void Capture([[maybe_unused]] const Dispatch& gl) {
#if XOS_GL || XOS_GLES == 11
        gl.GetIntegerv_(GL_LINE_SMOOTH_HINT, &line_smooth_hint_);

#endif
#if XOS_GL
        gl.GetIntegerv_(GL_POLYGON_SMOOTH_HINT, &polygon_smooth_hint_);

#endif
#if XOS_GL >= 13
        gl.GetIntegerv_(GL_TEXTURE_COMPRESSION_HINT, &texture_compression_hint_);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        gl.GetIntegerv_(GL_PERSPECTIVE_CORRECTION_HINT, &perspective_correction_hint_);
        gl.GetIntegerv_(GL_POINT_SMOOTH_HINT, &point_smooth_hint_);
        gl.GetIntegerv_(GL_FOG_HINT, &fog_hint_);

#endif
#if XOS_GL >= 20
        gl.GetIntegerv_(GL_POINT_SPRITE_COORD_ORIGIN, &point_sprite_coord_origin_);

#endif
#if XOS_GL >= 30
        gl.GetIntegerv_(GL_CLAMP_READ_COLOR, &clamp_read_color_);

#endif
#if XOS_GL >= 42
        gl.GetIntegerv_(GL_PACK_COMPRESSED_BLOCK_WIDTH, &pack_compressed_block_width_);
        gl.GetIntegerv_(GL_PACK_COMPRESSED_BLOCK_HEIGHT, &pack_compressed_block_height_);
        gl.GetIntegerv_(GL_PACK_COMPRESSED_BLOCK_DEPTH, &pack_compressed_block_depth_);
        gl.GetIntegerv_(GL_PACK_COMPRESSED_BLOCK_SIZE, &pack_compressed_block_size_);
        gl.GetIntegerv_(GL_UNPACK_COMPRESSED_BLOCK_WIDTH, &unpack_compressed_block_width_);
        gl.GetIntegerv_(GL_UNPACK_COMPRESSED_BLOCK_HEIGHT, &unpack_compressed_block_height_);
        gl.GetIntegerv_(GL_UNPACK_COMPRESSED_BLOCK_DEPTH, &unpack_compressed_block_depth_);
        gl.GetIntegerv_(GL_UNPACK_COMPRESSED_BLOCK_SIZE, &unpack_compressed_block_size_);

#endif
#if XOS_GL >= 32
        gl.GetIntegerv_(GL_PROVOKING_VERTEX, &provoking_);
#endif
#if XOS_GL >= 14 || XOS_GLES == 11
        gl.GetFloatv_(GL_POINT_FADE_THRESHOLD_SIZE, &fade_);
#endif
#if (XOS_GL >= 14 && XOS_GL <= 30) || XOS_GLES == 11
        gl.GetFloatv_(GL_POINT_SIZE_MIN, &minimum_);
        gl.GetFloatv_(GL_POINT_SIZE_MAX, &maximum_);
        gl.GetFloatv_(GL_POINT_DISTANCE_ATTENUATION, attenuation_);
#endif
#if XOS_GLES == 11
        gl.GetFloatv_(GL_POINT_SIZE, &point_);
        smooth_ = gl.IsEnabled_(GL_LINE_SMOOTH);
        logic_  = gl.IsEnabled_(GL_COLOR_LOGIC_OP);
        gl.GetIntegerv_(GL_LOGIC_OP_MODE, &op_);
#endif
#if (XOS_GL >= 13 && XOS_GL <= 30) || XOS_GLES == 11
        gl.GetIntegerv_(GL_CLIENT_ACTIVE_TEXTURE, &client_texture_);
#endif
#if (XOS_GL >= 12 && XOS_GL <= 30) || XOS_GLES == 11
        rescale_ = gl.IsEnabled_(GL_RESCALE_NORMAL);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        GLint count = 0;
        gl.GetFloatv_(GL_LIGHT_MODEL_AMBIENT, ambient_);
        gl.GetIntegerv_(GL_MAX_LIGHTS, &count);
        lights_.resize(count);
        for (GLuint i = 0; i < lights_.size(); ++i) {
            lights_[i] = gl.IsEnabled_(GL_LIGHT0 + i);
        }
        gl.GetIntegerv_(GL_FOG_MODE, &fog_mode_);
        gl.GetFloatv_(GL_FOG_DENSITY, &density_);
        gl.GetFloatv_(GL_FOG_START, &start_);
        gl.GetFloatv_(GL_FOG_END, &end_);
        gl.GetFloatv_(GL_FOG_COLOR, color_);
#endif
#if XOS_GLES == 32
        gl.GetFloatv_(GL_PRIMITIVE_BOUNDING_BOX, box_);
#endif
    }

    /**
     * @brief Restores profile-specific settings without changing object bindings.
     * @param gl Dispatch table for the current native context.
     */
    void Apply([[maybe_unused]] const Dispatch& gl) const noexcept {
#if XOS_GL || XOS_GLES == 11
        gl.Hint_(GL_LINE_SMOOTH_HINT, line_smooth_hint_);

#endif
#if XOS_GL
        gl.Hint_(GL_POLYGON_SMOOTH_HINT, polygon_smooth_hint_);

#endif
#if XOS_GL >= 13
        gl.Hint_(GL_TEXTURE_COMPRESSION_HINT, texture_compression_hint_);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        gl.Hint_(GL_PERSPECTIVE_CORRECTION_HINT, perspective_correction_hint_);
        gl.Hint_(GL_POINT_SMOOTH_HINT, point_smooth_hint_);
        gl.Hint_(GL_FOG_HINT, fog_hint_);

#endif
#if XOS_GL >= 20
        gl.PointParameteri_(GL_POINT_SPRITE_COORD_ORIGIN, point_sprite_coord_origin_);

#endif
#if XOS_GL >= 30
        gl.ClampColor_(GL_CLAMP_READ_COLOR, clamp_read_color_);

#endif
#if XOS_GL >= 42
        gl.PixelStorei_(GL_PACK_COMPRESSED_BLOCK_WIDTH, pack_compressed_block_width_);
        gl.PixelStorei_(GL_PACK_COMPRESSED_BLOCK_HEIGHT, pack_compressed_block_height_);
        gl.PixelStorei_(GL_PACK_COMPRESSED_BLOCK_DEPTH, pack_compressed_block_depth_);
        gl.PixelStorei_(GL_PACK_COMPRESSED_BLOCK_SIZE, pack_compressed_block_size_);
        gl.PixelStorei_(GL_UNPACK_COMPRESSED_BLOCK_WIDTH, unpack_compressed_block_width_);
        gl.PixelStorei_(GL_UNPACK_COMPRESSED_BLOCK_HEIGHT, unpack_compressed_block_height_);
        gl.PixelStorei_(GL_UNPACK_COMPRESSED_BLOCK_DEPTH, unpack_compressed_block_depth_);
        gl.PixelStorei_(GL_UNPACK_COMPRESSED_BLOCK_SIZE, unpack_compressed_block_size_);

#endif
#if XOS_GL >= 32
        gl.ProvokingVertex_(provoking_);
#endif
#if XOS_GL >= 14 || XOS_GLES == 11
        gl.PointParameterf_(GL_POINT_FADE_THRESHOLD_SIZE, fade_);
#endif
#if (XOS_GL >= 14 && XOS_GL <= 30) || XOS_GLES == 11
        gl.PointParameterf_(GL_POINT_SIZE_MIN, minimum_);
        gl.PointParameterf_(GL_POINT_SIZE_MAX, maximum_);
        gl.PointParameterfv_(GL_POINT_DISTANCE_ATTENUATION, attenuation_);
#endif
#if XOS_GLES == 11
        gl.PointSize_(point_);
        (smooth_ ? gl.Enable_ : gl.Disable_)(GL_LINE_SMOOTH);
        (logic_ ? gl.Enable_ : gl.Disable_)(GL_COLOR_LOGIC_OP);
        gl.LogicOp_(op_);
#endif
#if (XOS_GL >= 13 && XOS_GL <= 30) || XOS_GLES == 11
        gl.ClientActiveTexture_(client_texture_);
#endif
#if (XOS_GL >= 12 && XOS_GL <= 30) || XOS_GLES == 11
        (rescale_ ? gl.Enable_ : gl.Disable_)(GL_RESCALE_NORMAL);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        for (GLuint i = 0; i < lights_.size(); ++i) {
            (lights_[i] ? gl.Enable_ : gl.Disable_)(GL_LIGHT0 + i);
        }
        gl.LightModelfv_(GL_LIGHT_MODEL_AMBIENT, ambient_);
        gl.Fogf_(GL_FOG_MODE, static_cast<GLfloat>(fog_mode_));
        gl.Fogf_(GL_FOG_DENSITY, density_);
        gl.Fogf_(GL_FOG_START, start_);
        gl.Fogf_(GL_FOG_END, end_);
        gl.Fogfv_(GL_FOG_COLOR, color_);
#endif
#if XOS_GLES == 32
        gl.PrimitiveBoundingBox_(
            box_[0], box_[1], box_[2], box_[3], box_[4], box_[5], box_[6], box_[7]);
#endif
    }

    /**
     * @brief Compares all tracked values with a second readback.
     * @param other Values read after replay.
     * @return True if all fields match.
     */
    bool operator==(const RasterState& other) const noexcept = default;
};
}
#endif
