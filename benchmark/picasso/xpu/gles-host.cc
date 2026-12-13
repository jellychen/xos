/**
 * @file gles-host.cc
 * @brief External GLES provider and deliberate state corruption regression.
 */

#include "pixel-tests.h"
#include "../../../components/picasso/xpu/picasso-xpu.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

#include <EGL/egl.h>
#include <GLES3/gl3.h>

namespace {

using namespace XOS::Picasso::Xpu;

/**
 * @brief Supply every function from the test driver's current context.
 * @param data Optional entry counter.
 * @param name Null-terminated function name.
 * @return Native GL address or null.
 */
HostContext::Proc Lookup(void* data, const char* name) {
    if (data) {
        ++*static_cast<int*>(data);
    }
    return reinterpret_cast<HostContext::Proc>(eglGetProcAddress(name));
}

/**
 * @brief Emulate an older provider without the optional texture update group.
 * @param data Optional counter forwarded to the standard resolver.
 * @param name Requested GLES procedure.
 * @return Null for the omitted function, otherwise the current driver entry.
 */
HostContext::Proc LegacyLookup(void* data, const char* name) {
    return std::strcmp(name, "glTexSubImage2D") == 0 ? nullptr : Lookup(data, name);
}

/**
 * @brief Change bindings and raster state while a canvas is idle.
 * @param host Host-provided interface.
 * @throws std::runtime_error If renderer state is not recovered.
 */
void CheckState(const HostContext& host) {
    /*
     * The first flush establishes the private VAO, pipeline and target.
     */
    Canvas canvas(39, 21, host);
    canvas.Clear(0xff123456);
    canvas.Flush();

    /*
     * Simulate a second renderer leaving incompatible state on the same context.
     */
    reinterpret_cast<PFNGLUSEPROGRAMPROC>(Lookup(nullptr, "glUseProgram"))(0);
    reinterpret_cast<PFNGLENABLEPROC>(Lookup(nullptr, "glEnable"))(GL_RASTERIZER_DISCARD);
    reinterpret_cast<PFNGLCOLORMASKPROC>(Lookup(nullptr, "glColorMask"))(0, 0, 0, 0);
    reinterpret_cast<PFNGLBINDFRAMEBUFFERPROC>(Lookup(nullptr, "glBindFramebuffer"))(
        GL_FRAMEBUFFER, 0);
    reinterpret_cast<PFNGLPIXELSTOREIPROC>(Lookup(nullptr, "glPixelStorei"))(
        GL_PACK_ROW_LENGTH, 200);
    canvas.resetStatus();

    /*
     * Restoring state must not erase previous pixels.
     */
    Paint paint;
    paint.SetColor(0xff11aa99);
    canvas.DrawRect(2, 3, 7, 6, paint);
    const auto pixels = canvas.Readback();
    if (pixels->Row(3)[2] != 0xff11aa99 || pixels->Row(20)[38] != 0xff123456) {
        throw std::runtime_error("External GL state leaked into drawing");
    }

    /*
     * Poison upload addressing independently of the framebuffer state. A bound
     * PBO with no storage must never receive a client memory pointer as an offset.
     */
    GLuint buffer = 0;
    reinterpret_cast<PFNGLGENBUFFERSPROC>(Lookup(nullptr, "glGenBuffers"))(1, &buffer);
    const auto bind  = reinterpret_cast<PFNGLBINDBUFFERPROC>(Lookup(nullptr, "glBindBuffer"));
    const auto store = reinterpret_cast<PFNGLPIXELSTOREIPROC>(Lookup(nullptr, "glPixelStorei"));
    bind(GL_PIXEL_UNPACK_BUFFER, buffer);
    store(GL_UNPACK_ROW_LENGTH, 200);
    store(GL_UNPACK_SKIP_ROWS, 8);
    store(GL_UNPACK_SKIP_PIXELS, 4);
    canvas.resetStatus();
    canvas.Clear();
    canvas.DrawImage(*pixels);
    canvas.Flush();
    const auto restored = canvas.Readback();
    bind(GL_PIXEL_UNPACK_BUFFER, 0);
    reinterpret_cast<PFNGLDELETEBUFFERSPROC>(Lookup(nullptr, "glDeleteBuffers"))(1, &buffer);
    if (restored->Row(3)[2] != 0xff11aa99 || restored->Row(20)[38] != 0xff123456) {
        throw std::runtime_error("External GL unpack state leaked into texture transfer");
    }
}

}

/**
 * @brief Create an EGL host independently of the renderer.
 * @return Zero if the host can continue using its context after teardown.
 */
int main() {
    /*
     * A tiny pbuffer makes the test independent of a native window.
     */
    const auto   display      = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    const EGLint attributes[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE};
    const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint extent[]  = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    EGLConfig    config{};
    EGLint       count = 0;
    if (!eglInitialize(display, nullptr, nullptr) ||
        !eglChooseConfig(display, attributes, &config, 1, &count) || !count) {
        std::fprintf(stderr, "EGL initialization failed: %x\n", eglGetError());
        return 1;
    }
    const auto surface = eglCreatePbufferSurface(display, config, extent);
    const auto context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    if (!context || !eglMakeCurrent(display, surface, surface, context)) {
        std::fprintf(stderr, "EGL context failed: %x\n", eglGetError());
        return 1;
    }

    /*
     * Keep the borrowed context current until all renderer names are released.
     */
    int status = 0;
    try {
        const auto query = reinterpret_cast<PFNGLGETSTRINGPROC>(Lookup(nullptr, "glGetString"));
        if (query) {
            const auto* renderer = query(GL_RENDERER);
            if (renderer) {
                std::printf("GLES host: %s\n", reinterpret_cast<const char*>(renderer));
            }
        }
        XOS::Picasso::Benchmark::CheckDevice(HostContext::ForGles(Lookup));
        CheckState(HostContext::ForGles(LegacyLookup));
        int calls = 0;
        CheckState(HostContext::ForGles(Lookup, &calls));
        if (!calls || eglGetCurrentContext() != context) {
            throw std::runtime_error("Host interface was bypassed");
        }
#if defined(XOS_XPU_TEST_LINK)
        CheckState(HostContext{Backend::GLES});
#endif
        std::printf("GLES reset passed, %d external functions\n", calls);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        status = 1;
    }
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(display, surface);
    eglDestroyContext(display, context);
    eglTerminate(display);
    return status;
}
