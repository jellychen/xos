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
 * @brief Number of driver link calls observed on the current test thread.
 */
thread_local int programLinks = 0;

/**
 * @brief Count actual GLES links, including those caused by child framebuffers.
 * @param program Name created on the test context.
 */
void GL_APIENTRY CountLink(GLuint program) {
    ++programLinks;
    reinterpret_cast<PFNGLLINKPROGRAMPROC>(eglGetProcAddress("glLinkProgram"))(program);
}

/**
 * @brief Intercept only program linking while preserving the driver's other entry points.
 * @param data Optional entry counter.
 * @param name Null-terminated GLES function name.
 * @return Link observer or the native driver function.
 */
HostContext::Proc CountedLookup(void* data, const char* name) {
    return std::strcmp(name, "glLinkProgram") == 0 ? reinterpret_cast<HostContext::Proc>(CountLink)
                                                   : Lookup(data, name);
}

/**
 * @brief Verify driver links, cache lifetime across canvases and dispatch isolation.
 * @throws std::runtime_error If a child recompiles or another provider can reuse a program.
 */
void CheckProgramReuse() {
    PipelineCache cache;
    auto          host   = HostContext::ForGles(CountedLookup);
    host.pipeline_cache_ = &cache;
    programLinks         = 0;
    for (int i = 0; i < 3; ++i) {
        Canvas canvas(51 + i, 43, host);
        canvas.Clear();
        Paint paint;
        paint.SetOpacity(157);
        canvas.SaveLayer(paint);
        canvas.DrawRect(2, 2, 19, 19, paint);
        canvas.Flush();
        if (!canvas.Restore() || !canvas.Readback()->Row(5)[5]) {
            throw std::runtime_error("GLES cached layer produced no output");
        }
    }
    if (cache.Hits() != 2 || programLinks != 2) {
        throw std::runtime_error("GLES recompiled a retained program");
    }
    /*
     * A provider without texture support has a different program set.
     * Reject it until the owner explicitly releases the old association.
     */
    host.get_proc_ = LegacyLookup;
    bool rejected  = false;
    try {
        Canvas invalid(7, 7, host);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected || cache.Hits() != 2) {
        throw std::runtime_error("GLES cache accepted an incompatible provider");
    }
    cache.Reset();
    Canvas legacy(7, 7, host);
    legacy.Clear(0xff123456);
    if (legacy.Readback()->Row(2)[3] != 0xff123456) {
        throw std::runtime_error("GLES cache rebind failed");
    }
    std::printf("gles_program_links=%d cached_targets=3 provider_rejected=1\n", programLinks);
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
    bool rejected = false;
    try {
        canvas.DrawImage(*pixels);
    } catch (const UnsupportedOperation&) {
        rejected = true;
    }
    canvas.Flush();
    const auto restored = canvas.Readback();
    bind(GL_PIXEL_UNPACK_BUFFER, 0);
    reinterpret_cast<PFNGLDELETEBUFFERSPROC>(Lookup(nullptr, "glDeleteBuffers"))(1, &buffer);
    if (canvas.GetBackend() != Backend::GLES || rejected != (host.get_proc_ == LegacyLookup)) {
        throw std::runtime_error("GLES upload changed the requested backend or capability");
    }
    if (rejected) {
        /*
         * A missing upload entry must leave the queued clear intact. The
         * same context must still accept geometry after the rejected draw.
         */
        if (restored->Row(3)[2] || restored->Row(20)[38]) {
            throw std::runtime_error("Missing GLES upload modified the target");
        }
        canvas.DrawRect(1, 1, 4, 4, paint);
        if (canvas.Readback()->Row(2)[2] != 0xff11aa99) {
            throw std::runtime_error("GLES geometry lost after failed upload");
        }
        std::puts("gles_missing_upload=rejected backend=gles");
        return;
    }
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
        CheckProgramReuse();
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
