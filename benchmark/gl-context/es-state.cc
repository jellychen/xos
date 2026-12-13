/**
 * @file es-state.cc
 * @brief Fault injection for desktop and embedded profiles without a driver.
 */

#include "components/gl-context/dispatch.h"

#include <string_view>

namespace {
using namespace XOS::GL;
using namespace XOS::GL::Detail;

#if defined(_WIN32)
#define TEST_CALL __stdcall
#else
#define TEST_CALL
#endif

/**
 * @brief Stateful subset of a GL driver. Unrelated commands are inert.
 */
struct Driver {
    /**
     * @brief Driver version, query occupancy and number of query probes.
     */
    static inline const char* version_ = "OpenGL ES 3.0";
    static inline GLenum      busy_{};
    static inline int         probes_{};

    /**
     * @brief Fault switch and state to preserve between successive replays.
     */
    static inline bool  ignore_alignment_{};
    static inline GLint mask_ = 85, patch_ = 5, texture_buffer_ = 42, equation_ = 0x8008;

    /**
     * @brief Pixel alignment, compressed block layout and profile-specific raster state.
     */
    static inline GLint   alignment_ = 8, block_ = 4;
    static inline GLfloat clamp_  = 2;
    static inline GLfloat box_[8] = {-2, -3, -4, 1, 2, 3, 4, 1};

    /**
     * @brief Reads the full bounding box or the desktop offset clamp.
     * @param name State selector.
     * @param values Destination array sized for this query.
     */
    static void TEST_CALL GetFloat(GLenum name, GLfloat* values) {
        if (name == GL_PRIMITIVE_BOUNDING_BOX) {
            for (int i = 0; i < 8; ++i) {
                values[i] = box_[i];
            }
        } else if (name == GL_POLYGON_OFFSET_CLAMP) {
            *values = clamp_;
        }
    }

    /**
     * @brief Applies a bounding box in clip coordinates.
     * @param x0 Lower x.
     * @param y0 Lower y.
     * @param z0 Lower z.
     * @param w0 Lower w.
     * @param x1 Upper x.
     * @param y1 Upper y.
     * @param z1 Upper z.
     * @param w1 Upper w.
     */
    static void TEST_CALL
    Box(GLfloat x0,
        GLfloat y0,
        GLfloat z0,
        GLfloat w0,
        GLfloat x1,
        GLfloat y1,
        GLfloat z1,
        GLfloat w1) {
        const GLfloat values[] = {x0, y0, z0, w0, x1, y1, z1, w1};
        for (int i = 0; i < 8; ++i) {
            box_[i] = values[i];
        }
    }

    /**
     * @brief Tracks only the third depth bias parameter.
     * @param factor Slope term.
     * @param units Constant term.
     * @param clamp Bias limit.
     */
    static void TEST_CALL
    Clamp([[maybe_unused]] GLfloat factor, [[maybe_unused]] GLfloat units, GLfloat clamp) {
        clamp_ = clamp;
    }

    /**
     * @brief Optionally drops an alignment write to exercise readback failure.
     * @param name Pixel layout selector.
     * @param value Requested setting.
     */
    static void TEST_CALL PixelStore(GLenum name, GLint value) {
        if (name == GL_PACK_ALIGNMENT && !ignore_alignment_) {
            alignment_ = value;
        }
        if (name == GL_UNPACK_COMPRESSED_BLOCK_WIDTH) {
            block_ = value;
        }
    }

    /**
     * @brief Returns a simulated ES version string.
     * @param name String selector.
     * @return Stable driver-owned version bytes.
     */
    static const unsigned char* TEST_CALL Version(GLenum name) {
        return name == GL_VERSION ? reinterpret_cast<const unsigned char*>(version_) : nullptr;
    }

    /**
     * @brief Reports whether the selected query has begun.
     * @param target Query target.
     * @param key Query parameter.
     * @param value Destination name.
     */
    static void TEST_CALL Query(GLenum target, GLenum key, GLint* value) {
        ++probes_;
        *value = key == GL_CURRENT_QUERY && target == busy_ ? 1 : 0;
    }

    /**
     * @brief Provides a small set of nonzero device limits and state values.
     * @param name State selector.
     * @param value Driver result.
     */
    static void TEST_CALL Get(GLenum name, GLint* value) {
        switch (name) {
        case GL_PACK_ALIGNMENT:                *value = alignment_; break;
        case GL_UNPACK_COMPRESSED_BLOCK_WIDTH: *value = block_; break;
        case GL_MAX_SAMPLE_MASK_WORDS:
        case GL_MAX_DRAW_BUFFERS:              *value = 1; break;
        case GL_PATCH_VERTICES:                *value = patch_; break;
        case GL_TEXTURE_BUFFER:                *value = texture_buffer_; break;
        default:                               *value = 0; break;
        }
    }

    /**
     * @brief Reads the mock sample mask or output blend rule.
     * @param name Indexed selector.
     * @param index Zero for this fixture.
     * @param value Driver result.
     */
    static void TEST_CALL Indexed(GLenum name, GLuint index, GLint* value) {
        if (index == 0 && name == GL_SAMPLE_MASK_VALUE) {
            *value = mask_;
        } else if (name == GL_BLEND_EQUATION_RGB || name == GL_BLEND_EQUATION_ALPHA) {
            *value = equation_;
        } else {
            *value = 0;
        }
    }

