/**
 * @file round-trip.cc
 * @brief Exercises snapshots against a real offscreen context.
 */

#include "components/gl-context/context.h"
#include "test-api.h"

#include <cstdio>
#include <dlfcn.h>

/**
 * @brief Looks up a linked core entry point.
 * @param name GL symbol name.
 * @return Function address or null.
 */
static XOS::GL::Proc Resolve(const char* name) {
    return reinterpret_cast<XOS::GL::Proc>(dlsym(RTLD_DEFAULT, name));
}

#if XOS_GLES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#elif XOS_GL
#include <OpenGL/OpenGL.h>
#endif

/**
 * @brief Mutates independent state groups between captures.
 * @return True if replay is repeatable and leaves no GL errors.
 */
static bool CheckSnapshot() {
    XOS::GL::Context snapshot(Resolve);
    if (snapshot.Restore()) {
        return false;
    }
    glViewport(7, 8, 123, 67);
    glEnable(GL_BLEND);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
#if XOS_GL >= 13 || XOS_GLES
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, texture);
#endif
    if (!snapshot.Save() || glGetError() != GL_NO_ERROR) {
        return false;
    }
#if XOS_GL >= 33 || XOS_GLES >= 30
    GLuint query = 0;
    glGenQueries(1, &query);
    glBeginQuery(GL_ANY_SAMPLES_PASSED, query);
    if (snapshot.Save() || snapshot.Restore()) {
        return false;
    }
    glEndQuery(GL_ANY_SAMPLES_PASSED);
    glDeleteQueries(1, &query);
#endif
    for (int pass = 0; pass < 2; ++pass) {
        glDisable(GL_BLEND);
        glViewport(0, 0, 1, 1);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
#if XOS_GL >= 13 || XOS_GLES
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
#endif
        if (!snapshot.Restore()) {
            return false;
        }
        GLint box[4]{}, alignment = 0;
        glGetIntegerv(GL_VIEWPORT, box);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
        if (!glIsEnabled(GL_BLEND) || box[0] != 7 || box[1] != 8 || box[2] != 123 || box[3] != 67 ||
            alignment != 1) {
            return false;
        }
#if XOS_GL >= 13 || XOS_GLES
        GLint bound = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        if (static_cast<GLuint>(bound) != texture) {
            return false;
        }
#endif
    }
#if XOS_GL >= 13 || XOS_GLES
    glDeleteTextures(1, &texture);
#endif
    glDisable(GL_BLEND);
    return snapshot.Save() && snapshot.Restore() && !glIsEnabled(GL_BLEND) &&
           glGetError() == GL_NO_ERROR;
}

/**
 * @brief Checks the selectors and vertex sources that can leak across draws.
 * @return True when both replay and independent queries reproduce the original values.
 */
static bool CheckSources() {
    XOS::GL::Context snapshot(Resolve);
#if XOS_GL && XOS_GL < 20
    glDrawBuffer(GL_FRONT);
#endif
#if XOS_GL && XOS_GL < 30
    glReadBuffer(GL_FRONT);
#endif
#if XOS_GL >= 40
    const GLfloat inner[] = {2, 3};
    const GLfloat outer[] = {4, 5, 6, 7};
    glPatchParameterfv(GL_PATCH_DEFAULT_INNER_LEVEL, inner);
    glPatchParameterfv(GL_PATCH_DEFAULT_OUTER_LEVEL, outer);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
    /*
     * The selected array buffer must be different from the attribute source.
     */
    GLuint buffers[2]{};
    glGenBuffers(2, buffers);
    glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
    glBufferData(GL_ARRAY_BUFFER, 256, nullptr, GL_STATIC_DRAW);
    glVertexAttribPointer(1, 2, GL_SHORT, GL_TRUE, 16, reinterpret_cast<void*>(8));
    glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, buffers[1]);
    glBufferData(GL_ARRAY_BUFFER, 256, nullptr, GL_STATIC_DRAW);
#endif
#if XOS_GL >= 33 || XOS_GLES >= 30
    glVertexAttribDivisor(1, 3);
