/**
 * @file gles-device.cc
 * @brief GLES 3 submission in the caller's current context.
 */

#include "gles-device.h"
#include "../pipeline-store.h"
#include "../../platform/gles-functions.h"
#include "../../core/gaussian-weights.h"
#include "../../core/paint-packet.h"
#include "shader/solid.h"
#include "shader/effects.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <vector>

namespace XOS::Picasso::Xpu::Detail {

namespace {

/**
 * @brief Linked programs and uniform locations valid only on the originating GL context.
 */
struct GlesPrograms {
    /**
     * @brief Release completed or partially linked names through the original dispatch.
     */
    ~GlesPrograms() {
        if (effects_) {
            release_(effects_);
        }
        if (program_) {
            release_(program_);
        }
    }

    /**
     * @brief Provider entry point retained for program destruction.
     */
    decltype(&glDeleteProgram) release_ = nullptr;

    /**
     * @brief Coverage drawing and optional layer composition executables.
     */
    GLuint program_ = 0, effects_ = 0;

    /**
     * @brief Fractional inverse shadow translation, packed as float bits.
     */
    GLint fraction_ = -1;

    /**
     * @brief Locations of pass parameters, sampling window and direct coefficients.
     */
    GLint operation_ = -1, crop_ = -1, taps_ = -1;

    /**
     * @brief Color adjustments and channel selection uniform locations.
     */
    GLint adjustment_ = -1, channels_ = -1;
};

/**
 * @brief Own only renderer-created names. The host keeps its context current until destruction.
 */
class GlesDevice final : public Device {
public:

    /**
     * @brief Validate the complete function set before touching GL state.
     * @param host Current context resolver.
     * @throws std::invalid_argument If a required procedure is missing.
     */
    explicit GlesDevice(const HostContext& host) : gl_(host) {
    }

    /**
     * @brief Reuse the parent's validated dispatch on the same current context.
     * @param functions Complete GLES procedure table borrowed for copying.
     * @param programs Linked stages shared with the parent framebuffer.
     */
    GlesDevice(const Functions& functions, const std::shared_ptr<GlesPrograms>& programs)
        : gl_(functions), programs_(programs) {
    }

    /**
     * @brief Release only private object names on the recording thread.
     */
    ~GlesDevice() override {
        gl_.delete_vertex_arrays_(1, &vao_);
        gl_.delete_buffers_(1, &buffer_);
        gl_.delete_framebuffers_(1, &frame_);
        if (texture_) {
            gl_.delete_framebuffers_(1, &filter_frame_);
            gl_.delete_textures_(2, scratch_.data());
            gl_.delete_textures_(1, &previous_);
            gl_.delete_textures_(1, &background_);
            gl_.delete_textures_(1, &input_);
            gl_.delete_textures_(1, &color_);
        } else {
            gl_.delete_renderbuffers_(1, &color_);
        }
    }

    /**
     * @brief Allocate resources after establishing RAII cleanup.
     * @param width Physical width.
     * @param height Physical height.
     * @param host Current context for the root, empty when inheriting the parent programs.
     * @throws std::runtime_error On initialization failure.
     */
    void Initialize(int width, int height, const HostContext& host);

    /**
     * @brief Invalidate bindings after the host issues GL commands on this context.
     */
    void ResetStatus() noexcept override {
        dirty_ = true;
    }

    /**
     * @brief Identify the native API.
     * @return Resolved backend.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::GLES;
    }

    /**
     * @brief Check the complete optional sampling, uniform and parent capture interface.
     * @return True if the provider supports texture-backed layer rendering.
     */
    [[nodiscard]] bool SupportsLayers() const noexcept override {
        return texture_ && gl_.active_texture_ && gl_.bind_sampler_ && gl_.get_uniform_location_ &&
               gl_.uniform4i_ && gl_.uniform4uiv_ && gl_.uniform1i_ && gl_.copy_tex_sub_image_;
    }

    /**
     * @brief Validate the device compositor and pointwise color transform.
     * @param effects Requested layer or aligned image filter.
     * @return True for supported blend modes and color transforms.
     */
    [[nodiscard]] bool SupportsEffects(const LayerEffects& effects) const noexcept override {
        return SupportsLayers() && effects.operation_ <= BlendOperator::HSL_LUMINOSITY;
    }

