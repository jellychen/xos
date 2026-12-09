/**
 * @file egl-recovery.cc
 * @brief Verifies that a native Linux GPU window can continue painting after EGL fails.
 */

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <EGL/egl.h>

#include <chrono>
#include <iostream>
#include <string_view>

namespace {

/**
 * @brief One-shot fault state for the UI thread of the test executable.
 */
struct EglFailure {
    /**
     * @brief Selected failure phase, empty during unrelated tests.
     */
    std::string_view phase_;

    /**
     * @brief Whether a real EGL window buffer has already been posted.
     */
    bool swapped_ = false;

    /**
     * @brief Whether the requested native call has failed once.
     */
    bool injected_ = false;
};

/**
 * @brief The wrappers delegate all EGL calls until the test selects a fault phase.
 */
thread_local EglFailure failure;

}

/**
 * @brief Bind through the installed EGL library.
 * @param display EGL display.
 * @param draw Draw surface.
 * @param read Read surface.
 * @param context Context to make current.
 * @return Result from the EGL library.
 */
extern "C" EGLBoolean EGLAPIENTRY
__real_eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context);

/**
 * @brief Post a real EGL window buffer.
 * @param display EGL display.
 * @param surface Native window surface.
 * @return Result from the EGL library.
 */
extern "C" EGLBoolean EGLAPIENTRY __real_eglSwapBuffers(EGLDisplay display, EGLSurface surface);

/**
 * @brief Fail one context acquisition after a successful window swap.
 * @param display EGL display.
 * @param draw Draw surface.
 * @param read Read surface.
 * @param context Context to make current, or the empty binding.
 * @return The injected failure or the result from EGL.
 * @details GNU ld can bind EGL references from the linked WPE shared library to this wrapper.
 */
extern "C" [[gnu::visibility("default")]] EGLBoolean EGLAPIENTRY
__wrap_eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context) {
    if (failure.phase_ == "bind-mapped" && failure.swapped_ && !failure.injected_ &&
        context != EGL_NO_CONTEXT) {
        failure.injected_ = true;
        return EGL_FALSE;
    }
    return __real_eglMakeCurrent(display, draw, read, context);
}

/**
 * @brief Fail one buffer swap at the requested mapping phase.
 * @param display EGL display.
 * @param surface Native window surface.
 * @return The injected failure or the result from EGL.
 */
extern "C" [[gnu::visibility("default")]] EGLBoolean EGLAPIENTRY
__wrap_eglSwapBuffers(EGLDisplay display, EGLSurface surface) {
    if (!failure.injected_ && ((failure.phase_ == "swap-initial" && !failure.swapped_) ||
                               (failure.phase_ == "swap-mapped" && failure.swapped_))) {
        failure.injected_ = true;
        return EGL_FALSE;
    }
    const auto result = __real_eglSwapBuffers(display, surface);
    failure.swapped_ |= result == EGL_TRUE;
    return result;
}

namespace XOS::UI {

/**
 * @brief Exercise EGL failure and require a later display-paced raster submission on the window.
 * @param backend X11 or Wayland native backend under test.
 * @param phase Fault to inject at the EGL boundary.
 * @return True if a real failure led to CPU painting and normal display callbacks resumed.
 */
bool CheckEglRecovery(BackendKind backend, std::string_view phase) {
    using namespace std::chrono_literals;
    failure  = {.phase_ = phase};
    auto app = Application::Create(backend);
    auto window =
        app ? app->OpenWindow({.title_ = "NXR EGL recovery", .width_ = 320, .height_ = 160})
            : nullptr;
    auto probe = std::make_shared<CanvasView>();
    auto host  = ElementHost::Attach(window, probe);
    if (!host || !window->HasVSync()) {
        std::cerr << "EGL recovery needs a native drawable and a display clock\n";
        return false;
    }

    unsigned gpuFrames         = 0;
    unsigned cpuFrames         = 0;
    unsigned drawCalls         = 0;
    bool     nativeTick        = false;
    bool     recoveredFrame    = false;
    bool     returnedToGpu     = false;
    bool     pixelsStayedLocal = true;
    probe->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
        ++drawCalls;
        SkPaint paint;
        paint.setColor(nativeTick ? SK_ColorGREEN : SK_ColorBLUE);
        canvas.drawRect(bounds, paint);
    });
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        pixelsStayedLocal &= frame.gpu_readback_ == Window::Clock::duration::zero();
        if (frame.render_mode_ == RenderMode::GPU) {
            ++gpuFrames;
            returnedToGpu |= failure.injected_;
            if (!failure.injected_) {
                window->RequestFrame();
            }
        } else if (failure.injected_) {
            ++cpuFrames;
            recoveredFrame |= nativeTick && frame.display_paced_;
        }
    });
    const auto deadline = Window::Clock::now() + 4s;
    while (cpuFrames == 0 && Window::Clock::now() < deadline && app->Pump(20ms)) {
    }
    if (cpuFrames == 0 ||
        !window->RequestVSync([&](Window::Clock::time_point) { nativeTick = true; })) {
        std::cerr << "No first CPU frame or native tick request after " << phase << '\n';
    } else {
        const auto tickDeadline = Window::Clock::now() + 2s;
        while (!recoveredFrame && !returnedToGpu && Window::Clock::now() < tickDeadline &&
               app->Pump(20ms)) {
        }
    }
    window->SetFrameSubmissionCallback({});
    probe->SetDrawHandler({});
    window->Close();
    const bool passed = failure.injected_ && pixelsStayedLocal && cpuFrames >= 2 &&
                        recoveredFrame && !returnedToGpu && drawCalls >= 2 &&
                        (phase == "swap-initial" ? gpuFrames == 0 : gpuFrames >= 1);
    if (!passed) {
        std::cerr << "EGL " << phase << ": injected=" << failure.injected_ << " GPU=" << gpuFrames
                  << " CPU=" << cpuFrames << " draws=" << drawCalls << " native tick=" << nativeTick
                  << " paced CPU=" << recoveredFrame << '\n';
    }
    return passed;
}

}