#endif
#if XOS_GLES >= 31 || XOS_GL >= 43
    /*
     * Two attributes consume the same slot with different relative offsets.
     */
    glBindVertexBuffer(4, buffers[0], 32, 24);
    glVertexBindingDivisor(4, 5);
    glVertexAttribIFormat(2, 2, GL_INT, 4);
    glVertexAttribBinding(2, 4);
    glVertexAttribFormat(3, 2, GL_FLOAT, GL_FALSE, 12);
    glVertexAttribBinding(3, 4);
    glSampleMaski(0, 0x55);
    /*
     * Indexed and generic storage bindings must survive independently.
     */
    glBindBufferRange(GL_SHADER_STORAGE_BUFFER, 0, buffers[0], 0, 128);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffers[1]);
    glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER, buffers[0]);
    GLuint image = 0;
    glGenTextures(1, &image);
    glBindTexture(GL_TEXTURE_2D, image);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 8, 8);
    glBindImageTexture(0, image, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA8);
    GLuint pipeline = 0;
    glGenProgramPipelines(1, &pipeline);
    glBindProgramPipeline(pipeline);
#endif
#if XOS_GLES >= 32
    glPatchParameteri(GL_PATCH_VERTICES, 5);
    glColorMaski(1, GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
    glBlendEquationi(1, GL_MAX);
#endif
    if (!snapshot.Save() || glGetError() != GL_NO_ERROR) {
        return false;
    }
#if XOS_GL && XOS_GL < 20
    glDrawBuffer(GL_NONE);
#endif
#if XOS_GL && XOS_GL < 30
    glReadBuffer(GL_FRONT_LEFT);
#endif
#if XOS_GL >= 40
    glPatchParameterfv(GL_PATCH_DEFAULT_INNER_LEVEL, outer);
#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 20, nullptr);
    glDisableVertexAttribArray(1);
#endif
#if XOS_GL >= 33 || XOS_GLES >= 30
    glVertexAttribDivisor(1, 0);
#endif
#if XOS_GLES >= 31 || XOS_GL >= 43
    glBindVertexBuffer(4, buffers[1], 0, 8);
    glVertexBindingDivisor(4, 0);
    glVertexAttribBinding(2, 1);
    glVertexAttribFormat(2, 4, GL_FLOAT, GL_FALSE, 0);
    glSampleMaski(0, 0xaa);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, 0);
    glBindBuffer(GL_DISPATCH_INDIRECT_BUFFER, 0);
    glBindImageTexture(0, 0, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32UI);
    glBindProgramPipeline(0);
#endif
#if XOS_GLES >= 32
    glPatchParameteri(GL_PATCH_VERTICES, 3);
    glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlendEquationi(1, GL_FUNC_ADD);
#endif
    if (!snapshot.Restore() || glGetError() != GL_NO_ERROR) {
        return false;
    }
    [[maybe_unused]] GLint value = 0;
#if XOS_GL && XOS_GL < 20
    glGetIntegerv(GL_DRAW_BUFFER, &value);
    if (value != GL_FRONT) {
        return false;
    }
#endif
#if XOS_GL && XOS_GL < 30
    glGetIntegerv(GL_READ_BUFFER, &value);
    if (value != GL_FRONT) {
        return false;
    }
#endif
#if XOS_GL >= 40
    GLfloat levels[2]{};
    glGetFloatv(GL_PATCH_DEFAULT_INNER_LEVEL, levels);
    if (levels[0] != 2 || levels[1] != 3) {
        return false;
    }