    /**
     * @brief Open a private child texture in the current GLES context.
     * @param width Positive crop width.
     * @param height Positive crop height.
     * @return Independent framebuffer with the same host interface.
     * @throws std::runtime_error On resource failure.
     */
    [[nodiscard]] std::unique_ptr<Device> CreateLayer(int width, int height) override {
        auto child = std::make_unique<GlesDevice>(gl_, programs_);
        dirty_     = true;
        child->Initialize(width, height, {});
        return child;
    }

    /**
     * @brief Draw an image or restore a layer with optional foreground filtering.
     * @param mesh Ordered geometry with clip coverage.
     * @param placements Unsupported repeated geometry, handled by the strip path.
     * @param clear Initial parent color if no preceding pass exists.
     * @param replace Reserved for the direct replacement path.
     * @param source Image or submitted framebuffer to sample.
     * @return False when ordinary geometry needs expansion.
     * @throws std::runtime_error On program or target failure.
     */
    bool SubmitMesh(
        std::span<const Instance>    mesh,
        std::span<const Placement>   placements,
        std::optional<std::uint32_t> clear,
        bool                         replace,
        const PixelSource*           source) override;

    /**
     * @brief Submit strips in painter order.
     * @param bands Borrowed until return.
     * @param clear Initial ARGB or load on absence.
     * @param replace Write source pixels directly instead of blending over the target.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear, bool replace)
        override;

    /**
     * @brief Replace every target pixel directly from an input image.
     * @param image Borrowed matching premultiplied ARGB image in top-down row order.
     * @throws UnsupportedOperation If texture uploads are unavailable.
     * @throws std::runtime_error On transfer failure.
     */
    void Write(const Picasso::Image& image) override;

    /**
     * @brief Synchronize previous submissions.
     * @throws std::runtime_error On device failure.
     */
    void Wait() override;

    /**
     * @brief Copy completed pixels into host memory.
     * @param image Matching top-down destination.
     * @throws std::runtime_error On readback failure.
     */
    void Read(Picasso::Image& image) override;

private:

    /**
     * @brief Report driver failures at operation boundaries.
     * @throws std::runtime_error On a pending GL error.
     */
    void Check() const {
        const auto error = gl_.get_error_();
        if (error != GL_NO_ERROR) {
            throw std::runtime_error("GLES error " + std::to_string(error));
        }
    }

    /**
     * @brief Grow a sampled texture without discarding compatible storage.
     * @param texture Owned texture name.
     * @param size Existing allocation width and height, updated on success.
     * @param width Minimum width in pixels.
     * @param height Minimum height in pixels.
     * @throws std::runtime_error On allocation failure.
     */
    void Reserve(GLuint& texture, std::array<int, 2>& size, int width, int height);

    /**
     * @brief Stage a native image in the current texture unit.
     * @param image Borrowed pixels including any inter-row padding.
     * @param texture Existing RGBA texture with at least the image dimensions.
     * @throws std::bad_alloc If the conversion buffer cannot grow.
     */
    void Upload(const Image& image, GLuint texture);

    /**
     * @brief Apply both axes with independent byte stores between dependent windows.
     * @param texture Submitted source texture.
     * @param width Visible source width.
     * @param height Visible source height.
     * @param kernel Bounded box or discrete convolution settings.
     * @param shift Integral shadow displacement, applied once per axis.
     * @param guard Extra bilinear shadow row and column, zero or one.
     * @return Texture containing the final filtered pixels in its lower left corner.
     * @throws std::runtime_error On allocation or framebuffer failure.
     */
    [[nodiscard]] GLuint Filter(
        GLuint                            texture,
        int                               width,
        int                               height,
        const Picasso::Detail::BoxKernel& kernel,
        std::array<int, 2>                shift = {},
        int                               guard = 0);

    /**
     * @brief Link compatible strip stages and resolve their uniform locations once.
     * @return Programs owned by this canvas and optionally its host cache.
     * @throws std::runtime_error On shader compilation, linking or uniform failure.
     */
    [[nodiscard]] std::shared_ptr<GlesPrograms> LinkPrograms();

    /**
     * @brief Link a strip program with a selected fragment stage.
     * @param program Owned name receiving the linked object.
     * @param fragment Null-terminated fragment source.
     * @throws std::runtime_error On compilation or linking failure.
     */
    void Link(GLuint& program, const char* fragment) {
        program = gl_.create_program_();
        Attach(program, GL_VERTEX_SHADER, kGlesVertex);
        Attach(program, GL_FRAGMENT_SHADER, fragment);
        gl_.link_program_(program);
        GLint linked = 0;
        gl_.get_programiv_(program, GL_LINK_STATUS, &linked);
        if (!linked) {
            throw std::runtime_error("GLES program link failed");
        }
    }

