/**
 * @file volume-cache.h
 * @brief Context-local immutable voxel, placement and transfer data.
 */
#ifndef NXR_RENDER_GLES_VOLUME_CACHE_H
#define NXR_RENDER_GLES_VOLUME_CACHE_H

#include "../../volume-draw.h"
#include "../../../core/pixel-size.h"
#include "api.h"
#include "volume-program.h"

#include <glm/gtc/type_ptr.hpp>
#include <array>
#include <map>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Use with a current GLES context. Weak identities release resources after the last draw.
 */
class GlesVolumeCache final {
public:

    /**
     * @brief Release expired uploads or all objects when closing the context.
     * @param api Current device function table.
     * @param all Delete even resources whose source node is still live.
     */
    void Collect(const GlesApi& api, bool all = false) {
        std::erase_if(fields_, [&](const auto& entry) {
            if (!all && !entry.first.expired()) {
                return false;
            }
            api.gl_delete_textures_(1, &entry.second.first);
            return true;
        });
        std::erase_if(batches_, [&](const auto& entry) {
            if (!all && !entry.first.expired()) {
                return false;
            }
            DeleteBatch(api, entry.second);
            return true;
        });
    }

    /**
     * @brief Trace the opaque placements into the active scene or its retained projection.
     * @param api Current device function table.
     * @param program Linked classification with the scene and clip blocks bound.
     * @param packet Immutable node data, shared between cameras.
     * @param clip Current jittered local-to-clip transform.
     * @param size Physical dimensions of the active target.
     * @throws std::runtime_error On allocation or texture upload failure.
     */
    void Draw(
        const GlesApi&                           api,
        const GlesVolumeProgram&                 program,
        const std::shared_ptr<const VolumeDraw>& packet,
        const Matrix&                            clip,
        PixelSize                                size) {
        const auto& draw = *packet;
        if (draw.transforms_.empty() || glm::determinant(glm::dmat4(clip)) == 0) {
            return;
        }

        /*
         * Changing interpolation does not change the grid allocation. Texture
         * state is private to the device, and samplers are reset on host handoff.
         */
        api.gl_active_texture_(GL_TEXTURE0);
        auto& [field, currentFilter] = fields_[draw.samples_];
        if (!field) {
            UploadField(api, draw, field);
        }
        api.gl_bind_texture_(GL_TEXTURE_3D, field);
        const auto filter = draw.settings_.z ? GL_LINEAR : GL_NEAREST;
        if (filter != currentFilter) {
            api.gl_tex_parameteri_(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, filter);
            api.gl_tex_parameteri_(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, filter);
            currentFilter = filter;
        }
        api.gl_active_texture_(GL_TEXTURE1);
        auto& batch = batches_[packet];
        if (!batch[0]) {
            UploadBatch(api, draw, batch);
        }
        api.gl_bind_vertex_array_(batch[0]);
        api.gl_bind_texture_(GL_TEXTURE_2D, batch[2]);

        /*
         * Form the homogeneous direction before rounding the inverse to avoid
         * subtracting almost coincident positions for a distant instance.
         */
        const auto inv = glm::inverse(glm::dmat4(clip));
        Matrix     direction{0};
        for (int column : {0, 1, 3}) {
            direction[column] = inv[2] * inv[column].w - inv[column] * inv[2].w;
        }
        api.gl_use_program_(program.name_);
        api.gl_uniform_matrix4fv_(program.projection_, 1, GL_FALSE, glm::value_ptr(clip));
        api.gl_uniform_matrix4fv_(program.inverse_, 1, GL_FALSE, glm::value_ptr(Matrix(inv)));
        api.gl_uniform_matrix4fv_(program.direction_, 1, GL_FALSE, glm::value_ptr(direction));
        api.gl_uniform4f_(
            program.raster_, 2.f / size.width_, 2.f / size.height_, draw.range_.y, draw.range_.z);
        api.gl_uniform4f_(
            program.shift_, draw.offset_.x, draw.offset_.y, draw.offset_.z, draw.range_.x);
        api.gl_uniform4f_(
            program.span_,
            draw.span_.x,
            draw.span_.y,
            draw.span_.z,
            draw.colors_.empty() ? 0.f : float(draw.colors_[0].size()));
        api.gl_uniform2f_(program.intervals_, float(draw.settings_.y), float(draw.settings_.w));
        api.gl_draw_arrays_instanced_(
            GL_TRIANGLE_STRIP, 0, 4, GLsizei(draw.transforms_.size() / 2));
    }

private:

