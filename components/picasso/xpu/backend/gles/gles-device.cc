/**
 * @file gles-device.cc
 * @brief GLES 3 submission in the caller's current context.
 */

#include "gles-device.h"
#include "../../platform/gles-functions.h"
#include "shader/solid.h"

#include <limits>

namespace XOS::Picasso::Xpu::Detail {

namespace {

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
     * @brief Release only private object names on the recording thread.
     */
    ~GlesDevice() override {
        gl_.delete_vertex_arrays_(1, &vao_);
        gl_.delete_buffers_(1, &buffer_);
        gl_.delete_framebuffers_(1, &frame_);
        gl_.delete_renderbuffers_(1, &color_);
        if (program_) {
            gl_.delete_program_(program_);
        }
    }

    /**
     * @brief Allocate resources after establishing RAII cleanup.
     * @param width Physical width.
     * @param height Physical height.
     * @throws std::runtime_error On initialization failure.
     */
    void Initialize(int width, int height);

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
     * @brief Submit strips in painter order.
     * @param bands Borrowed until return.
     * @param clear Initial ARGB or load on absence.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) override;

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
     * @brief Compile and attach one stage.
     * @param type Vertex or fragment stage.
     * @param source Null-terminated shader.
     * @throws std::runtime_error On compile failure.
     */
    void Attach(GLenum type, const char* source) {
        const auto shader = gl_.create_shader_(type);
        gl_.shader_source_(shader, 1, &source, nullptr);
        gl_.compile_shader_(shader);
        GLint compiled = 0;
        gl_.get_shaderiv_(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled) {
            gl_.attach_shader_(program_, shader);
        }

        /*
         * The program retains successfully attached stages until link and deletion.
         */
        gl_.delete_shader_(shader);
        if (!compiled) {
            throw std::runtime_error("GLES solid shader compilation failed");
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
     * @brief Pixel dimensions.
     */
    int width_ = 0, height_ = 0;

    /**
     * @brief Single-sample private framebuffer and RGBA8 storage.
     */
    GLuint frame_ = 0, color_ = 0;

    /**
     * @brief Linked program, private vertex array and streamed instance buffer.
     */
    GLuint program_ = 0, vao_ = 0, buffer_ = 0;

    /**
     * @brief True until all required state has been reestablished.
     */
    bool dirty_ = true;
};

/**
 * @brief Allocate framebuffer objects and link the strip shaders once.
 * @param width Pixel width.
 * @param height Pixel height.
 * @throws std::runtime_error On incompatible or missing current context.
 */
void GlesDevice::Initialize(int width, int height) {
    width_   = width;
    height_  = height;
    program_ = gl_.create_program_();
    Attach(GL_VERTEX_SHADER, kGlesVertex);
    Attach(GL_FRAGMENT_SHADER, kGlesFragment);
    gl_.link_program_(program_);
    GLint linked = 0;
    gl_.get_programiv_(program_, GL_LINK_STATUS, &linked);
    if (!linked) {
        throw std::runtime_error("GLES program link failed");
    }

    /*
     * Coverage arrives with each vertex. No multisample attachment is needed.
     */
    gl_.gen_framebuffers_(1, &frame_);
    gl_.gen_renderbuffers_(1, &color_);
    gl_.bind_framebuffer_(GL_FRAMEBUFFER, frame_);
    gl_.bind_renderbuffer_(GL_RENDERBUFFER, color_);
    gl_.renderbuffer_storage_(GL_RENDERBUFFER, GL_RGBA8, width, height);
    gl_.framebuffer_renderbuffer_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_);
    if (gl_.check_framebuffer_status_(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        throw std::runtime_error("Incomplete GLES color attachment");
    }
    gl_.gen_vertex_arrays_(1, &vao_);
    gl_.gen_buffers_(1, &buffer_);
    Check();
}

/**
 * @brief Restore raster, blend and input state used by every draw and clear.
 */
void GlesDevice::Bind() {
    if (!dirty_) {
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
    gl_.use_program_(program_);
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
 * @throws std::runtime_error On GL failure.
 */
void GlesDevice::Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) {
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
        gl_.draw_arrays_instanced_(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(bands.size()));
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
 * @brief Reset packing and convert bottom-up RGBA to top-down ARGB.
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
    std::vector<std::uint8_t> rgba(std::size_t(width_) * height_ * 4);
    gl_.read_pixels_(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    Check();
    const auto* bytes = rgba.data();
    for (int y = height_ - 1; y >= 0; --y) {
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
    device->Initialize(width, height);
    return device;
}

}