    /**
     * @brief Updates the first sample mask word.
     * @param index Sample mask word.
     * @param mask Requested bit pattern.
     */
    static void TEST_CALL Mask(GLuint index, GLbitfield mask) {
        if (index == 0) {
            mask_ = mask;
        }
    }

    /**
     * @brief Tracks the tessellation input size.
     * @param name Patch selector.
     * @param value Requested vertex count.
     */
    static void TEST_CALL Patch(GLenum name, GLint value) {
        if (name == GL_PATCH_VERTICES) {
            patch_ = value;
        }
    }

    /**
     * @brief Tracks generic texture buffer binding.
     * @param target Buffer target.
     * @param name Object name.
     */
    static void TEST_CALL Bind(GLenum target, GLuint name) {
        if (target == GL_TEXTURE_BUFFER) {
            texture_buffer_ = name;
        }
    }

    /**
     * @brief Tracks a unified blend equation on the first output.
     * @param index Draw buffer index.
     * @param mode Blend equation.
     */
    static void TEST_CALL Equation(GLuint index, GLenum mode) {
        if (index == 0) {
            equation_ = mode;
        }
    }
};

/**
 * @brief Supplies correctly typed inert callbacks for unrelated GL commands.
 * @param signature Registered function pointer type.
 * @return Address compatible with the actual command ABI.
 */
template <typename Result, typename... Args>
Proc Inert(Result(TEST_CALL* signature)(Args...)) {
    (void)signature;
    return reinterpret_cast<Proc>(static_cast<Result(TEST_CALL*)(Args...)>(
        [](Args...) TEST_CALL -> Result { return Result(); }));
}

/**
 * @brief Substitutes stateful handlers for the commands under test.
 * @param name Requested entry point.
 * @return Matching driver function.
 */
Proc Resolve(const char* name) {
    const std::string_view key(name);
    if (key == "glPixelStorei") {
        return reinterpret_cast<Proc>(Driver::PixelStore);
    }
    if (key == "glGetFloatv") {
        return reinterpret_cast<Proc>(Driver::GetFloat);
    }
    if (key == "glPrimitiveBoundingBox") {
        return reinterpret_cast<Proc>(Driver::Box);
    }
    if (key == "glPolygonOffsetClamp") {
        return reinterpret_cast<Proc>(Driver::Clamp);
    }
    if (key == "glGetString") {
        return reinterpret_cast<Proc>(Driver::Version);
    }
    if (key == "glGetQueryiv") {
        return reinterpret_cast<Proc>(Driver::Query);
    }
    if (key == "glGetIntegerv") {
        return reinterpret_cast<Proc>(Driver::Get);
    }
    if (key == "glGetIntegeri_v") {
        return reinterpret_cast<Proc>(Driver::Indexed);
    }
    if (key == "glSampleMaski") {
        return reinterpret_cast<Proc>(Driver::Mask);
    }
    if (key == "glPatchParameteri") {
        return reinterpret_cast<Proc>(Driver::Patch);
    }
    if (key == "glBindBuffer") {
        return reinterpret_cast<Proc>(Driver::Bind);
    }
    if (key == "glBlendEquationi") {
        return reinterpret_cast<Proc>(Driver::Equation);
    }
#define XOS_GL_ENTRY(result, entry, parameters)                           \
    if (key == "gl" #entry) {                                             \
        return Inert(static_cast<decltype(Dispatch::entry##_)>(nullptr)); \
    }
#include <xos-gl-entries.inc>
#undef XOS_GL_ENTRY
    return nullptr;
}

#undef TEST_CALL
}

/**
 * @brief Rejects old drivers and verifies failed writes are observable and retryable.
 * @return Zero if all preconditions and replay checks pass.
 */
int main() {
    Context state(Resolve);
    if (!state.IsSupported()) {
        return 1;
    }
#if XOS_GLES >= 31
    if (state.Save() || Driver::probes_) {
        return 2;
    }
    Driver::version_ = "OpenGL ES 3.1";
#if XOS_GLES == 32
    if (state.Save() || Driver::probes_) {
        return 2;
    }
    Driver::version_ = "OpenGL ES 3.2";
#endif
#endif
    if (!state.Save()) {
        return 3;
    }
#if XOS_GL_HAS_QUERY
    /*
     * All listed targets must block both operations without discarding the snapshot.
     */
    for (auto target : kQueryTargets) {
        Driver::busy_ = target;
        if (state.Save() || state.Restore()) {
            return 4;
        }
    }
    Driver::busy_ = 0;
#else
    if (Driver::probes_) {
        return 4;
    }
#endif
#if XOS_GLES == 32
    Driver::patch_          = 3;
    Driver::texture_buffer_ = 0;
    Driver::equation_       = 0;
    Driver::box_[6]         = 12;
#endif
#if XOS_GL >= 42
    Driver::block_ = 0;
#endif
#if XOS_GL >= 46
    Driver::clamp_ = 0;
#endif
#if XOS_GL >= 32 || XOS_GLES >= 31
    Driver::mask_ = 170;
#endif
    Driver::alignment_        = 1;
    Driver::ignore_alignment_ = true;
    if (state.Restore()) {
        return 5;
    }
    Driver::ignore_alignment_ = false;
    if (!state.Restore() || Driver::alignment_ != 8) {
        return 6;
    }
    return Driver::patch_ != 5 || Driver::texture_buffer_ != 42 || Driver::equation_ != 0x8008 ||
           Driver::mask_ != 85 || Driver::block_ != 4 || Driver::clamp_ != 2 ||
           Driver::box_[6] != 4;
}
