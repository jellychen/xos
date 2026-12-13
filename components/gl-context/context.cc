/**
 * @file context.cc
 * @brief Captures and reapplies state available in the selected GL profile.
 */

#include "context.h"

#include "buffer-range.h"
#include "dispatch.h"
#include "draw-output.h"
#include "image-unit.h"
#include "raster-state.h"
#include "texture-unit.h"
#include "vertex-binding.h"
#include "vertex-constant.h"
#include "vertex-input.h"

#include <array>
#include <string_view>
#include <vector>

namespace XOS::GL {

namespace Detail {

/**
 * @brief Only state supported by the configured API is stored.
 */
class Snapshot : public Dispatch {
public:

    /**
     * @brief Compares all tracked state including variable-length tables.
     * @param other Independent readback of the same context.
     * @return True if the snapshot was reproduced exactly.
     */
    bool operator==(const Snapshot& other) const noexcept = default;

    /**
     * @brief Applies one non-indexed capability.
     * @param capability Server capability.
     * @param enabled Saved boolean value.
     */
    void SetEnabled(GLenum capability, GLboolean enabled) const noexcept {
        if (enabled) {
            Enable_(capability);
        } else {
            Disable_(capability);
        }
    }

    /**
     * @brief Prevents replay within an operation that cannot be restarted losslessly.
     * @return True when no supported query or feedback capture is active.
     */
    bool IsIdle() const noexcept {
#if XOS_GLES >= 31
        /*
         * EGL may return addresses for a newer API than the current context.
         * Do not probe optional state until the driver confirms this ES version.
         */
        const auto* version = GetString_(GL_VERSION);
        if (!version) {
            return false;
        }
        const std::string_view     text(reinterpret_cast<const char*>(version));
        constexpr std::string_view kPrefix = "OpenGL ES 3.";
        if (!text.starts_with(kPrefix) || text.size() <= kPrefix.size() ||
            text[kPrefix.size()] < '0' + XOS_GLES % 10 || text[kPrefix.size()] > '9') {
            return false;
        }
#endif
#if XOS_GL >= 40 || XOS_GLES >= 30
        GLboolean active = GL_FALSE;
#if XOS_GL == 40 || XOS_GL == 41
        GetBooleanv_(GL_TRANSFORM_FEEDBACK_BUFFER_ACTIVE, &active);
#else
        GetBooleanv_(GL_TRANSFORM_FEEDBACK_ACTIVE, &active);
#endif
        if (active) {
            return false;
        }
#endif
#if XOS_GL_HAS_QUERY
        for (GLenum target : kQueryTargets) {
            GLint current = 0;
            GetQueryiv_(target, GL_CURRENT_QUERY, &current);
            if (current) {
                return false;
            }
#if XOS_GL_HAS_INDEXED_QUERY
            /*
             * Stream zero was checked above. Other streams can run independently.
             */
            if (target == GL_PRIMITIVES_GENERATED ||
                target == GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN) {
                GLint streams = 0;
                GetIntegerv_(GL_MAX_VERTEX_STREAMS, &streams);
                for (GLint stream = 1; stream < streams; ++stream) {
                    GetQueryIndexediv_(target, stream, GL_CURRENT_QUERY, &current);
                    if (current) {
                        return false;
                    }
                }
            }
#endif
        }
#endif
        return true;
    }

#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief Reads each supported binding point without rebinding buffers.
     * @param ranges Destination indexed by binding point.
     * @param limit Maximum binding count token.
     * @param binding Indexed object name token.
     * @param start Byte offset token.
     * @param size Byte length token.
     * @throws std::bad_alloc If the table cannot grow.
     */
    void CaptureRanges(
        std::vector<Detail::BufferRange>& ranges,
        GLenum                            limit,
        GLenum                            binding,
        GLenum                            start,
        GLenum                            size) {
        GLint count = 0;
        GetIntegerv_(limit, &count);
        ranges.resize(count);
        for (GLuint i = 0; i < ranges.size(); ++i) {
            auto& range = ranges[i];
            GetIntegeri_v_(binding, i, &range.name_);
#if XOS_GL >= 32 || XOS_GLES >= 30
            GLint64 offset = 0, length = 0;
            GetInteger64i_v_(start, i, &offset);
            GetInteger64i_v_(size, i, &length);
#else
            GLint offset = 0, length = 0;
            GetIntegeri_v_(start, i, &offset);
            GetIntegeri_v_(size, i, &length);
#endif
            range.start_ = offset;
            range.size_  = length;
        }
    }