#endif
#if XOS_GLES >= 31 || XOS_GL >= 43
    GLint64 offset = 0;
    glGetInteger64i_v(GL_VERTEX_BINDING_OFFSET, 4, &offset);
    glGetVertexAttribiv(2, GL_VERTEX_ATTRIB_BINDING, &value);
    if (offset != 32 || value != 4) {
        return false;
    }
    glGetIntegeri_v(GL_VERTEX_BINDING_DIVISOR, 4, &value);
    if (value != 5) {
        return false;
    }
    glGetIntegeri_v(GL_SAMPLE_MASK_VALUE, 0, &value);
    if (value != 0x55) {
        return false;
    }
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, 0, &value);
    if (static_cast<GLuint>(value) != buffers[0]) {
        return false;
    }
    glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &value);
    if (static_cast<GLuint>(value) != buffers[1]) {
        return false;
    }
    glGetIntegeri_v(GL_IMAGE_BINDING_NAME, 0, &value);
    if (static_cast<GLuint>(value) != image) {
        return false;
    }
    glGetIntegerv(GL_PROGRAM_PIPELINE_BINDING, &value);
    if (static_cast<GLuint>(value) != pipeline) {
        return false;
    }
    glDeleteProgramPipelines(1, &pipeline);
    glDeleteTextures(1, &image);
#endif
#if XOS_GLES >= 32
    glGetIntegerv(GL_PATCH_VERTICES, &value);
    if (value != 5) {
        return false;
    }
    glGetIntegeri_v(GL_BLEND_EQUATION_RGB, 1, &value);
    if (value != GL_MAX) {
        return false;
    }
#endif
#if XOS_GL >= 20 || XOS_GLES >= 20
    glGetVertexAttribiv(1, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &value);
    if (static_cast<GLuint>(value) != buffers[0]) {
        return false;
    }
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &value);
    if (static_cast<GLuint>(value) != buffers[1]) {
        return false;
    }
    glDeleteBuffers(2, buffers);
#endif
#if XOS_GL >= 30 || XOS_GLES >= 30
    glDeleteVertexArrays(1, &vao);
#endif
    return glGetError() == GL_NO_ERROR;
}

/**
 * @brief Checks rasterization state with independent queries after replay.
 * @return True if both the driver and the snapshot report the original values.
 */
static bool CheckRasterization() {
    XOS::GL::Context snapshot(Resolve);
#if XOS_GL || XOS_GLES == 11
    glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
#else
    glHint(GL_GENERATE_MIPMAP_HINT, GL_NICEST);
#endif
#if XOS_GL
    glHint(GL_POLYGON_SMOOTH_HINT, GL_FASTEST);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    glFogf(GL_FOG_DENSITY, 0.25f);
    glEnable(GL_LIGHT0);
    const GLfloat ambient[] = {1, 0, 0, 1};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
#endif
#if XOS_GLES == 11
    glPointSize(3);
    glEnable(GL_LINE_SMOOTH);
#endif
#if XOS_GL >= 32
    glProvokingVertex(GL_FIRST_VERTEX_CONVENTION);
    glPointParameteri(GL_POINT_SPRITE_COORD_ORIGIN, GL_LOWER_LEFT);
#endif
#if XOS_GL >= 42
    glPixelStorei(GL_UNPACK_COMPRESSED_BLOCK_WIDTH, 4);
#endif
#if XOS_GL >= 46
    glPolygonOffsetClamp(2, 3, 4);
#endif
#if XOS_GLES == 32
    glPrimitiveBoundingBox(-2, -2, -2, 1, 2, 2, 2, 1);
#endif
#if XOS_GLES == 20
    glVertexAttrib4f(2, 1, 2, 3, 4);
#endif
    if (!snapshot.Save() || glGetError() != GL_NO_ERROR) {
        return false;
    }
#if XOS_GL || XOS_GLES == 11
    glHint(GL_LINE_SMOOTH_HINT, GL_FASTEST);
#else
    glHint(GL_GENERATE_MIPMAP_HINT, GL_FASTEST);
#endif
#if XOS_GL
    glHint(GL_POLYGON_SMOOTH_HINT, GL_NICEST);
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    glFogf(GL_FOG_DENSITY, 0.75f);
    glDisable(GL_LIGHT0);
    const GLfloat other[] = {0, 1, 0, 1};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, other);
#endif
#if XOS_GLES == 11
    glPointSize(1);
    glDisable(GL_LINE_SMOOTH);
#endif
#if XOS_GL >= 32
    glProvokingVertex(GL_LAST_VERTEX_CONVENTION);
    glPointParameteri(GL_POINT_SPRITE_COORD_ORIGIN, GL_UPPER_LEFT);