    /**
     * @brief Compile and attach one stage.
     * @param program Program receiving this stage.
     * @param type Vertex or fragment stage.
     * @param source Null-terminated shader.
     * @throws std::runtime_error On compile failure.
     */
    void Attach(GLuint program, GLenum type, const char* source) {
        const auto shader = gl_.create_shader_(type);
        gl_.shader_source_(shader, 1, &source, nullptr);
        gl_.compile_shader_(shader);
        GLint compiled = 0;
        gl_.get_shaderiv_(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled) {
            gl_.attach_shader_(program, shader);
        }

        /*
         * The program retains successfully attached stages until link and deletion.
         */
        gl_.delete_shader_(shader);
        if (!compiled) {
            throw std::runtime_error("GLES shader compilation failed");
        }
    }

    /**
     * @brief Reestablish renderer state after external use or readback.
     */
    void Bind();

    /**
     * @brief All calls, including destruction, use this context's provider.
     */
    Functions gl_;

    /**
     * @brief Linked stages retained independently of transient framebuffer storage.
     */
    std::shared_ptr<GlesPrograms> programs_;

    /**
     * @brief Pixel dimensions.
     */
    int width_ = 0, height_ = 0;

    /**
     * @brief Single-sample private framebuffer and RGBA8 storage.
     */
    GLuint frame_ = 0, color_ = 0;

    /**
     * @brief True when the provider resolves the complete texture transfer group.
     */
    bool texture_ = false;

    /**
     * @brief Tight RGBA transfer storage retained across frames for byte-order conversion.
     */
    std::vector<std::uint8_t> rgba_;

    /**
     * @brief Private vertex array and streamed instance buffer.
     */
    GLuint vao_ = 0, buffer_ = 0;

    /**
     * @brief Temporary framebuffer used for alternating blur passes.
     */
    GLuint filter_frame_ = 0;

    /**
     * @brief Original destination and uploaded source texture names.
     */
    GLuint previous_ = 0, input_ = 0;

    /**
     * @brief Preserved background texture and extent while the foreground reuses scratch.
     */
    GLuint             background_ = 0;
    std::array<int, 2> background_size_{};

    /**
     * @brief Allocated widths and heights of the destination snapshot and source.
     */
    std::array<int, 2> previous_size_{}, input_size_{};

    /**
     * @brief Alternating filter textures and their respective allocation extents.
     */
    std::array<GLuint, 2>             scratch_{};
    std::array<std::array<int, 2>, 2> sizes_{};

    /**
     * @brief Retained normalized coefficients for a discrete Gaussian axis.
     */
    GaussianWeights weights_;