    /**
     * @brief Store a normalized byte texture only when every sample is exactly representable.
     * @param api Current device function table.
     * @param draw Scalar grid and dimensions.
     * @param field Receives the texture name only on success.
     * @throws std::runtime_error When the driver rejects the upload.
     */
    static void UploadField(const GlesApi& api, const VolumeDraw& draw, GLuint& field) {
        const auto  bytes = draw.PackSamples();
        const void* data =
            bytes.empty() ? static_cast<const void*>(draw.samples_->data()) : bytes.data();
        const auto size = draw.size_;
        api.gl_gen_textures_(1, &field);
        api.gl_bind_texture_(GL_TEXTURE_3D, field);
        api.gl_pixel_storei_(GL_UNPACK_ALIGNMENT, 1);
        api.gl_tex_image3_d_(
            GL_TEXTURE_3D,
            0,
            bytes.empty() ? GL_R32F : GL_R8,
            size.x,
            size.y,
            size.z,
            0,
            GL_RED,
            bytes.empty() ? GL_FLOAT : GL_UNSIGNED_BYTE,
            data);
        for (const auto axis : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) {
            api.gl_tex_parameteri_(GL_TEXTURE_3D, axis, GL_CLAMP_TO_EDGE);
        }
        if (!field || api.gl_get_error_() != GL_NO_ERROR) {
            api.gl_delete_textures_(1, &field);
            field = 0;
            throw std::runtime_error("GLES scalar texture upload failed");
        }
    }

    /**
     * @brief Release the VAO before its transform buffer and color ramp.
     * @param api Current device function table.
     * @param batch Vertex array, instance buffer and transfer texture names.
     */
    static void DeleteBatch(const GlesApi& api, const std::array<GLuint, 3>& batch) {
        api.gl_delete_vertex_arrays_(1, &batch[0]);
        api.gl_delete_buffers_(1, &batch[1]);
        api.gl_delete_textures_(1, &batch[2]);
    }

    /**
     * @brief Upload two affine matrices per placement and one optional transfer curve.
     * @param api Current device function table.
     * @param draw Immutable placement and transfer snapshot.
     * @param batch Receives VAO, buffer and texture names in that order.
     * @throws std::runtime_error On incomplete allocation.
     */
    static void
    UploadBatch(const GlesApi& api, const VolumeDraw& draw, std::array<GLuint, 3>& batch) {
        api.gl_gen_vertex_arrays_(1, &batch[0]);
        api.gl_bind_vertex_array_(batch[0]);
        api.gl_gen_buffers_(1, &batch[1]);
        api.gl_bind_buffer_(GL_ARRAY_BUFFER, batch[1]);
        api.gl_buffer_data_(
            GL_ARRAY_BUFFER,
            draw.transforms_.size() * sizeof(Matrix),
            draw.transforms_.data(),
            GL_STATIC_DRAW);
        for (GLuint i = 0; i < 8; ++i) {
            api.gl_enable_vertex_attrib_array_(i);
            api.gl_vertex_attrib_pointer_(
                i,
                4,
                GL_FLOAT,
                GL_FALSE,
                2 * sizeof(Matrix),
                reinterpret_cast<const void*>(i * sizeof(glm::vec4)));
            api.gl_vertex_attrib_divisor_(i, 1);
        }

        /*
         * The grayscale branch never reads a ramp but a live sampler
         * still needs a complete texture on all GLES drivers.
         */
        api.gl_gen_textures_(1, &batch[2]);
        api.gl_bind_texture_(GL_TEXTURE_2D, batch[2]);
        if (draw.colors_.empty()) {
            api.gl_tex_image2_d_(
                GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        for (std::size_t i = 0; i < draw.colors_.size(); ++i) {
            const auto& level = draw.colors_[i];
            api.gl_tex_image2_d_(
                GL_TEXTURE_2D,
                GLint(i),
                GL_RGBA32F,
                GLsizei(level.size()),
                1,
                0,
                GL_RGBA,
                GL_FLOAT,
                level.data());
        }
        api.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        api.gl_tex_parameteri_(
            GL_TEXTURE_2D,
            GL_TEXTURE_MIN_FILTER,
            draw.colors_.size() > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        api.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        if (!batch[0] || !batch[1] || !batch[2] || api.gl_get_error_() != GL_NO_ERROR) {
            DeleteBatch(api, batch);
            batch = {};
            throw std::runtime_error("GLES volume placement or transfer upload failed");
        }
    }

    /**
     * @brief Keep the texture name and last filter together across edits of the sampling controls.
     */
    std::map<
        std::weak_ptr<const std::vector<float>>,
        std::pair<GLuint, GLint>,
        std::owner_less<void>>
        fields_;

    /**
     * @brief Each immutable edit owns an instance array, buffer and transfer texture.
     */
    std::map<std::weak_ptr<const VolumeDraw>, std::array<GLuint, 3>, std::owner_less<void>>
        batches_;
};

}  // namespace XOS::Nerion::Detail
#endif