#endif
#if XOS_GL >= 42
    glPixelStorei(GL_UNPACK_COMPRESSED_BLOCK_WIDTH, 0);
#endif
#if XOS_GL >= 46
    glPolygonOffsetClamp(0, 0, 0);
#endif
#if XOS_GLES == 32
    glPrimitiveBoundingBox(-1, -1, -1, 1, 1, 1, 1, 1);
#endif
#if XOS_GLES == 20
    glVertexAttrib4f(2, 5, 6, 7, 8);
#endif
    bool                     passed = snapshot.Restore();
    GLint                    mode   = 0;
    [[maybe_unused]] GLfloat values[8]{};
#if XOS_GL || XOS_GLES == 11
    glGetIntegerv(GL_LINE_SMOOTH_HINT, &mode);
#else
    glGetIntegerv(GL_GENERATE_MIPMAP_HINT, &mode);
#endif
    passed &= mode == GL_NICEST;
#if XOS_GL
    glGetIntegerv(GL_POLYGON_SMOOTH_HINT, &mode);
    passed &= mode == GL_FASTEST;
#endif
#if (XOS_GL && XOS_GL <= 30) || XOS_GLES == 11
    glGetFloatv(GL_LIGHT_MODEL_AMBIENT, values);
    passed &= values[0] == 1 && values[1] == 0;
    glGetFloatv(GL_FOG_DENSITY, values);
    passed &= values[0] == 0.25f && glIsEnabled(GL_LIGHT0);
#endif
#if XOS_GLES == 11
    glGetFloatv(GL_POINT_SIZE, values);
    passed &= values[0] == 3 && glIsEnabled(GL_LINE_SMOOTH);
#endif
#if XOS_GL >= 32
    glGetIntegerv(GL_PROVOKING_VERTEX, &mode);
    passed &= mode == GL_FIRST_VERTEX_CONVENTION;
    glGetIntegerv(GL_POINT_SPRITE_COORD_ORIGIN, &mode);
    passed &= mode == GL_LOWER_LEFT;
#endif
#if XOS_GL >= 42
    glGetIntegerv(GL_UNPACK_COMPRESSED_BLOCK_WIDTH, &mode);
    passed &= mode == 4;
#endif
#if XOS_GL >= 46
    glGetFloatv(GL_POLYGON_OFFSET_CLAMP, values);
    passed &= values[0] == 4;
#endif
#if XOS_GLES == 32
    glGetFloatv(GL_PRIMITIVE_BOUNDING_BOX, values);
    passed &= values[0] == -2 && values[6] == 2;
#endif
#if XOS_GLES == 20
    glGetVertexAttribfv(2, GL_CURRENT_VERTEX_ATTRIB, values);
    passed &= values[0] == 1 && values[3] == 4;
#endif
    return passed && glGetError() == GL_NO_ERROR;
}

#if XOS_GL >= 30 || XOS_GLES >= 30
/**
 * @brief Exercises signed, unsigned and floating constants independently of VAO state.
 * @return True if each typed getter sees its original four components.
 */