    /**
     * @brief Restores indexed bindings before the generic target binding.
     * @param ranges Saved intervals in binding order.
     * @param target Buffer target.
     */
    void RestoreRanges(const std::vector<Detail::BufferRange>& ranges, GLenum target)
        const noexcept {
        for (GLuint i = 0; i < ranges.size(); ++i) {
            const auto& range = ranges[i];
            if (range.name_ && range.size_ > 0) {
                BindBufferRange_(target, i, range.name_, range.start_, range.size_);
            } else {
                BindBufferBase_(target, i, range.name_);
            }
        }
    }
#endif
    /**
     * @brief Enable bits for blend, depth test, cull face, scissor test, stencil test, dither.
     */
    GLboolean blend_{};
    GLboolean depth_test_{};
    GLboolean cull_face_{};
    GLboolean scissor_test_{};
    GLboolean stencil_test_{};
    GLboolean dither_{};

#if XOS_GL >= 11 || XOS_GLES
    /**
     * @brief Enable bits for polygon offset fill.
     */
    GLboolean polygon_offset_fill_{};

#endif
#if XOS_GL >= 13 || XOS_GLES
    /**
     * @brief Enable bits for sample alpha to coverage, sample coverage.
     */
    GLboolean sample_alpha_to_coverage_{};
    GLboolean sample_coverage_{};

#endif
#if XOS_GL
    /**
     * @brief Enable bits for line smooth, polygon smooth.
     */
    GLboolean line_smooth_{};
    GLboolean polygon_smooth_{};

#endif
#if XOS_GL >= 11
    /**
     * @brief Enable bits for polygon offset line, polygon offset point, color logic op.
     */
    GLboolean polygon_offset_line_{};
    GLboolean polygon_offset_point_{};
    GLboolean color_logic_op_{};

#endif
#if XOS_GL >= 13 || XOS_GLES == 11
    /**
     * @brief Enable bits for multisample, sample alpha to one.
     */
    GLboolean multisample_{};
    GLboolean sample_alpha_to_one_{};

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Enable bits for alpha test, lighting, fog, normalize, color material, point smooth.
     */
    GLboolean alpha_test_{};
    GLboolean lighting_{};
    GLboolean fog_{};
    GLboolean normalize_{};
    GLboolean color_material_{};
    GLboolean point_smooth_{};

#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief Enable bits for rasterizer discard.
     */
    GLboolean rasterizer_discard_{};

#endif
#if XOS_GL >= 30
    /**
     * @brief Enable bits for framebuffer srgb.
     */
    GLboolean framebuffer_srgb_{};

#endif
#if XOS_GL >= 31
    /**
     * @brief Enable bits for primitive restart.
     */
    GLboolean primitive_restart_{};

#endif
#if XOS_GL >= 32
    /**
     * @brief Enable bits for depth clamp, program point size, texture cube map seamless.
     */
    GLboolean depth_clamp_{};
    GLboolean program_point_size_{};
    GLboolean texture_cube_map_seamless_{};

#endif
#if XOS_GL >= 43 || XOS_GLES >= 30
    /**
     * @brief Enable bits for primitive restart fixed index.
     */
    GLboolean primitive_restart_fixed_index_{};

#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
    /**
     * @brief Enable bits for sample shading.
     */
    GLboolean sample_shading_{};

#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
    /**
     * @brief Enable bits for sample mask.
     */
    GLboolean sample_mask_{};

#endif
    /**
     * @brief Window coordinates, clear values, write masks and face selection.
     */
    GLint     viewport_[4]{};
    GLint     scissor_box_[4]{};
    GLfloat   color_clear_value_[4]{};
    GLboolean color_writemask_[4]{};
    GLint     stencil_clear_value_{};
    GLboolean depth_writemask_{};
    GLint     depth_func_{};
    GLint     cull_face_mode_{};
    GLint     front_face_{};
    GLfloat   line_width_{};
    GLint     pack_alignment_{};
    GLint     unpack_alignment_{};

#if XOS_GL
    /**
     * @brief Desktop depth precision and point rasterization.
     */
    GLdouble depth_range_[2]{};
    GLdouble depth_clear_value_{};
    GLfloat  point_size_{};
    GLint    logic_op_mode_{};

#endif
#if XOS_GLES
    /**
     * @brief Embedded depth precision.
     */
    GLfloat depth_range_[2]{};
    GLfloat depth_clear_value_{};

#endif
#if XOS_GL >= 11 || XOS_GLES
    /**
     * @brief Polygon depth bias.
     */
    GLfloat polygon_offset_factor_{};
    GLfloat polygon_offset_units_{};

#endif
#if XOS_GL >= 13 || XOS_GLES
    /**
     * @brief Multisample coverage and inversion.
     */
    GLfloat   coverage_{};
    GLboolean invert_{};
#endif
#if XOS_GL >= 14 || XOS_GLES >= 20
    /**
     * @brief Constant blend color and independent alpha factors.
     */
    GLfloat blend_color_[4]{};
    GLint   blend_src_rgb_{};
    GLint   blend_dst_rgb_{};
    GLint   blend_src_alpha_{};
    GLint   blend_dst_alpha_{};

#endif
#if (XOS_GL && XOS_GL < 14) || XOS_GLES == 11
    /**
     * @brief Unified blend factors.
     */
    GLint blend_src_{};
    GLint blend_dst_{};

#endif
#if XOS_GL == 14 || XOS_GL == 15
    /**
     * @brief Unified blend equation.
     */
    GLint blend_equation_{};

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
    /**
     * @brief Programmable pipeline and separate blend equations.
     */
    GLint current_program_{};
    GLint blend_equation_rgb_{};
    GLint blend_equation_alpha_{};

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
    /**
     * @brief Stencil comparison, writes and operations for front or both faces.
     */
    GLint stencil_func_{};
    GLint stencil_ref_{};
    GLint stencil_value_mask_{};
    GLint stencil_writemask_{};
    GLint stencil_fail_{};
    GLint stencil_pass_depth_fail_{};
    GLint stencil_pass_depth_pass_{};

#endif
#if !(XOS_GL >= 20 || XOS_GLES >= 20)
    /**
     * @brief Stencil comparison, writes and operations for front or both faces.
     */
    GLint stencil_func_{};
    GLint stencil_ref_{};
    GLint stencil_value_mask_{};
    GLint stencil_writemask_{};
    GLint stencil_fail_{};
    GLint stencil_pass_depth_fail_{};
    GLint stencil_pass_depth_pass_{};

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
    /**
     * @brief Stencil comparison, writes and operations for back faces.
     */
    GLint stencil_back_func_{};
    GLint stencil_back_ref_{};
    GLint stencil_back_value_mask_{};
    GLint stencil_back_writemask_{};
    GLint stencil_back_fail_{};
    GLint stencil_back_pass_depth_fail_{};
    GLint stencil_back_pass_depth_pass_{};

#endif
#if XOS_GL || XOS_GLES >= 30
    /**
     * @brief Pixel transfer layout in rows, images or pixels.
     */
    GLint pack_row_length_{};
    GLint pack_skip_rows_{};
    GLint pack_skip_pixels_{};
    GLint unpack_row_length_{};
    GLint unpack_skip_rows_{};
    GLint unpack_skip_pixels_{};

#endif
#if XOS_GL >= 12 || XOS_GLES >= 30
    /**
     * @brief Pixel transfer layout in rows, images or pixels.
     */
    GLint unpack_image_height_{};
    GLint unpack_skip_images_{};

#endif
#if XOS_GL >= 12
    /**
     * @brief Pixel transfer layout in rows, images or pixels.
     */
    GLint pack_image_height_{};
    GLint pack_skip_images_{};

#endif
#if XOS_GL
    /**
     * @brief Pixel transfer layout in rows, images or pixels.
     */
    GLint pack_swap_bytes_{};
    GLint unpack_swap_bytes_{};
    GLint pack_lsb_first_{};
    GLint unpack_lsb_first_{};

#endif
#if XOS_GL >= 31
    /**
     * @brief Restart marker.
     */
    GLint primitive_restart_index_{};

#endif
#if XOS_GL >= 45
    /**
     * @brief Clip coordinate conventions.
     */
    GLint clip_origin_{};
    GLint clip_depth_mode_{};

#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
    /**
     * @brief Minimum per-sample shading fraction.
     */
    GLfloat min_sample_shading_value_{};

#endif
#if XOS_GL >= 41 || XOS_GLES >= 31
    /**
     * @brief Separable program pipeline.
     */
    GLint program_pipeline_binding_{};

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Fixed function comparison, shading and matrix selector.
     */
    GLint   shade_model_{};
    GLint   matrix_mode_{};
    GLfloat current_color_[4]{};
    GLfloat current_normal_[3]{};

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    /**
     * @brief Alpha test and top matrices in column-major order.
     */
    GLint   alpha_func_{};
    GLfloat alpha_ref_{}, model_[16]{}, projection_[16]{};
#endif
#if XOS_GL
    /**
     * @brief Front and back polygon modes.
     */
    GLint polygon_mode_[2]{};
#endif
    /**
     * @brief All server texture units.
     */
    std::vector<Detail::TextureUnit> units_;
#if XOS_GL >= 13 || XOS_GLES
    /**
     * @brief Original server texture selector.
     */
    GLint active_texture_{};
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief Vertex array and split framebuffer bindings.
     */
    GLint vertex_array_binding_{};
    GLint draw_framebuffer_binding_{};
    GLint read_framebuffer_binding_{};

#endif
#if XOS_GLES == 20
    /**
     * @brief Unified framebuffer.
     */
    GLint framebuffer_binding_{};

#endif
#if XOS_GL >= 30 || XOS_GLES >= 20
    /**
     * @brief Renderbuffer object.
     */
    GLint renderbuffer_binding_{};

#endif
#if XOS_GL >= 40 || XOS_GLES >= 30
    /**
     * @brief Inactive feedback object.
     */
    GLint transform_feedback_binding_{};

#endif
#if XOS_GL >= 31 || XOS_GLES >= 30
    /**
     * @brief Indexed uniform buffers.
     */
    std::vector<Detail::BufferRange> uniform_ranges_;
#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
    /**
     * @brief Indexed atomic_counter buffers.
     */
    std::vector<Detail::BufferRange> atomic_counter_ranges_;
#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
    /**
     * @brief Indexed shader_storage buffers.
     */
    std::vector<Detail::BufferRange> shader_storage_ranges_;
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief Indexed transform_feedback buffers.
     */
    std::vector<Detail::BufferRange> transform_feedback_ranges_;
#endif
#if XOS_GL >= 15 || XOS_GLES >= 11
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint array_buffer_binding_{};

#endif
#if XOS_GL >= 21 || XOS_GLES >= 30
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint pixel_pack_buffer_binding_{};
    GLint pixel_unpack_buffer_binding_{};

#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint transform_feedback_buffer_binding_{};

#endif
#if XOS_GL >= 31 || XOS_GLES >= 30
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint copy_read_buffer_{};
    GLint copy_write_buffer_{};
    GLint uniform_buffer_binding_{};

#endif
#if XOS_GL >= 40 || XOS_GLES >= 31
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint draw_indirect_buffer_binding_{};

#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint atomic_counter_buffer_binding_{};

#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint dispatch_indirect_buffer_binding_{};
    GLint shader_storage_buffer_binding_{};

#endif
#if XOS_GL >= 44
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint query_buffer_binding_{};

#endif
#if XOS_GL >= 46
    /**
     * @brief Generic bindings restored after indexed bindings.
     */
    GLint parameter_buffer_binding_{};

#endif
#if XOS_GL >= 15 || XOS_GLES >= 11
    /**
     * @brief Element binding belongs to the selected VAO.
     */
    GLint element_{};
#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
    /**
     * @brief Multisample mask words.
     */
    std::vector<GLint> masks_;
#endif
#if XOS_GL >= 30 || XOS_GLES >= 32
    /**
     * @brief Draw buffer overrides.
     */
    std::vector<Detail::DrawOutput> outputs_;
#endif
#if XOS_GL >= 41
    /**
     * @brief Per-viewport floating bounds, depth intervals, scissor boxes and enable bits.
     */
    std::vector<std::array<GLfloat, 4>>  bounds_;
    std::vector<std::array<GLdouble, 2>> depths_;
    std::vector<std::array<GLint, 4>>    boxes_;
    std::vector<GLboolean>               scissors_;
#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
    /**
     * @brief Per-unit shader image bindings.
     */
    std::vector<Detail::ImageUnit> images_;
#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
    /**
     * @brief Generic input formats and bindings on the selected vertex array.
     */
    std::vector<VertexInput> attributes_;
#if XOS_GL >= 43 || XOS_GLES >= 31
    /**
     * @brief Independent buffer slots, including slots unused by active attributes.
     */
    std::vector<VertexBinding> bindings_;
#endif
#endif
#if XOS_GL >= 30
    /**
     * @brief User clip distances.
     */
    std::vector<GLboolean> clips_;
#endif
#if XOS_GL >= 40
    /**
     * @brief Default tessellation levels when no control shader supplies them.
     */
    GLfloat inner_[2]{}, outer_[4]{};
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
    /**
     * @brief Tessellation patch size.
     */
    GLint patch_vertices_{};

#endif
#if XOS_GL && XOS_GL < 20
    /**
     * @brief Single draw destination before multiple draw buffers.
     */
    GLint draw_buffer_{};
#endif
#if XOS_GL >= 31 || XOS_GLES >= 32
    /**
     * @brief Generic buffer target independent of per-unit texture objects.
     */
    GLint texture_buffer_{};
#endif
#if XOS_GL >= 43 || XOS_GLES >= 32
    /**
     * @brief Driver debug delivery switches. The callback belongs to the host.
     */
    GLboolean debug_{}, synchronous_{};
#endif
#if XOS_GL || XOS_GLES >= 30
    /**
     * @brief Read attachment of the restored framebuffer.
     */
    GLint read_buffer_{};

#endif
#if XOS_GL >= 20 || XOS_GLES >= 30
    /**
     * @brief Fragment derivative quality.
     */
    GLint fragment_shader_derivative_hint_{};

#endif
#if XOS_GL >= 20 || XOS_GLES >= 30
    /**
     * @brief Routing for the bound draw framebuffer.
     */
    std::vector<GLenum> routes_;
#endif
#if (XOS_GL >= 14 && XOS_GL <= 30) || XOS_GLES
    /**
     * @brief Automatic mipmap generation quality.
     */
    GLint generate_mipmap_hint_{};

#endif