    /**
     * @brief True until all required state has been reestablished.
     */
    bool dirty_ = true;
};

/**
 * @brief Initialize the program set for this provider before publishing it.
 * @return Linked names with sampler bindings and uniform locations.
 * @throws std::runtime_error If an entry fails to compile or a GL error remains.
 */
std::shared_ptr<GlesPrograms> GlesDevice::LinkPrograms() {
    auto result      = std::make_shared<GlesPrograms>();
    result->release_ = gl_.delete_program_;
    Link(result->program_, kGlesFragment);
    /*
     * The reduced interface can submit strips without texture operations.
     * Give each sampled attachment its own unit in the full program.
     */
    if (SupportsLayers()) {
        Link(result->effects_, kGlesEffects);
        gl_.use_program_(result->effects_);
        gl_.uniform1i_(gl_.get_uniform_location_(result->effects_, "sourceImage"), 0);
        gl_.uniform1i_(gl_.get_uniform_location_(result->effects_, "parentImage"), 1);
        gl_.uniform1i_(gl_.get_uniform_location_(result->effects_, "auxiliaryImage"), 2);
        result->operation_  = gl_.get_uniform_location_(result->effects_, "operation");
        result->fraction_   = gl_.get_uniform_location_(result->effects_, "shadowOffset");
        result->crop_       = gl_.get_uniform_location_(result->effects_, "crop");
        result->taps_       = gl_.get_uniform_location_(result->effects_, "coefficients[0]");
        result->adjustment_ = gl_.get_uniform_location_(result->effects_, "adjustment");
        result->channels_   = gl_.get_uniform_location_(result->effects_, "channels");
    }
    Check();
    return result;
}

/**
 * @brief Allocate framebuffer objects and acquire compatible linked programs.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Borrowed root context, unused by child targets.
 * @throws std::runtime_error On incompatible or missing current context.
 */
void GlesDevice::Initialize(int width, int height, const HostContext& host) {
    /*
     * Query the current context once before submitting binary geometry.
     */
    GLint precision = 0;
    gl_.get_integerv_(GL_SUBPIXEL_BITS, &precision);
    center_bias_ = 1.0 / (1u << std::clamp(precision, 0, 8));
    width_       = width;
    height_      = height;

    /*
     * Coverage arrives with each vertex. No multisample attachment is needed.
     */
    gl_.gen_framebuffers_(1, &frame_);
    gl_.bind_framebuffer_(GL_FRAMEBUFFER, frame_);
    texture_ = gl_.gen_textures_ && gl_.bind_texture_ && gl_.tex_storage_ &&
               gl_.framebuffer_texture_ && gl_.delete_textures_ && gl_.tex_sub_image_;
    if (texture_) {
        /*
         * Preserve the host binding on its active unit. Immutable storage is
         * allocated without interpreting host unpack pointers or buffer offsets.
         */
        GLint previous = 0;
        gl_.get_integerv_(GL_TEXTURE_BINDING_2D, &previous);
        gl_.gen_textures_(1, &color_);
        gl_.bind_texture_(GL_TEXTURE_2D, color_);
        gl_.tex_storage_(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
        gl_.bind_texture_(GL_TEXTURE_2D, previous);
        gl_.framebuffer_texture_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_, 0);
    } else {
        /*
         * External dispatch tables predating texture uploads retain their
         * original single-sample renderbuffer and ordered strip support.
         */
        gl_.gen_renderbuffers_(1, &color_);
        gl_.bind_renderbuffer_(GL_RENDERBUFFER, color_);
        gl_.renderbuffer_storage_(GL_RENDERBUFFER, GL_RGBA8, width, height);
        gl_.framebuffer_renderbuffer_(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_);
    }
    if (gl_.check_framebuffer_status_(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        throw std::runtime_error("Incomplete GLES color attachment");
    }
    /*
     * Programs and their uniform locations are context state. Children
     * inherit them, while root canvases may share a host-owned cache.
     */
    if (!programs_) {
        programs_ = PipelineStore::Acquire<GlesPrograms>(
            host, Backend::GLES, host.context_, [&] { return LinkPrograms(); });
        if (bool(programs_->effects_) != SupportsLayers()) {
            throw std::invalid_argument("GLES pipeline cache requires a stable function provider");
        }
    }
    if (SupportsLayers()) {
        gl_.gen_framebuffers_(1, &filter_frame_);
    }
    gl_.gen_vertex_arrays_(1, &vao_);
    gl_.gen_buffers_(1, &buffer_);
    Check();
}

/**
 * @brief Restore raster, blend and input state used by every draw and clear.
 */
void GlesDevice::Bind() {
    if (!dirty_ && !programs_->effects_) {
        return;
    }

    /*
     * External scissor, masks and coverage can affect clears as well as draws.
     */
    for (GLenum cap :
         {GL_CULL_FACE,
          GL_DEPTH_TEST,
          GL_STENCIL_TEST,
          GL_SCISSOR_TEST,
          GL_DITHER,
          GL_RASTERIZER_DISCARD,
          GL_SAMPLE_ALPHA_TO_COVERAGE,
          GL_SAMPLE_COVERAGE,
          GL_POLYGON_OFFSET_FILL}) {
        gl_.disable_(cap);
    }
    gl_.viewport_(0, 0, width_, height_);
    gl_.color_mask_(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl_.enable_(GL_BLEND);
    gl_.blend_equation_(GL_FUNC_ADD);
    gl_.blend_func_(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl_.bind_framebuffer_(GL_FRAMEBUFFER, frame_);
    constexpr GLenum kColor = GL_COLOR_ATTACHMENT0;
    gl_.draw_buffers_(1, &kColor);
    gl_.use_program_(programs_->program_);
    gl_.bind_vertex_array_(vao_);
    gl_.bind_buffer_(GL_ARRAY_BUFFER, buffer_);

    /*
     * Reinstall private VAO contents in case the host modified the bound array.
     */
    for (GLuint i = 0; i < 3; ++i) {
        gl_.enable_vertex_attrib_array_(i);
        gl_.vertex_attrib_divisor_(i, 1);
    }
    gl_.vertex_attrib_pointer_(0, 4, GL_FLOAT, GL_FALSE, sizeof(Instance), nullptr);
    gl_.vertex_attrib_pointer_(
        1, 4, GL_FLOAT, GL_FALSE, sizeof(Instance), reinterpret_cast<void*>(16));
    gl_.vertex_attrib_i_pointer_(
        2, 2, GL_UNSIGNED_INT, sizeof(Instance), reinterpret_cast<void*>(32));
    Check();
    dirty_ = false;
}

/**
 * @brief Stream complete batches so the driver can orphan busy storage.
 * @param bands Ordered strips.
 * @param clear Optional replacement color.
 * @param replace Write source pixels directly instead of blending over the target.
 * @throws std::runtime_error On GL failure.
 */
void GlesDevice::Submit(
    std::span<const Instance>    bands,
    std::optional<std::uint32_t> clear,
    bool                         replace) {
    Bind();
    if (clear) {
        gl_.clear_color_(
            ((*clear >> 16) & 255) / 255.f,
            ((*clear >> 8) & 255) / 255.f,
            (*clear & 255) / 255.f,
            (*clear >> 24) / 255.f);
        gl_.clear_(GL_COLOR_BUFFER_BIT);
    }
    if (!bands.empty()) {
        gl_.buffer_data_(GL_ARRAY_BUFFER, bands.size_bytes(), bands.data(), GL_STREAM_DRAW);
        if (replace) {
            gl_.disable_(GL_BLEND);
        }
        gl_.draw_arrays_instanced_(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(bands.size()));
        if (replace) {
            gl_.enable_(GL_BLEND);
        }
    }
    gl_.flush_();
    Check();
}

/**
 * @brief Finish outstanding context work only on explicit request.
 * @throws std::runtime_error On GL failure.
 */
void GlesDevice::Wait() {
    gl_.finish_();
    Check();
}

/**
 * @brief Copy a complete premultiplied image to the color texture in one transfer.
 * @param image Matching source with arbitrary native stride.
 * @throws UnsupportedOperation If the provider lacks texture upload functions.
 * @throws std::runtime_error On a GL error.
 * @throws std::bad_alloc On staging allocation failure.
 */
void GlesDevice::Write(const Picasso::Image& image) {
    if (!texture_) {
        throw UnsupportedOperation("GLES image upload unavailable");
    }
    Upload(image, color_);
    gl_.flush_();
    Check();
}

/**
 * @brief Convert source channel order and reset any external pixel addressing state.
 * @param image Borrowed native rows in display order.
 * @param texture Recipient with sufficient storage.
 * @throws std::bad_alloc If the transfer plane cannot grow.
 */
void GlesDevice::Upload(const Image& image, GLuint texture) {
    /*
     * The GLES vertex shader reflects the vertical coordinate. CPU row zero
     * therefore maps to texture row zero, with no intermediate vertical flip.
     */
    rgba_.resize(std::size_t(image.Width()) * image.Height() * 4);
    auto* destination = rgba_.data();
    for (int y = 0; y < image.Height(); ++y) {
        for (const auto pixel : image.Row(y)) {
            destination[0] = std::uint8_t(pixel >> 16);
            destination[1] = std::uint8_t(pixel >> 8);
            destination[2] = std::uint8_t(pixel);
            destination[3] = std::uint8_t(pixel >> 24);
            destination += 4;
        }
    }

    /*
     * A host unpack buffer changes client pointers into byte offsets. Explicitly
     * reset all 2D addressing state before passing borrowed host memory.
     */
    GLint previous = 0;
    gl_.get_integerv_(GL_TEXTURE_BINDING_2D, &previous);
    gl_.bind_buffer_(GL_PIXEL_UNPACK_BUFFER, 0);
    gl_.pixel_storei_(GL_UNPACK_ALIGNMENT, 1);
    for (GLenum name : {GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS}) {
        gl_.pixel_storei_(name, 0);
    }
    gl_.bind_texture_(GL_TEXTURE_2D, texture);
    gl_.tex_sub_image_(
        GL_TEXTURE_2D,
        0,
        0,
        0,
        image.Width(),
        image.Height(),
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        rgba_.data());
    gl_.bind_texture_(GL_TEXTURE_2D, previous);
}

/**
 * @brief Allocate immutable scratch on the active texture unit only when growth is needed.
 * @param texture Texture name kept until replacement or device destruction.
 * @param size Allocation extent in pixels.
 * @param width Required columns.
 * @param height Required rows.
 * @throws std::runtime_error If allocation fails.
 */
void GlesDevice::Reserve(GLuint& texture, std::array<int, 2>& size, int width, int height) {
    if (width <= size[0] && height <= size[1]) {
        return;
    }
    gl_.delete_textures_(1, &texture);
    size = {};
    gl_.gen_textures_(1, &texture);
    gl_.bind_texture_(GL_TEXTURE_2D, texture);
    gl_.tex_storage_(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
    Check();
    size = {width, height};
}

/**
 * @brief Apply a direct convolution or three shrinking moving average windows per axis.
 * @param texture Foreground input on texture unit zero.
 * @param width Logical width of the original crop.
 * @param height Logical height of the original crop.
 * @param kernel Resolved direct sigmas, radii and extension rule.
 * @param shift Integral shadow displacement in source pixels.
 * @param guard Extra row and column for tinted bilinear sampling.
 * @return Last written texture with logical dimensions restored.
 * @throws std::runtime_error On framebuffer failure.
 */
GLuint GlesDevice::Filter(
    GLuint                            texture,
    int                               width,
    int                               height,
    const Picasso::Detail::BoxKernel& kernel,
    std::array<int, 2>                shift,
    int                               guard) {
    /*
     * The viewport clips the final partial rows. Scratch textures may be
     * larger than the logical image and are never read outside the last write.
     */
    constexpr Instance kFull{
        {-1, 1, -1,  1},
        { 1, 1, -1, -1},
        0xffffffffu
    };
    gl_.buffer_data_(GL_ARRAY_BUFFER, sizeof(kFull), &kFull, GL_STREAM_DRAW);
    gl_.bind_framebuffer_(GL_FRAMEBUFFER, filter_frame_);
    unsigned slot = 0;
    for (int axis = 0; axis < 2; ++axis) {
        const auto& windows = axis ? kernel.vertical_ : kernel.horizontal_;
        if (!windows[0] && !guard && !shift[axis]) {
            continue;
        }
        const auto coefficients = kernel.direct_[axis];
        if (coefficients) {
            gl_.uniform4uiv_(programs_->taps_, windows[0] + 1, weights_.Resolve(coefficients));
        }
        int padding = 0;
        for (int pass = 0; pass < (coefficients || !windows[0] ? 1 : 3); ++pass) {
            /*
             * Extend the original input once. Intermediate windows retain
             * precisely the samples consumed by the following passes.
             */
            const int remaining = pass == 0 ? windows[1] + windows[2] : pass == 1 ? windows[2] : 0;
            const int w         = width + guard + (axis ? 0 : 2 * remaining);
            const int h         = height + (axis ? 2 * remaining + guard : 0);
            const int delta     = remaining - padding + (pass ? 0 : shift[axis]);
            Reserve(scratch_[slot], sizes_[slot], w, h);
            gl_.framebuffer_texture_(
                GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, scratch_[slot], 0);
            if (gl_.check_framebuffer_status_(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                throw std::runtime_error("Incomplete GLES filter attachment");
            }
            gl_.viewport_(0, 0, w, h);
            gl_.bind_texture_(GL_TEXTURE_2D, texture);
            gl_.uniform4i_(
                programs_->operation_, coefficients ? 2 : 1, axis, windows[pass], kernel.clamp_);
            gl_.uniform4i_(
                programs_->crop_,
                axis ? 0 : delta,
                axis ? delta : 0,
                width + (axis ? guard : 2 * padding) + (!axis && pass ? guard : 0),
                height + (axis ? 2 * padding : 0) + (axis && pass ? guard : 0));
            gl_.draw_arrays_instanced_(GL_TRIANGLE_STRIP, 0, 4, 1);
            texture = scratch_[slot];
            slot ^= 1;
            padding = remaining;
        }
    }
    return texture;
}

/**
 * @brief Restore a layer or sampled image through a single-sample GLES framebuffer.
 * @param mesh Clipped strip geometry with coverage.
 * @param placements Repetitions reserved for the ordinary strip path.
 * @param clear Initial color, or load if the parent already contains draws.
 * @param replace Direct upload flag reserved for complete replacements.
 * @param source Borrowed texture or input pixels.
 * @return True if this pass was handled.
 * @throws std::runtime_error On GL or resource failure.
 */
bool GlesDevice::SubmitMesh(
    std::span<const Instance>    mesh,
    std::span<const Placement>   placements,
    std::optional<std::uint32_t> clear,
    bool                         replace,
    const PixelSource*           source) {
    if (!source || !programs_->effects_ || !placements.empty() || replace || mesh.empty()) {
        return false;
    }
    const PaintPacket  packet(*source, width_, height_);
    const LayerEffects identity;
    const auto&        plan = source->layer_ ? *source->layer_ : identity;

    /*
     * GLES 3 has no portable framebuffer fetch. Capture the preceding color
     * before attaching the first filter target and blend in integer arithmetic.
     */
    Bind();
    if (clear) {
        gl_.clear_color_(
            ((*clear >> 16) & 255) / 255.f,
            ((*clear >> 8) & 255) / 255.f,
            (*clear & 255) / 255.f,
            (*clear >> 24) / 255.f);
        gl_.clear_(GL_COLOR_BUFFER_BIT);
    }
    dirty_ = true;
    gl_.disable_(GL_BLEND);
    gl_.use_program_(programs_->effects_);
    gl_.active_texture_(GL_TEXTURE1);
    gl_.bind_sampler_(1, 0);
    Reserve(previous_, previous_size_, width_, height_);
    gl_.bind_texture_(GL_TEXTURE_2D, previous_);
    gl_.read_buffer_(GL_COLOR_ATTACHMENT0);
    gl_.copy_tex_sub_image_(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width_, height_);
    /*
     * All declared samplers need complete, non-aliasing textures during
     * intermediate passes, including when the shader skips their reads.
     */
    gl_.active_texture_(GL_TEXTURE2);
    gl_.bind_sampler_(2, 0);
    gl_.bind_texture_(GL_TEXTURE_2D, previous_);
    gl_.active_texture_(GL_TEXTURE0);
    gl_.bind_sampler_(0, 0);

    /*
     * Only external images need an upload. A nested group is already visible
     * as a texture in this context after its last draw.
     */
    const int width = source->image_.Width(), height = source->image_.Height();
    GLuint    texture = 0;
    if (source->paint_ && source->paint_->mode_[0] < PaintSource::PATTERN) {
        /*
         * An analytic brush needs a complete sampler binding but no upload.
         */
        texture = previous_;
    } else if (source->attachment_) {
        texture = static_cast<const GlesDevice&>(*source->attachment_).color_;
    } else {
        Reserve(input_, input_size_, width, height);
        Upload(source->image_, input_);
        texture = input_;
    }
    GLuint auxiliary = texture;
    if (plan.backdrop_) {
        /*
         * Capture the parent's full neighborhood. A simultaneous foreground
         * filter will overwrite both scratch slots, so preserve the result first.
         */
        auxiliary = Filter(previous_, width_, height_, *plan.backdrop_);
        if (plan.content_ && auxiliary != previous_) {
            Reserve(background_, background_size_, width_, height_);
            gl_.bind_texture_(GL_TEXTURE_2D, background_);
            gl_.read_buffer_(GL_COLOR_ATTACHMENT0);
            gl_.copy_tex_sub_image_(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width_, height_);
            auxiliary = background_;
        }
    }
    if (plan.content_ || plan.shadow_color_) {
        /*
         * An unblurred shadow only translates its alpha mask. The zero
         * radius pass also supplies the extra row for fractional sampling.
         */
        constexpr Picasso::Detail::BoxKernel kIdentity{};
        texture = Filter(
            texture,
            width,
            height,
            plan.content_ ? *plan.content_ : kIdentity,
            plan.shift_,
            plan.fraction_[0] != 0 || plan.fraction_[1] != 0);
    }
    if (plan.backdrop_ || plan.content_ || plan.shadow_color_) {
        gl_.active_texture_(GL_TEXTURE2);
        gl_.bind_texture_(GL_TEXTURE_2D, auxiliary);
        gl_.active_texture_(GL_TEXTURE0);
        gl_.bind_framebuffer_(GL_FRAMEBUFFER, frame_);
        gl_.viewport_(0, 0, width_, height_);
    }

    /*
     * Only the final pass applies color adjustment, group opacity and clipping.
     */
    gl_.bind_texture_(GL_TEXTURE_2D, texture);
    if (const auto* paint = source->paint_) {
        const auto parameters = packet.Parameters();
        if (!parameters.empty()) {
            gl_.uniform4uiv_(programs_->taps_, GLsizei(parameters.size() / 4), parameters.data());
        }
        if (paint->brush_ && paint->brush_->bitmap_) {
            const auto& pattern = *paint->brush_->bitmap_;
            gl_.active_texture_(GL_TEXTURE2);
            Reserve(background_, background_size_, pattern.Width(), pattern.Height());
            Upload(pattern, background_);
            gl_.bind_texture_(GL_TEXTURE_2D, background_);
            gl_.active_texture_(GL_TEXTURE0);
            gl_.bind_texture_(GL_TEXTURE_2D, texture);
        }
        gl_.uniform4i_(
            programs_->operation_,
            0,
            int(paint->DrawMode()),
            std::bit_cast<int>(paint->ink_[0]),
            int(paint->ink_[1]));
    } else if (source->mask_) {
        gl_.uniform4i_(
            programs_->operation_,
            0,
            3 + int(plan.operation_),
            std::bit_cast<int>(mesh.front().color_),
            source->mask_opacity_);
    } else {
        gl_.uniform4i_(
            programs_->operation_,
            0,
            plan.backdrop_       ? 1
            : plan.shadow_color_ ? 2
                                 : 0,
            int(plan.operation_),
            int(mesh.front().color_ >> 24));
    }
    gl_.uniform4i_(programs_->crop_, source->x_, source->y_, width, height);
    gl_.uniform4i_(
        programs_->adjustment_, plan.saturation_, plan.gain_, plan.bias_, plan.alpha_scale_);
    /*
     * The previous convolution has consumed its tap table. Reuse those
     * slots for the straight RGBA matrix in the final composition pass.
     */
    if (plan.shadow_color_) {
        gl_.uniform4i_(
            programs_->fraction_,
            std::bit_cast<int>(plan.fraction_[0]),
            std::bit_cast<int>(plan.fraction_[1]),
            0,
            0);
    }
    if (plan.matrix_) {
        std::array<unsigned, LayerEffects::matrix_words_> matrix;
        plan.PackMatrix(matrix.data());
        gl_.uniform4uiv_(programs_->taps_, GLsizei(matrix.size() / 4), matrix.data());
    }
    gl_.uniform4i_(
        programs_->channels_,
        plan.matrix_ ? -1 : int(plan.shifts_[0]),
        plan.shifts_[1],
        plan.shifts_[2],
        std::bit_cast<int>(plan.shadow_color_));
    gl_.buffer_data_(GL_ARRAY_BUFFER, mesh.size_bytes(), mesh.data(), GL_STREAM_DRAW);
    gl_.draw_arrays_instanced_(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(mesh.size()));
    gl_.flush_();
    Check();
    return true;
}

/**
 * @brief Read the vertically reflected attachment in row order and convert RGBA to ARGB.
 * @param image Matching image.
 * @throws std::runtime_error On read failure.
 */
void GlesDevice::Read(Picasso::Image& image) {
    Bind();
    dirty_ = true;

    gl_.read_buffer_(GL_COLOR_ATTACHMENT0);

    /*
     * A host PBO would interpret the output address as a byte offset.
     */
    gl_.bind_buffer_(GL_PIXEL_PACK_BUFFER, 0);
    gl_.pixel_storei_(GL_PACK_ALIGNMENT, 1);
    for (GLenum name : {GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS}) {
        gl_.pixel_storei_(name, 0);
    }
    rgba_.resize(std::size_t(width_) * height_ * 4);
    gl_.read_pixels_(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, rgba_.data());
    Check();
    const auto* bytes = rgba_.data();
    for (int y = 0; y < height_; ++y) {
        for (auto& pixel : image.Row(y)) {
            pixel = (std::uint32_t(bytes[3]) << 24) | (std::uint32_t(bytes[0]) << 16) |
                    (std::uint32_t(bytes[1]) << 8) | bytes[2];
            bytes += 4;
        }
    }
}

}

/**
 * @brief Use the host's current context for all resources.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Native GL provider.
 * @return Owned graphics objects without context ownership.
 * @throws std::runtime_error If initialization fails.
 * @throws std::invalid_argument For missing function addresses.
 */
std::unique_ptr<Device> MakeGlesDevice(int width, int height, const HostContext& host) {
    auto device = std::make_unique<GlesDevice>(host);
    device->Initialize(width, height, host);
    return device;
}

}