static bool CheckConstants() {
    using XOS::GL::AttributeType;
    XOS::GL::Context    snapshot(Resolve);
    const AttributeType types[] = {
        AttributeType::SKIP,
        AttributeType::FLOAT,
        AttributeType::INT,
        AttributeType::UNSIGNED_INT
#if XOS_GL >= 41
        ,
        AttributeType::DOUBLE
#endif
    };
    glVertexAttrib4f(1, 1, 2, 3, 4);
    glVertexAttribI4i(2, -1, -2, -3, -4);
    glVertexAttribI4ui(3, 1, 2, 3, 0xfffffff0u);
#if XOS_GL >= 41
    glVertexAttribL4d(4, 1, 2, 3, 4);
#endif
    if (!snapshot.Save(types) || glGetError() != GL_NO_ERROR) {
        return false;
    }
    glVertexAttrib4f(1, 0, 0, 0, 0);
    glVertexAttribI4i(2, 0, 0, 0, 0);
    glVertexAttribI4ui(3, 0, 0, 0, 0);
#if XOS_GL >= 41
    glVertexAttribL4d(4, 0, 0, 0, 0);
#else
    const AttributeType invalid[] = {AttributeType::SKIP, AttributeType::DOUBLE};
    if (snapshot.Save(invalid)) {
        return false;
    }
#endif
    if (!snapshot.Restore()) {
        return false;
    }
    GLfloat floats[4]{};
    GLint   integers[4]{};
    GLuint  positive[4]{};
    glGetVertexAttribfv(1, GL_CURRENT_VERTEX_ATTRIB, floats);
    glGetVertexAttribIiv(2, GL_CURRENT_VERTEX_ATTRIB, integers);
    glGetVertexAttribIuiv(3, GL_CURRENT_VERTEX_ATTRIB, positive);
#if XOS_GL >= 41
    GLdouble doubles[4]{};
    glGetVertexAttribLdv(4, GL_CURRENT_VERTEX_ATTRIB, doubles);
    if (doubles[3] != 4) {
        return false;
    }
#endif
    return floats[0] == 1 && integers[2] == -3 && positive[3] == 0xfffffff0u &&
           glGetError() == GL_NO_ERROR;
}
#endif

/**
 * @brief Runs one profile in a fresh process.
 * @return Zero on success, two if the host cannot create a context.
 */
int main() {
#if XOS_GLES
#if defined(XOS_GL_TEST_SWIFTSHADER)
    /*
     * Request ANGLE Vulkan with SwiftShader explicitly on hosts with ES 3.0 hardware.
     */
    auto platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (!platform) {
        return 2;
    }
    const EGLint options[] = {0x3203, 0x3450, 0x3209, 0x3487, EGL_NONE};
    EGLDisplay   display   = platform(0x3202, nullptr, options);
#else
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
#endif
    if (!eglInitialize(display, nullptr, nullptr)) {
        return 2;
    }
    const EGLint attributes[] = {
        EGL_SURFACE_TYPE,
        EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE,
        XOS_GLES >= 30   ? EGL_OPENGL_ES3_BIT
        : XOS_GLES == 11 ? EGL_OPENGL_ES_BIT
                         : EGL_OPENGL_ES2_BIT,
        EGL_NONE};
    EGLConfig config{};
    EGLint    count = 0;
    if (!eglChooseConfig(display, attributes, &config, 1, &count) || !count) {
        return 2;
    }
    const EGLint size[]    = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    EGLSurface   surface   = eglCreatePbufferSurface(display, config, size);
    const EGLint version[] = {
        EGL_CONTEXT_CLIENT_VERSION,
        XOS_GLES / 10,
#if XOS_GLES >= 31
        EGL_CONTEXT_MINOR_VERSION,
        XOS_GLES % 10,
#endif
        EGL_NONE};
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    if (!context || !surface || !eglMakeCurrent(display, surface, surface, context)) {
        return 2;
    }
#else
    CGLPixelFormatAttribute attributes[] = {
        kCGLPFAOpenGLProfile,
        static_cast<CGLPixelFormatAttribute>(
            XOS_GL >= 41   ? 0x4100
            : XOS_GL >= 31 ? kCGLOGLPVersion_3_2_Core
                           : kCGLOGLPVersion_Legacy),
        static_cast<CGLPixelFormatAttribute>(0)};
    CGLPixelFormatObj format{};
    GLint             count = 0;
    CGLContextObj     context{};
    if (CGLChoosePixelFormat(attributes, &format, &count) || !format ||
        CGLCreateContext(format, nullptr, &context) || CGLSetCurrentContext(context)) {
        return 2;
    }
    CGLReleasePixelFormat(format);
#endif
    std::printf("%s\n", glGetString(GL_VERSION));
    const bool passed = CheckSnapshot() && CheckSources() && CheckRasterization()
#if XOS_GL >= 30 || XOS_GLES >= 30
                        && CheckConstants()
#endif
        ;
#if XOS_GLES
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
#else
    CGLSetCurrentContext(nullptr);
    CGLReleaseContext(context);
#endif
    return passed ? 0 : 1;
}