    /**
     * @brief Profile-specific hints, primitive settings and pixel layout.
     */
    RasterState raster_;
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief Context-wide current values, independent of the bound VAO.
     */
    std::vector<VertexConstant> constants_;
#endif
#if XOS_GL >= 46
    /**
     * @brief Extra depth bias clamp passed to PolygonOffsetClamp.
     */
    GLfloat polygon_offset_clamp_{};
#endif

    /**
     * @brief Reads driver state and returns temporary selectors to their original values.
     * @param types Known scalar types of current generic attributes.
     * @throws std::bad_alloc If a driver-sized table cannot grow.
     */
    void Capture([[maybe_unused]] std::span<const AttributeType> types) {
#if XOS_GL >= 30 || XOS_GLES >= 30
        constants_.resize(types.size());
        for (GLuint i = 0; i < types.size(); ++i) {
            constants_[i].Capture(*this, i, types[i]);
        }
#endif
        raster_.Capture(*this);
#if XOS_GL >= 46
        GetFloatv_(GL_POLYGON_OFFSET_CLAMP, &polygon_offset_clamp_);
#endif
#if XOS_GL >= 13 || XOS_GLES
        GetIntegerv_(GL_ACTIVE_TEXTURE, &active_texture_);
#endif
        blend_        = IsEnabled_(GL_BLEND);
        depth_test_   = IsEnabled_(GL_DEPTH_TEST);
        cull_face_    = IsEnabled_(GL_CULL_FACE);
        scissor_test_ = IsEnabled_(GL_SCISSOR_TEST);
        stencil_test_ = IsEnabled_(GL_STENCIL_TEST);
        dither_       = IsEnabled_(GL_DITHER);

#if XOS_GL >= 11 || XOS_GLES
        polygon_offset_fill_ = IsEnabled_(GL_POLYGON_OFFSET_FILL);

#endif
#if XOS_GL >= 13 || XOS_GLES
        sample_alpha_to_coverage_ = IsEnabled_(GL_SAMPLE_ALPHA_TO_COVERAGE);
        sample_coverage_          = IsEnabled_(GL_SAMPLE_COVERAGE);

#endif
#if XOS_GL
        line_smooth_    = IsEnabled_(GL_LINE_SMOOTH);
        polygon_smooth_ = IsEnabled_(GL_POLYGON_SMOOTH);

#endif
#if XOS_GL >= 11
        polygon_offset_line_  = IsEnabled_(GL_POLYGON_OFFSET_LINE);
        polygon_offset_point_ = IsEnabled_(GL_POLYGON_OFFSET_POINT);
        color_logic_op_       = IsEnabled_(GL_COLOR_LOGIC_OP);

#endif
#if XOS_GL >= 13 || XOS_GLES == 11
        multisample_         = IsEnabled_(GL_MULTISAMPLE);
        sample_alpha_to_one_ = IsEnabled_(GL_SAMPLE_ALPHA_TO_ONE);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        alpha_test_     = IsEnabled_(GL_ALPHA_TEST);
        lighting_       = IsEnabled_(GL_LIGHTING);
        fog_            = IsEnabled_(GL_FOG);
        normalize_      = IsEnabled_(GL_NORMALIZE);
        color_material_ = IsEnabled_(GL_COLOR_MATERIAL);
        point_smooth_   = IsEnabled_(GL_POINT_SMOOTH);

#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        rasterizer_discard_ = IsEnabled_(GL_RASTERIZER_DISCARD);

#endif
#if XOS_GL >= 30
        framebuffer_srgb_ = IsEnabled_(GL_FRAMEBUFFER_SRGB);

#endif
#if XOS_GL >= 31
        primitive_restart_ = IsEnabled_(GL_PRIMITIVE_RESTART);

#endif
#if XOS_GL >= 32
        depth_clamp_               = IsEnabled_(GL_DEPTH_CLAMP);
        program_point_size_        = IsEnabled_(GL_PROGRAM_POINT_SIZE);
        texture_cube_map_seamless_ = IsEnabled_(GL_TEXTURE_CUBE_MAP_SEAMLESS);

#endif
#if XOS_GL >= 43 || XOS_GLES >= 30
        primitive_restart_fixed_index_ = IsEnabled_(GL_PRIMITIVE_RESTART_FIXED_INDEX);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
        sample_shading_ = IsEnabled_(GL_SAMPLE_SHADING);

#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
        sample_mask_ = IsEnabled_(GL_SAMPLE_MASK);

#endif
        GetIntegerv_(GL_VIEWPORT, viewport_);
        GetIntegerv_(GL_SCISSOR_BOX, scissor_box_);
        GetFloatv_(GL_COLOR_CLEAR_VALUE, color_clear_value_);
        GetBooleanv_(GL_COLOR_WRITEMASK, color_writemask_);
        GetIntegerv_(GL_STENCIL_CLEAR_VALUE, &stencil_clear_value_);
        GetBooleanv_(GL_DEPTH_WRITEMASK, &depth_writemask_);
        GetIntegerv_(GL_DEPTH_FUNC, &depth_func_);
        GetIntegerv_(GL_CULL_FACE_MODE, &cull_face_mode_);
        GetIntegerv_(GL_FRONT_FACE, &front_face_);
        GetFloatv_(GL_LINE_WIDTH, &line_width_);
        GetIntegerv_(GL_PACK_ALIGNMENT, &pack_alignment_);
        GetIntegerv_(GL_UNPACK_ALIGNMENT, &unpack_alignment_);

#if XOS_GL
        GetDoublev_(GL_DEPTH_RANGE, depth_range_);
        GetDoublev_(GL_DEPTH_CLEAR_VALUE, &depth_clear_value_);
        GetFloatv_(GL_POINT_SIZE, &point_size_);
        GetIntegerv_(GL_LOGIC_OP_MODE, &logic_op_mode_);

#endif
#if XOS_GLES
        GetFloatv_(GL_DEPTH_RANGE, depth_range_);
        GetFloatv_(GL_DEPTH_CLEAR_VALUE, &depth_clear_value_);

#endif
#if XOS_GL >= 11 || XOS_GLES
        GetFloatv_(GL_POLYGON_OFFSET_FACTOR, &polygon_offset_factor_);
        GetFloatv_(GL_POLYGON_OFFSET_UNITS, &polygon_offset_units_);

#endif
#if XOS_GL >= 13 || XOS_GLES
        GetFloatv_(GL_SAMPLE_COVERAGE_VALUE, &coverage_);
        GetBooleanv_(GL_SAMPLE_COVERAGE_INVERT, &invert_);
#endif
#if XOS_GL >= 14 || XOS_GLES >= 20
        GetFloatv_(GL_BLEND_COLOR, blend_color_);
        GetIntegerv_(GL_BLEND_SRC_RGB, &blend_src_rgb_);
        GetIntegerv_(GL_BLEND_DST_RGB, &blend_dst_rgb_);
        GetIntegerv_(GL_BLEND_SRC_ALPHA, &blend_src_alpha_);
        GetIntegerv_(GL_BLEND_DST_ALPHA, &blend_dst_alpha_);

#endif
#if (XOS_GL && XOS_GL < 14) || XOS_GLES == 11
        GetIntegerv_(GL_BLEND_SRC, &blend_src_);
        GetIntegerv_(GL_BLEND_DST, &blend_dst_);

#endif
#if XOS_GL == 14 || XOS_GL == 15
        GetIntegerv_(GL_BLEND_EQUATION, &blend_equation_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
        GetIntegerv_(GL_CURRENT_PROGRAM, &current_program_);
        GetIntegerv_(GL_BLEND_EQUATION_RGB, &blend_equation_rgb_);
        GetIntegerv_(GL_BLEND_EQUATION_ALPHA, &blend_equation_alpha_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
        GetIntegerv_(GL_STENCIL_FUNC, &stencil_func_);
        GetIntegerv_(GL_STENCIL_REF, &stencil_ref_);
        GetIntegerv_(GL_STENCIL_VALUE_MASK, &stencil_value_mask_);
        GetIntegerv_(GL_STENCIL_WRITEMASK, &stencil_writemask_);
        GetIntegerv_(GL_STENCIL_FAIL, &stencil_fail_);
        GetIntegerv_(GL_STENCIL_PASS_DEPTH_FAIL, &stencil_pass_depth_fail_);
        GetIntegerv_(GL_STENCIL_PASS_DEPTH_PASS, &stencil_pass_depth_pass_);

#endif
#if !(XOS_GL >= 20 || XOS_GLES >= 20)
        GetIntegerv_(GL_STENCIL_FUNC, &stencil_func_);
        GetIntegerv_(GL_STENCIL_REF, &stencil_ref_);
        GetIntegerv_(GL_STENCIL_VALUE_MASK, &stencil_value_mask_);
        GetIntegerv_(GL_STENCIL_WRITEMASK, &stencil_writemask_);
        GetIntegerv_(GL_STENCIL_FAIL, &stencil_fail_);
        GetIntegerv_(GL_STENCIL_PASS_DEPTH_FAIL, &stencil_pass_depth_fail_);
        GetIntegerv_(GL_STENCIL_PASS_DEPTH_PASS, &stencil_pass_depth_pass_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
        GetIntegerv_(GL_STENCIL_BACK_FUNC, &stencil_back_func_);
        GetIntegerv_(GL_STENCIL_BACK_REF, &stencil_back_ref_);
        GetIntegerv_(GL_STENCIL_BACK_VALUE_MASK, &stencil_back_value_mask_);
        GetIntegerv_(GL_STENCIL_BACK_WRITEMASK, &stencil_back_writemask_);
        GetIntegerv_(GL_STENCIL_BACK_FAIL, &stencil_back_fail_);
        GetIntegerv_(GL_STENCIL_BACK_PASS_DEPTH_FAIL, &stencil_back_pass_depth_fail_);
        GetIntegerv_(GL_STENCIL_BACK_PASS_DEPTH_PASS, &stencil_back_pass_depth_pass_);

#endif
#if XOS_GL || XOS_GLES >= 30
        GetIntegerv_(GL_PACK_ROW_LENGTH, &pack_row_length_);
        GetIntegerv_(GL_PACK_SKIP_ROWS, &pack_skip_rows_);
        GetIntegerv_(GL_PACK_SKIP_PIXELS, &pack_skip_pixels_);
        GetIntegerv_(GL_UNPACK_ROW_LENGTH, &unpack_row_length_);
        GetIntegerv_(GL_UNPACK_SKIP_ROWS, &unpack_skip_rows_);
        GetIntegerv_(GL_UNPACK_SKIP_PIXELS, &unpack_skip_pixels_);

#endif
#if XOS_GL >= 12 || XOS_GLES >= 30
        GetIntegerv_(GL_UNPACK_IMAGE_HEIGHT, &unpack_image_height_);
        GetIntegerv_(GL_UNPACK_SKIP_IMAGES, &unpack_skip_images_);

#endif
#if XOS_GL >= 12
        GetIntegerv_(GL_PACK_IMAGE_HEIGHT, &pack_image_height_);
        GetIntegerv_(GL_PACK_SKIP_IMAGES, &pack_skip_images_);

#endif
#if XOS_GL
        GetIntegerv_(GL_PACK_SWAP_BYTES, &pack_swap_bytes_);
        GetIntegerv_(GL_UNPACK_SWAP_BYTES, &unpack_swap_bytes_);
        GetIntegerv_(GL_PACK_LSB_FIRST, &pack_lsb_first_);
        GetIntegerv_(GL_UNPACK_LSB_FIRST, &unpack_lsb_first_);

#endif
#if XOS_GL >= 31
        GetIntegerv_(GL_PRIMITIVE_RESTART_INDEX, &primitive_restart_index_);

#endif
#if XOS_GL >= 45
        GetIntegerv_(GL_CLIP_ORIGIN, &clip_origin_);
        GetIntegerv_(GL_CLIP_DEPTH_MODE, &clip_depth_mode_);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
        GetFloatv_(GL_MIN_SAMPLE_SHADING_VALUE, &min_sample_shading_value_);

#endif
#if XOS_GL >= 41 || XOS_GLES >= 31
        GetIntegerv_(GL_PROGRAM_PIPELINE_BINDING, &program_pipeline_binding_);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        GetIntegerv_(GL_SHADE_MODEL, &shade_model_);
        GetIntegerv_(GL_MATRIX_MODE, &matrix_mode_);
        GetFloatv_(GL_CURRENT_COLOR, current_color_);
        GetFloatv_(GL_CURRENT_NORMAL, current_normal_);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        GetIntegerv_(GL_ALPHA_TEST_FUNC, &alpha_func_);
        GetFloatv_(GL_ALPHA_TEST_REF, &alpha_ref_);
        GetFloatv_(GL_MODELVIEW_MATRIX, model_);
        GetFloatv_(GL_PROJECTION_MATRIX, projection_);
#endif
#if XOS_GL
        GetIntegerv_(GL_POLYGON_MODE, polygon_mode_);
#endif
        GLint count = 1;
#if XOS_GL >= 20 || XOS_GLES >= 20
        GetIntegerv_(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &count);
#elif XOS_GL >= 13 || XOS_GLES
        GetIntegerv_(GL_MAX_TEXTURE_UNITS, &count);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        GLint fixedCount = 1;
#if XOS_GL >= 13 && XOS_GL <= 30 || XOS_GLES == 11
        GetIntegerv_(GL_MAX_TEXTURE_UNITS, &fixedCount);
#endif
#endif
        units_.resize(count);
        for (GLuint i = 0; i < units_.size(); ++i) {
            auto& unit = units_[i];
#if XOS_GL >= 13 || XOS_GLES
            ActiveTexture_(GL_TEXTURE0 + i);
#endif
#if XOS_GL >= 11
            GetIntegerv_(GL_TEXTURE_BINDING_1D, &unit.texture_1d_);
#endif
#if XOS_GL >= 11 || XOS_GLES
            GetIntegerv_(GL_TEXTURE_BINDING_2D, &unit.texture_2d_);
#endif
#if XOS_GL >= 12 || XOS_GLES >= 30
            GetIntegerv_(GL_TEXTURE_BINDING_3D, &unit.texture_3d_);
#endif
#if XOS_GL >= 13 || XOS_GLES >= 20
            GetIntegerv_(GL_TEXTURE_BINDING_CUBE_MAP, &unit.texture_cube_map_);
#endif
#if XOS_GL >= 30
            GetIntegerv_(GL_TEXTURE_BINDING_1D_ARRAY, &unit.texture_1d_array_);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
            GetIntegerv_(GL_TEXTURE_BINDING_2D_ARRAY, &unit.texture_2d_array_);
#endif
#if XOS_GL >= 31
            GetIntegerv_(GL_TEXTURE_BINDING_RECTANGLE, &unit.texture_rectangle_);
#endif
#if XOS_GL >= 31 || XOS_GLES >= 32
            GetIntegerv_(GL_TEXTURE_BINDING_BUFFER, &unit.texture_buffer_);
#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
            GetIntegerv_(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &unit.texture_2d_multisample_);
#endif
#if XOS_GL >= 32 || XOS_GLES >= 32
            GetIntegerv_(
                GL_TEXTURE_BINDING_2D_MULTISAMPLE_ARRAY, &unit.texture_2d_multisample_array_);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
            GetIntegerv_(GL_TEXTURE_BINDING_CUBE_MAP_ARRAY, &unit.texture_cube_map_array_);
#endif
#if XOS_GL >= 33 || XOS_GLES >= 30
            GetIntegerv_(GL_SAMPLER_BINDING, &unit.sampler_);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
            unit.fixed_ = i < static_cast<GLuint>(fixedCount);
            if (unit.fixed_) {
                GetFloatv_(GL_TEXTURE_MATRIX, unit.matrix_);
                unit.enabled_ = IsEnabled_(GL_TEXTURE_2D);
            }
#endif
        }
#if XOS_GL >= 13 || XOS_GLES
        ActiveTexture_(active_texture_);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        GetIntegerv_(GL_VERTEX_ARRAY_BINDING, &vertex_array_binding_);
        GetIntegerv_(GL_DRAW_FRAMEBUFFER_BINDING, &draw_framebuffer_binding_);
        GetIntegerv_(GL_READ_FRAMEBUFFER_BINDING, &read_framebuffer_binding_);

#endif
#if XOS_GLES == 20
        GetIntegerv_(GL_FRAMEBUFFER_BINDING, &framebuffer_binding_);

#endif
#if XOS_GL >= 30 || XOS_GLES >= 20
        GetIntegerv_(GL_RENDERBUFFER_BINDING, &renderbuffer_binding_);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 30
        GetIntegerv_(GL_TRANSFORM_FEEDBACK_BINDING, &transform_feedback_binding_);

#endif
#if XOS_GL >= 31 || XOS_GLES >= 30
        CaptureRanges(
            uniform_ranges_,
            GL_MAX_UNIFORM_BUFFER_BINDINGS,
            GL_UNIFORM_BUFFER_BINDING,
            GL_UNIFORM_BUFFER_START,
            GL_UNIFORM_BUFFER_SIZE);
#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
        CaptureRanges(
            atomic_counter_ranges_,
            GL_MAX_ATOMIC_COUNTER_BUFFER_BINDINGS,
            GL_ATOMIC_COUNTER_BUFFER_BINDING,
            GL_ATOMIC_COUNTER_BUFFER_START,
            GL_ATOMIC_COUNTER_BUFFER_SIZE);
#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
        CaptureRanges(
            shader_storage_ranges_,
            GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS,
            GL_SHADER_STORAGE_BUFFER_BINDING,
            GL_SHADER_STORAGE_BUFFER_START,
            GL_SHADER_STORAGE_BUFFER_SIZE);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        CaptureRanges(
            transform_feedback_ranges_,
            GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_ATTRIBS,
            GL_TRANSFORM_FEEDBACK_BUFFER_BINDING,
            GL_TRANSFORM_FEEDBACK_BUFFER_START,
            GL_TRANSFORM_FEEDBACK_BUFFER_SIZE);
#endif
#if XOS_GL >= 15 || XOS_GLES >= 11
        GetIntegerv_(GL_ARRAY_BUFFER_BINDING, &array_buffer_binding_);

#endif
#if XOS_GL >= 21 || XOS_GLES >= 30
        GetIntegerv_(GL_PIXEL_PACK_BUFFER_BINDING, &pixel_pack_buffer_binding_);
        GetIntegerv_(GL_PIXEL_UNPACK_BUFFER_BINDING, &pixel_unpack_buffer_binding_);

#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        GetIntegerv_(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING, &transform_feedback_buffer_binding_);

#endif
#if XOS_GL >= 31 || XOS_GLES >= 30
        GetIntegerv_(GL_COPY_READ_BUFFER, &copy_read_buffer_);
        GetIntegerv_(GL_COPY_WRITE_BUFFER, &copy_write_buffer_);
        GetIntegerv_(GL_UNIFORM_BUFFER_BINDING, &uniform_buffer_binding_);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 31
        GetIntegerv_(GL_DRAW_INDIRECT_BUFFER_BINDING, &draw_indirect_buffer_binding_);

#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
        GetIntegerv_(GL_ATOMIC_COUNTER_BUFFER_BINDING, &atomic_counter_buffer_binding_);

#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
        GetIntegerv_(GL_DISPATCH_INDIRECT_BUFFER_BINDING, &dispatch_indirect_buffer_binding_);
        GetIntegerv_(GL_SHADER_STORAGE_BUFFER_BINDING, &shader_storage_buffer_binding_);

#endif
#if XOS_GL >= 44
        GetIntegerv_(GL_QUERY_BUFFER_BINDING, &query_buffer_binding_);

#endif
#if XOS_GL >= 46
        GetIntegerv_(GL_PARAMETER_BUFFER_BINDING, &parameter_buffer_binding_);

#endif
#if XOS_GL >= 15 || XOS_GLES >= 11
        GetIntegerv_(GL_ELEMENT_ARRAY_BUFFER_BINDING, &element_);
#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
        GLint words = 0;
        GetIntegerv_(GL_MAX_SAMPLE_MASK_WORDS, &words);
        masks_.resize(words);
        for (GLuint i = 0; i < masks_.size(); ++i) {
            GetIntegeri_v_(GL_SAMPLE_MASK_VALUE, i, &masks_[i]);
        }
#endif
#if XOS_GL >= 30 || XOS_GLES >= 32
        GLint buffers = 0;
        GetIntegerv_(GL_MAX_DRAW_BUFFERS, &buffers);
        outputs_.resize(buffers);
        for (GLuint i = 0; i < outputs_.size(); ++i) {
            auto& out = outputs_[i];
#if XOS_GL >= 30 || XOS_GLES >= 32
            out.blend_ = IsEnabledi_(GL_BLEND, i);
            GetIntegeri_v_(GL_COLOR_WRITEMASK, i, out.channels_);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
            GetIntegeri_v_(GL_BLEND_SRC_RGB, i, &out.src_rgb_);
            GetIntegeri_v_(GL_BLEND_DST_RGB, i, &out.dst_rgb_);
            GetIntegeri_v_(GL_BLEND_SRC_ALPHA, i, &out.src_alpha_);
            GetIntegeri_v_(GL_BLEND_DST_ALPHA, i, &out.dst_alpha_);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
            GetIntegeri_v_(GL_BLEND_EQUATION_RGB, i, &out.equation_rgb_);
            GetIntegeri_v_(GL_BLEND_EQUATION_ALPHA, i, &out.equation_alpha_);
#endif
        }
#endif
#if XOS_GL >= 41
        GLint viewports = 0;
        GetIntegerv_(GL_MAX_VIEWPORTS, &viewports);
        bounds_.resize(viewports);
        depths_.resize(viewports);
        boxes_.resize(viewports);
        scissors_.resize(viewports);
        for (GLuint i = 0; i < bounds_.size(); ++i) {
            GetFloati_v_(GL_VIEWPORT, i, bounds_[i].data());
            GetDoublei_v_(GL_DEPTH_RANGE, i, depths_[i].data());
            GetIntegeri_v_(GL_SCISSOR_BOX, i, boxes_[i].data());
            scissors_[i] = IsEnabledi_(GL_SCISSOR_TEST, i);
        }
#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
        GLint imageCount = 0;
        GetIntegerv_(GL_MAX_IMAGE_UNITS, &imageCount);
        images_.resize(imageCount);
        for (GLuint i = 0; i < images_.size(); ++i) {
            auto& image = images_[i];
            GetIntegeri_v_(GL_IMAGE_BINDING_NAME, i, &image.name_);
            GetIntegeri_v_(GL_IMAGE_BINDING_LEVEL, i, &image.level_);
            GetIntegeri_v_(GL_IMAGE_BINDING_LAYERED, i, &image.layered_);
            GetIntegeri_v_(GL_IMAGE_BINDING_LAYER, i, &image.layer_);
            GetIntegeri_v_(GL_IMAGE_BINDING_ACCESS, i, &image.access_);
            GetIntegeri_v_(GL_IMAGE_BINDING_FORMAT, i, &image.format_);
        }
#endif
#if XOS_GL >= 20 || XOS_GLES >= 20

#if XOS_GL >= 31
        if (vertex_array_binding_) {
#endif
            GLint inputs = 0;
            GetIntegerv_(GL_MAX_VERTEX_ATTRIBS, &inputs);
            attributes_.resize(inputs);
            for (GLuint i = 0; i < attributes_.size(); ++i) {
                attributes_[i].Capture(*this, i);
            }
#if XOS_GL >= 43 || XOS_GLES >= 31
            bindings_.clear();
            /*
             * ES forbids separate format and buffer commands on the default VAO.
             */
            if (vertex_array_binding_) {
                GLint slots = 0;
                GetIntegerv_(GL_MAX_VERTEX_ATTRIB_BINDINGS, &slots);
                bindings_.resize(slots);
                for (GLuint slot = 0; slot < bindings_.size(); ++slot) {
                    bindings_[slot].Capture(*this, slot);
                }
            }
#endif

#if XOS_GL >= 31
        } else {
            attributes_.clear();
#if XOS_GL >= 43
            bindings_.clear();
#endif
        }
#endif
#endif
#if XOS_GL >= 30
        GLint distances = 0;
        GetIntegerv_(GL_MAX_CLIP_DISTANCES, &distances);
        clips_.resize(distances);
        for (GLuint i = 0; i < clips_.size(); ++i) {
            clips_[i] = IsEnabled_(GL_CLIP_DISTANCE0 + i);
        }
#endif
#if XOS_GL >= 40
        GetFloatv_(GL_PATCH_DEFAULT_INNER_LEVEL, inner_);
        GetFloatv_(GL_PATCH_DEFAULT_OUTER_LEVEL, outer_);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
        GetIntegerv_(GL_PATCH_VERTICES, &patch_vertices_);

#endif
#if XOS_GL && XOS_GL < 20
        GetIntegerv_(GL_DRAW_BUFFER, &draw_buffer_);
#endif
#if XOS_GL >= 31 || XOS_GLES >= 32
        GetIntegerv_(GL_TEXTURE_BUFFER, &texture_buffer_);
#endif
#if XOS_GL >= 43 || XOS_GLES >= 32
        debug_       = IsEnabled_(GL_DEBUG_OUTPUT);
        synchronous_ = IsEnabled_(GL_DEBUG_OUTPUT_SYNCHRONOUS);
#endif
#if XOS_GL || XOS_GLES >= 30
        GetIntegerv_(GL_READ_BUFFER, &read_buffer_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 30
        GetIntegerv_(GL_FRAGMENT_SHADER_DERIVATIVE_HINT, &fragment_shader_derivative_hint_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 30
        GLint routeCount = 0;
        GetIntegerv_(GL_MAX_DRAW_BUFFERS, &routeCount);
        routes_.resize(routeCount);
        for (GLuint i = 0; i < routes_.size(); ++i) {
            GLint attachment = 0;
            GetIntegerv_(GL_DRAW_BUFFER0 + i, &attachment);
            routes_[i] = attachment;
        }

#endif
#if (XOS_GL >= 14 && XOS_GL <= 30) || XOS_GLES
        GetIntegerv_(GL_GENERATE_MIPMAP_HINT, &generate_mipmap_hint_);

#endif
    }

    /**
     * @brief Replays selectors before their dependent state and indexed overrides last.
     */
    void Apply() const noexcept {
        raster_.Apply(*this);
#if XOS_GL >= 30 || XOS_GLES >= 30
        for (GLuint i = 0; i < constants_.size(); ++i) {
            constants_[i].Apply(*this, i);
        }
#endif
        SetEnabled(GL_BLEND, blend_);
        SetEnabled(GL_DEPTH_TEST, depth_test_);
        SetEnabled(GL_CULL_FACE, cull_face_);
        SetEnabled(GL_SCISSOR_TEST, scissor_test_);
        SetEnabled(GL_STENCIL_TEST, stencil_test_);
        SetEnabled(GL_DITHER, dither_);

#if XOS_GL >= 11 || XOS_GLES
        SetEnabled(GL_POLYGON_OFFSET_FILL, polygon_offset_fill_);

#endif
#if XOS_GL >= 13 || XOS_GLES
        SetEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE, sample_alpha_to_coverage_);
        SetEnabled(GL_SAMPLE_COVERAGE, sample_coverage_);

#endif
#if XOS_GL
        SetEnabled(GL_LINE_SMOOTH, line_smooth_);
        SetEnabled(GL_POLYGON_SMOOTH, polygon_smooth_);

#endif
#if XOS_GL >= 11
        SetEnabled(GL_POLYGON_OFFSET_LINE, polygon_offset_line_);
        SetEnabled(GL_POLYGON_OFFSET_POINT, polygon_offset_point_);
        SetEnabled(GL_COLOR_LOGIC_OP, color_logic_op_);

#endif
#if XOS_GL >= 13 || XOS_GLES == 11
        SetEnabled(GL_MULTISAMPLE, multisample_);
        SetEnabled(GL_SAMPLE_ALPHA_TO_ONE, sample_alpha_to_one_);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        SetEnabled(GL_ALPHA_TEST, alpha_test_);
        SetEnabled(GL_LIGHTING, lighting_);
        SetEnabled(GL_FOG, fog_);
        SetEnabled(GL_NORMALIZE, normalize_);
        SetEnabled(GL_COLOR_MATERIAL, color_material_);
        SetEnabled(GL_POINT_SMOOTH, point_smooth_);

#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        SetEnabled(GL_RASTERIZER_DISCARD, rasterizer_discard_);

#endif
#if XOS_GL >= 30
        SetEnabled(GL_FRAMEBUFFER_SRGB, framebuffer_srgb_);

#endif
#if XOS_GL >= 31
        SetEnabled(GL_PRIMITIVE_RESTART, primitive_restart_);

#endif
#if XOS_GL >= 32
        SetEnabled(GL_DEPTH_CLAMP, depth_clamp_);
        SetEnabled(GL_PROGRAM_POINT_SIZE, program_point_size_);
        SetEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS, texture_cube_map_seamless_);

#endif
#if XOS_GL >= 43 || XOS_GLES >= 30
        SetEnabled(GL_PRIMITIVE_RESTART_FIXED_INDEX, primitive_restart_fixed_index_);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
        SetEnabled(GL_SAMPLE_SHADING, sample_shading_);

#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
        SetEnabled(GL_SAMPLE_MASK, sample_mask_);

#endif
        Viewport_(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
        Scissor_(scissor_box_[0], scissor_box_[1], scissor_box_[2], scissor_box_[3]);
        ClearColor_(
            color_clear_value_[0],
            color_clear_value_[1],
            color_clear_value_[2],
            color_clear_value_[3]);
        ColorMask_(
            color_writemask_[0], color_writemask_[1], color_writemask_[2], color_writemask_[3]);
        ClearStencil_(stencil_clear_value_);
        DepthMask_(depth_writemask_);
        DepthFunc_(depth_func_);
        CullFace_(cull_face_mode_);
        FrontFace_(front_face_);
        LineWidth_(line_width_);
        PixelStorei_(GL_PACK_ALIGNMENT, pack_alignment_);
        PixelStorei_(GL_UNPACK_ALIGNMENT, unpack_alignment_);

#if XOS_GL
        DepthRange_(depth_range_[0], depth_range_[1]);
        ClearDepth_(depth_clear_value_);
        PointSize_(point_size_);
        LogicOp_(logic_op_mode_);

#endif
#if XOS_GLES
        DepthRangef_(depth_range_[0], depth_range_[1]);
        ClearDepthf_(depth_clear_value_);

#endif
#if XOS_GL >= 11 || XOS_GLES
#if XOS_GL >= 46
        PolygonOffsetClamp_(polygon_offset_factor_, polygon_offset_units_, polygon_offset_clamp_);
#else
        PolygonOffset_(polygon_offset_factor_, polygon_offset_units_);
#endif

#endif
#if XOS_GL >= 13 || XOS_GLES
        SampleCoverage_(coverage_, invert_);
#endif
#if XOS_GL >= 14 || XOS_GLES >= 20
        BlendColor_(blend_color_[0], blend_color_[1], blend_color_[2], blend_color_[3]);
        BlendFuncSeparate_(blend_src_rgb_, blend_dst_rgb_, blend_src_alpha_, blend_dst_alpha_);

#endif
#if (XOS_GL && XOS_GL < 14) || XOS_GLES == 11
        BlendFunc_(blend_src_, blend_dst_);

#endif
#if XOS_GL == 14 || XOS_GL == 15
        BlendEquation_(blend_equation_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
        UseProgram_(current_program_);
#if XOS_GLES != 32
        BlendEquationSeparate_(blend_equation_rgb_, blend_equation_alpha_);
#endif

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
        StencilFuncSeparate_(GL_FRONT, stencil_func_, stencil_ref_, stencil_value_mask_);
        StencilMaskSeparate_(GL_FRONT, stencil_writemask_);
        StencilOpSeparate_(
            GL_FRONT, stencil_fail_, stencil_pass_depth_fail_, stencil_pass_depth_pass_);

#endif
#if !(XOS_GL >= 20 || XOS_GLES >= 20)
        StencilFunc_(stencil_func_, stencil_ref_, stencil_value_mask_);
        StencilMask_(stencil_writemask_);
        StencilOp_(stencil_fail_, stencil_pass_depth_fail_, stencil_pass_depth_pass_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
        StencilFuncSeparate_(
            GL_BACK, stencil_back_func_, stencil_back_ref_, stencil_back_value_mask_);
        StencilMaskSeparate_(GL_BACK, stencil_back_writemask_);
        StencilOpSeparate_(
            GL_BACK,
            stencil_back_fail_,
            stencil_back_pass_depth_fail_,
            stencil_back_pass_depth_pass_);

#endif
#if XOS_GL || XOS_GLES >= 30
        PixelStorei_(GL_PACK_ROW_LENGTH, pack_row_length_);
        PixelStorei_(GL_PACK_SKIP_ROWS, pack_skip_rows_);
        PixelStorei_(GL_PACK_SKIP_PIXELS, pack_skip_pixels_);
        PixelStorei_(GL_UNPACK_ROW_LENGTH, unpack_row_length_);
        PixelStorei_(GL_UNPACK_SKIP_ROWS, unpack_skip_rows_);
        PixelStorei_(GL_UNPACK_SKIP_PIXELS, unpack_skip_pixels_);

#endif
#if XOS_GL >= 12 || XOS_GLES >= 30
        PixelStorei_(GL_UNPACK_IMAGE_HEIGHT, unpack_image_height_);
        PixelStorei_(GL_UNPACK_SKIP_IMAGES, unpack_skip_images_);

#endif
#if XOS_GL >= 12
        PixelStorei_(GL_PACK_IMAGE_HEIGHT, pack_image_height_);
        PixelStorei_(GL_PACK_SKIP_IMAGES, pack_skip_images_);

#endif
#if XOS_GL
        PixelStorei_(GL_PACK_SWAP_BYTES, pack_swap_bytes_);
        PixelStorei_(GL_UNPACK_SWAP_BYTES, unpack_swap_bytes_);
        PixelStorei_(GL_PACK_LSB_FIRST, pack_lsb_first_);
        PixelStorei_(GL_UNPACK_LSB_FIRST, unpack_lsb_first_);

#endif
#if XOS_GL >= 31
        PrimitiveRestartIndex_(primitive_restart_index_);

#endif
#if XOS_GL >= 45
        ClipControl_(clip_origin_, clip_depth_mode_);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
        MinSampleShading_(min_sample_shading_value_);

#endif
#if XOS_GL >= 41 || XOS_GLES >= 31
        BindProgramPipeline_(program_pipeline_binding_);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        ShadeModel_(shade_model_);
        MatrixMode_(matrix_mode_);
        Color4f_(current_color_[0], current_color_[1], current_color_[2], current_color_[3]);
        Normal3f_(current_normal_[0], current_normal_[1], current_normal_[2]);

#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        AlphaFunc_(alpha_func_, alpha_ref_);
        MatrixMode_(GL_MODELVIEW);
        LoadMatrixf_(model_);
        MatrixMode_(GL_PROJECTION);
        LoadMatrixf_(projection_);
        MatrixMode_(matrix_mode_);
#endif
#if XOS_GL
#if XOS_GL <= 30
        PolygonMode_(GL_FRONT, polygon_mode_[0]);
        PolygonMode_(GL_BACK, polygon_mode_[1]);
#else
        PolygonMode_(GL_FRONT_AND_BACK, polygon_mode_[0]);
#endif
#endif
        for (GLuint i = 0; i < units_.size(); ++i) {
            const auto& unit = units_[i];
#if XOS_GL >= 13 || XOS_GLES
            ActiveTexture_(GL_TEXTURE0 + i);
#endif
#if XOS_GL >= 11
            BindTexture_(GL_TEXTURE_1D, unit.texture_1d_);
#endif
#if XOS_GL >= 11 || XOS_GLES
            BindTexture_(GL_TEXTURE_2D, unit.texture_2d_);
#endif
#if XOS_GL >= 12 || XOS_GLES >= 30
            BindTexture_(GL_TEXTURE_3D, unit.texture_3d_);
#endif
#if XOS_GL >= 13 || XOS_GLES >= 20
            BindTexture_(GL_TEXTURE_CUBE_MAP, unit.texture_cube_map_);
#endif
#if XOS_GL >= 30
            BindTexture_(GL_TEXTURE_1D_ARRAY, unit.texture_1d_array_);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
            BindTexture_(GL_TEXTURE_2D_ARRAY, unit.texture_2d_array_);
#endif
#if XOS_GL >= 31
            BindTexture_(GL_TEXTURE_RECTANGLE, unit.texture_rectangle_);
#endif
#if XOS_GL >= 31 || XOS_GLES >= 32
            BindTexture_(GL_TEXTURE_BUFFER, unit.texture_buffer_);
#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
            BindTexture_(GL_TEXTURE_2D_MULTISAMPLE, unit.texture_2d_multisample_);
#endif
#if XOS_GL >= 32 || XOS_GLES >= 32
            BindTexture_(GL_TEXTURE_2D_MULTISAMPLE_ARRAY, unit.texture_2d_multisample_array_);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
            BindTexture_(GL_TEXTURE_CUBE_MAP_ARRAY, unit.texture_cube_map_array_);
#endif
#if XOS_GL >= 33 || XOS_GLES >= 30
            BindSampler_(i, unit.sampler_);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
            if (unit.fixed_) {
                MatrixMode_(GL_TEXTURE);
                LoadMatrixf_(unit.matrix_);
                SetEnabled(GL_TEXTURE_2D, unit.enabled_);
            }
#endif
        }
#if XOS_GL >= 13 || XOS_GLES
        ActiveTexture_(active_texture_);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
        MatrixMode_(matrix_mode_);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        BindVertexArray_(vertex_array_binding_);
        BindFramebuffer_(GL_DRAW_FRAMEBUFFER, draw_framebuffer_binding_);
        BindFramebuffer_(GL_READ_FRAMEBUFFER, read_framebuffer_binding_);

#endif
#if XOS_GLES == 20
        BindFramebuffer_(GL_FRAMEBUFFER, framebuffer_binding_);

#endif
#if XOS_GL >= 30 || XOS_GLES >= 20
        BindRenderbuffer_(GL_RENDERBUFFER, renderbuffer_binding_);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 30
        BindTransformFeedback_(GL_TRANSFORM_FEEDBACK, transform_feedback_binding_);

#endif
#if XOS_GL >= 31 || XOS_GLES >= 30
        RestoreRanges(uniform_ranges_, GL_UNIFORM_BUFFER);
#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
        RestoreRanges(atomic_counter_ranges_, GL_ATOMIC_COUNTER_BUFFER);
#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
        RestoreRanges(shader_storage_ranges_, GL_SHADER_STORAGE_BUFFER);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        RestoreRanges(transform_feedback_ranges_, GL_TRANSFORM_FEEDBACK_BUFFER);
#endif
#if XOS_GL >= 15 || XOS_GLES >= 11
        BindBuffer_(GL_ARRAY_BUFFER, array_buffer_binding_);

#endif
#if XOS_GL >= 21 || XOS_GLES >= 30
        BindBuffer_(GL_PIXEL_PACK_BUFFER, pixel_pack_buffer_binding_);
        BindBuffer_(GL_PIXEL_UNPACK_BUFFER, pixel_unpack_buffer_binding_);

#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
        BindBuffer_(GL_TRANSFORM_FEEDBACK_BUFFER, transform_feedback_buffer_binding_);

#endif
#if XOS_GL >= 31 || XOS_GLES >= 30
        BindBuffer_(GL_COPY_READ_BUFFER, copy_read_buffer_);
        BindBuffer_(GL_COPY_WRITE_BUFFER, copy_write_buffer_);
        BindBuffer_(GL_UNIFORM_BUFFER, uniform_buffer_binding_);

#endif
#if XOS_GL >= 40 || XOS_GLES >= 31
        BindBuffer_(GL_DRAW_INDIRECT_BUFFER, draw_indirect_buffer_binding_);

#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
        BindBuffer_(GL_ATOMIC_COUNTER_BUFFER, atomic_counter_buffer_binding_);

#endif
#if XOS_GL >= 43 || XOS_GLES >= 31
        BindBuffer_(GL_DISPATCH_INDIRECT_BUFFER, dispatch_indirect_buffer_binding_);
        BindBuffer_(GL_SHADER_STORAGE_BUFFER, shader_storage_buffer_binding_);

#endif
#if XOS_GL >= 44
        BindBuffer_(GL_QUERY_BUFFER, query_buffer_binding_);

#endif
#if XOS_GL >= 46
        BindBuffer_(GL_PARAMETER_BUFFER, parameter_buffer_binding_);

#endif
#if XOS_GL >= 15 || XOS_GLES >= 11
#if XOS_GL >= 31
        if (vertex_array_binding_ != 0)
#endif
        {
            BindBuffer_(GL_ELEMENT_ARRAY_BUFFER, element_);
        }
#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
        for (GLuint i = 0; i < masks_.size(); ++i) {
            SampleMaski_(i, masks_[i]);
        }
#endif
#if XOS_GL >= 30 || XOS_GLES >= 32
        for (GLuint i = 0; i < outputs_.size(); ++i) {
            const auto& out = outputs_[i];
#if XOS_GL >= 30 || XOS_GLES >= 32
            if (out.blend_) {
                Enablei_(GL_BLEND, i);
            } else {
                Disablei_(GL_BLEND, i);
            }
            ColorMaski_(i, out.channels_[0], out.channels_[1], out.channels_[2], out.channels_[3]);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
            BlendFuncSeparatei_(i, out.src_rgb_, out.dst_rgb_, out.src_alpha_, out.dst_alpha_);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
#if XOS_GLES == 32
            /*
             * Advanced blend equations require the unified entry point.
             */
            if (out.equation_rgb_ == out.equation_alpha_) {
                BlendEquationi_(i, out.equation_rgb_);
            } else
#endif
            {
                BlendEquationSeparatei_(i, out.equation_rgb_, out.equation_alpha_);
            }
#endif
        }
#endif
#if XOS_GL >= 41
        for (GLuint i = 0; i < bounds_.size(); ++i) {
            ViewportIndexedfv_(i, bounds_[i].data());
            DepthRangeIndexed_(i, depths_[i][0], depths_[i][1]);
            ScissorIndexedv_(i, boxes_[i].data());
            if (scissors_[i]) {
                Enablei_(GL_SCISSOR_TEST, i);
            } else {
                Disablei_(GL_SCISSOR_TEST, i);
            }
        }
#endif
#if XOS_GL >= 42 || XOS_GLES >= 31
        for (GLuint i = 0; i < images_.size(); ++i) {
            const auto& image = images_[i];
            BindImageTexture_(
                i,
                image.name_,
                image.level_,
                image.layered_,
                image.layer_,
                image.access_,
                image.format_);
        }
#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
        for (GLuint i = 0; i < attributes_.size(); ++i) {
            /*
             * Setting an untouched zero stride can materialize a driver-computed
             * stride. Only issue pointer commands where they are needed.
             */
            VertexInput current;
            current.Capture(*this, i);
            const auto& saved = attributes_[i];
#if XOS_GL >= 43 || XOS_GLES >= 31
            if (!bindings_.empty()) {
                /*
                 * Separate format commands do not update the legacy pointer
                 * or stride. Reconstruct those first, then restore slot mappings.
                 */
                if (current.pointer_ != saved.pointer_ || current.stride_ != saved.stride_) {
                    saved.ApplyPointer(*this, i);
                }
                saved.ApplyFormat(*this, i);
                continue;
            }
#endif
            current.enabled_ = saved.enabled_;
#if XOS_GL < 30 && XOS_GLES < 30
            /*
             * Constant values are restored independently of the array source.
             */
            for (int channel = 0; channel < 4; ++channel) {
                current.current_[channel] = saved.current_[channel];
            }
#endif
            if (current != saved) {
                saved.ApplyPointer(*this, i);
            }
        }
#if XOS_GL >= 43 || XOS_GLES >= 31
        for (GLuint slot = 0; slot < bindings_.size(); ++slot) {
            bindings_[slot].Apply(*this, slot);
        }
#endif
        /*
         * Pointer commands temporarily select their own source buffers.
         */
        BindBuffer_(GL_ARRAY_BUFFER, array_buffer_binding_);
        for (GLuint i = 0; i < attributes_.size(); ++i) {
            if (attributes_[i].enabled_) {
                EnableVertexAttribArray_(i);
            } else {
                DisableVertexAttribArray_(i);
#if XOS_GL < 30 && XOS_GLES < 30
                if (XOS_GLES || i != 0) {
                    VertexAttrib4fv_(i, attributes_[i].current_);
                }
#endif
            }
        }
#endif
#if XOS_GL >= 30
        for (GLuint i = 0; i < clips_.size(); ++i) {
            SetEnabled(GL_CLIP_DISTANCE0 + i, clips_[i]);
        }
#endif
#if XOS_GL >= 40
        PatchParameterfv_(GL_PATCH_DEFAULT_INNER_LEVEL, inner_);
        PatchParameterfv_(GL_PATCH_DEFAULT_OUTER_LEVEL, outer_);
#endif
#if XOS_GL >= 40 || XOS_GLES >= 32
        PatchParameteri_(GL_PATCH_VERTICES, patch_vertices_);

#endif
#if XOS_GL && XOS_GL < 20
        DrawBuffer_(draw_buffer_);
#endif
#if XOS_GL >= 31 || XOS_GLES >= 32
        BindBuffer_(GL_TEXTURE_BUFFER, texture_buffer_);
#endif
#if XOS_GL >= 43 || XOS_GLES >= 32
        SetEnabled(GL_DEBUG_OUTPUT_SYNCHRONOUS, synchronous_);
        SetEnabled(GL_DEBUG_OUTPUT, debug_);
#endif
#if XOS_GL || XOS_GLES >= 30
        ReadBuffer_(read_buffer_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 30
        Hint_(GL_FRAGMENT_SHADER_DERIVATIVE_HINT, fragment_shader_derivative_hint_);

#endif
#if XOS_GL >= 20 || XOS_GLES >= 30
        /*
         * Keep the readback table at driver capacity. The default framebuffer
         * accepts a single destination, even on multi-output implementations.
         */
        auto count = routes_.size();
        while (count > 1 && routes_[count - 1] == GL_NONE) {
            --count;
        }
#if XOS_GL
        if (count == 1) {
            DrawBuffer_(routes_[0]);
        } else
#endif
        {
            DrawBuffers_(static_cast<GLsizei>(count), routes_.data());
        }
#endif
#if (XOS_GL >= 14 && XOS_GL <= 30) || XOS_GLES
        Hint_(GL_GENERATE_MIPMAP_HINT, generate_mipmap_hint_);

#endif
    }
};

}

/**
 * @brief Keeps an immutable reference for repeated restores and separate readback storage.
 */
struct Context::State {
    /**
     * @brief Saved values and a reusable verification table.
     */
    Detail::Snapshot reference_, readback_;

    /**
     * @brief True only after an uninterrupted capture.
     */
    bool saved_{};
#if XOS_GL >= 30 || XOS_GLES >= 30
    /**
     * @brief Owned layout reused by verification after caller storage expires.
     */
    std::vector<AttributeType> types_;
#endif
};

/**
 * @brief Resolves the compiled profile without calling GL.
 * @param resolve Host entry point lookup.
 * @throws std::bad_alloc If the state cannot be allocated.
 */
Context::Context(Resolver resolve) {
    if (!resolve) {
        return;
    }
    auto state = std::make_unique<State>();
    if (state->reference_.Initialize(resolve)) {
        /*
         * Share only addresses. Keep independent storage for readback.
         */
        static_cast<Detail::Dispatch&>(state->readback_) = state->reference_;
        state_                                           = std::move(state);
    }
}

/**
 * @brief Deletes only host memory.
 */
Context::~Context() = default;

/**
 * @brief Checks the dispatch table.
 * @return True if the profile is usable.
 */
bool Context::IsSupported() const noexcept {
    return state_ != nullptr;
}

/**
 * @brief Captures the calling thread's current context.
 * @return False if the current operation cannot be isolated.
 * @throws std::bad_alloc If storage allocation fails.
 */
bool Context::Save() {
    return Save({});
}

/**
 * @brief Checks the requested attribute layout before replacing the snapshot.
 * @param types Known setter types indexed by attribute location.
 * @return False when the layout or capture is unsupported.
 * @throws std::bad_alloc If the captured tables cannot grow.
 */
bool Context::Save(std::span<const AttributeType> types) {
    if (!state_ || !state_->reference_.IsIdle()) {
        return false;
    }
#if XOS_GL >= 30 || XOS_GLES >= 30
    if (!types.empty()) {
        Detail::GLint limit = 0;
        state_->reference_.GetIntegerv_(Detail::GL_MAX_VERTEX_ATTRIBS, &limit);
        if (limit <= 0 || types.size() > static_cast<std::size_t>(limit)) {
            return false;
        }
        for (auto type : types) {
            if (!Detail::VertexConstant::Supports(type)) {
                return false;
            }
        }
#if XOS_GL == 30
        if (types.front() != AttributeType::SKIP) {
            return false;
        }
#endif
    }
    state_->types_.assign(types.begin(), types.end());
#else
    if (!types.empty()) {
        return false;
    }
#endif
    state_->saved_ = false;
    state_->reference_.Capture(types);
    state_->saved_ = true;
    return true;
}

/**
 * @brief Restores the last capture in the same native context.
 * @return True when all tracked values match a second driver readback.
 * @throws std::bad_alloc If verification storage must grow.
 */
bool Context::Restore() const {
    if (!state_ || !state_->saved_ || !state_->reference_.IsIdle()) {
        return false;
    }
    state_->reference_.Apply();
#if XOS_GL >= 30 || XOS_GLES >= 30
    state_->readback_.Capture(state_->types_);
#else
    state_->readback_.Capture({});
#endif
    return state_->readback_ == state_->reference_;
}
}
