/**
 * @file gles.cc
 * @brief Verifies GLES context sharing and host texture output using ANGLE or a system EGL driver.
 */

#include "../../../common/functional/scope-exit.h"
#include "../../../components/nerion/adapter/backend/gles/api.h"
#include "../../../components/nerion/adapter/backend/gles/angle-context.h"
#include "../../../components/nerion/adapter/backend/gles/extension-token.h"
#include "../../../components/nerion/isolated.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/mesh.h"
#include "../../../components/nerion/scene/scene.h"

#include <EGL/eglext.h>

#if defined(NXR_HAS_SKIA)
#include "include/core/SkCanvas.h"
#endif

#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {

using namespace XOS::Nerion;
using XOS::Common::ScopeExit;

/**
 * @brief Verify the physical EGL binding across a logical renderer handoff.
 * @param api EGL entry points belonging to the active provider.
 * @param context Expected render-thread context.
 * @param draw Expected native draw surface, including a surfaceless binding.
 * @param read Expected native read surface, which can differ from the draw surface.
 */
void VerifyBinding(
    const Detail::GlesApi& api, EGLContext context, EGLSurface draw, EGLSurface read) {
    if (api.egl_get_current_context_() != context ||
        api.egl_get_current_surface_(EGL_DRAW) != draw ||
        api.egl_get_current_surface_(EGL_READ) != read) {
        throw std::runtime_error("A logical handoff changed the physical EGL binding");
    }
}

/**
 * @brief Run the assertable fixture while a host-created EGL context is current.
 * @param library Directory containing ANGLE's matching EGL and GLES libraries.
 */
void VerifyHost(const char* library) {
    Detail::GlesApi api{GlesBinding::AUTOMATIC, library};
    const auto      platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        api.egl_get_proc_address_("eglGetPlatformDisplayEXT"));

    /*
     * Start with ANGLE's platform default on Windows. A desktop GL build also works in
     * environments where D3D is unavailable. Both routes still exercise the same host EGL API.
     */
    constexpr EGLenum kPlatformAngle = 0x3202;
    constexpr EGLint  kPlatformType  = 0x3203;
    constexpr EGLint  kAngleOpenGl   = 0x320D;
    constexpr EGLint  attributes[]{kPlatformType, kAngleOpenGl, EGL_NONE};
    EGLConfig         config{};
    const auto        select = [&](EGLDisplay candidate) {
        if (candidate == EGL_NO_DISPLAY || !api.egl_initialize_(candidate, nullptr, nullptr)) {
            return EGL_NO_DISPLAY;
        }
        constexpr EGLint requirements[]{
            EGL_RENDERABLE_TYPE,
            EGL_OPENGL_ES3_BIT_KHR,
            EGL_SURFACE_TYPE,
            EGL_PBUFFER_BIT,
            EGL_NONE};
        EGLint count{};
        if (api.egl_bind_api_(EGL_OPENGL_ES_API) &&
            api.egl_choose_config_(candidate, requirements, &config, 1, &count) && count == 1) {
            return candidate;
        }

        /*
         * Some default Windows providers initialize successfully but expose only ES 2 configs.
         */
        api.egl_terminate_(candidate);
        return EGL_NO_DISPLAY;
    };
    EGLDisplay display = EGL_NO_DISPLAY;
#if defined(_WIN32) || defined(__linux__)
    display = select(api.egl_get_display_(EGL_DEFAULT_DISPLAY));
#endif
#if defined(__linux__) && !defined(__ANDROID__)
    if (display == EGL_NO_DISPLAY && !*library && platform) {
        const auto* extensions = api.egl_query_string_(EGL_NO_DISPLAY, EGL_EXTENSIONS);
        if (extensions && XOS::Nerion::Detail::HasExtensionToken(extensions, "EGL_MESA_platform_surfaceless")) {
            display = select(platform(0x31DD, nullptr, nullptr));
        }
    }
#endif
    if (display == EGL_NO_DISPLAY) {
        display = platform ? select(platform(kPlatformAngle, nullptr, attributes)) : EGL_NO_DISPLAY;
        if (display == EGL_NO_DISPLAY) {
            throw std::runtime_error("Could not select host ANGLE GLES 3 configuration");
        }
    }
    const ScopeExit terminate([&]() noexcept { api.egl_terminate_(display); });

    const EGLint contextAttributes[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const auto   context =
        api.egl_create_context_(display, config, EGL_NO_CONTEXT, contextAttributes);
    if (context == EGL_NO_CONTEXT) {
        throw std::runtime_error("Could not create host GLES context");
    }
    const ScopeExit destroyContext([&]() noexcept { api.egl_destroy_context_(display, context); });
    const EGLint    surfaceAttributes[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    const auto      surface = api.egl_create_pbuffer_surface_(display, config, surfaceAttributes);
    if (surface == EGL_NO_SURFACE) {
        throw std::runtime_error("Could not create host GLES pbuffer");
    }
    const ScopeExit destroySurface([&]() noexcept { api.egl_destroy_surface_(display, surface); });
    /*
     * A different read drawable exposes an accidental rebind to (draw, draw). Some EGL
     * providers require identical surfaces, so exercise their supported binding instead.
     */
    const auto separateRead =
        api.egl_create_pbuffer_surface_(display, config, surfaceAttributes);
    const ScopeExit destroyRead([&]() noexcept {
        if (separateRead != EGL_NO_SURFACE) {
            api.egl_destroy_surface_(display, separateRead);
        }
    });
    EGLSurface read = separateRead;
    if (read == EGL_NO_SURFACE || !api.egl_make_current_(display, surface, read, context)) {
        static_cast<void>(api.egl_get_error_());
        read = surface;
        if (!api.egl_make_current_(display, surface, read, context)) {
            throw std::runtime_error("Could not make host GLES context current");
        }
    }
    const ScopeExit unbind([&]() noexcept {
        api.egl_make_current_(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    });

    api.LoadGles();
    constexpr PixelSize extent{47, 31};
    GLuint              texture{}, framebuffer{};
    api.gl_gen_textures_(1, &texture);
    api.gl_bind_texture_(GL_TEXTURE_2D, texture);
    api.gl_tex_image2_d_(
        GL_TEXTURE_2D,
        0,
        GL_RGBA8,
        extent.width_,
        extent.height_,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        nullptr);
    api.gl_gen_framebuffers_(1, &framebuffer);
    const ScopeExit releaseImages([&]() noexcept {
        api.gl_delete_framebuffers_(1, &framebuffer);
        api.gl_delete_textures_(1, &texture);
    });
    /*
     * Sample the host-owned texture after each handoff. A quarter-intensity red channel
     * distinguishes linear bytes from display encoding and detects a duplicate conversion.
     */
    const auto verifyCenter = [&](int expectedRed) {
        VerifyBinding(api, context, surface, read);
        api.gl_bind_framebuffer_(GL_FRAMEBUFFER, framebuffer);
        api.gl_framebuffer_texture2_d_(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        std::array<std::uint8_t, 4> pixel{};
        api.gl_read_pixels_(
            extent.width_ / 2, extent.height_ / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        const auto error = api.gl_get_error_();
        if (error != GL_NO_ERROR || std::abs(int(pixel[0]) - expectedRed) > 1 ||
            pixel[1] || pixel[2] || pixel[3] != 255) {
            throw std::runtime_error("Expected red " + std::to_string(expectedRed) +
                ", received RGBA " + std::to_string(pixel[0]) + ", " + std::to_string(pixel[1]) +
                ", " + std::to_string(pixel[2]) + ", " + std::to_string(pixel[3]) +
                " with GL error " + std::to_string(error));
        }
    };

    Scene             scene;
    PerspectiveCamera camera;
    camera.position_.z_              = 4;
    [[maybe_unused]] const auto cube = scene.CreateChild<Mesh>(
        Geometry::Box(),
        MeshBasicMaterial{
            {0.25f, 0, 0, 1}
    });
#if defined(NXR_HAS_SKIA)
    bool painted = false;
#endif
    {
        Isolated renderer{
            IsolatedOptions{
                            .angle_library_directory_ = library,
                            .gles_binding_            = GlesBinding::AUTOMATIC,
                            .host_                    = HostGraphics::CurrentGles()}
        };

        /*
         * Simulate state left by an unrelated renderer on the same physical context.
         */
        api.gl_enable_(GL_RASTERIZER_DISCARD);
        api.gl_color_mask_(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        api.gl_front_face_(GL_CW);
        renderer.RenderToTexture(scene, camera, HostTexture::Gles(texture, extent));
        verifyCenter(64);
        renderer.UseDisplayOutput();
        renderer.RenderToTexture(scene, camera, HostTexture::Gles(texture, extent));
#if defined(NXR_HAS_SKIA)
        /*
         * Inspect the live binding inside a hosted Skia painter as well as after submission.
         * The small corner layer leaves the center available for the 3D color assertion.
         */
        renderer.CreateView<SceneView>(scene, camera);
        auto& layer = renderer.CreateView<SkiaView>([&](SkCanvas& canvas) {
            VerifyBinding(api, context, surface, read);
            canvas.clear(SK_ColorGREEN);
            painted = true;
        });
        layer.SetBounds({0, 0, 4, 4});
        renderer.RenderToTexture(HostTexture::Gles(texture, extent));
        if (!painted) {
            throw std::runtime_error("Hosted Skia painter did not run");
        }
#endif
    }

    if (api.egl_get_current_context_() != context || !api.gl_is_texture_(texture)) {
        throw std::runtime_error("Nerion changed ownership of host GLES objects");
    }
    verifyCenter(137);
}

/**
 * @brief Contaminate GL state between Nerion draws and compare the entire composed image.
 * @param library Matching EGL and GLES provider used by the renderer and the observer.
 */
void VerifyStateHandoff(const char* library) {
    constexpr PixelSize extent{48, 32};
    Isolated            renderer{
        extent.width_,
        extent.height_,
                   {.backend_ = Backend::GLES, .angle_library_directory_ = library}
    };
    Detail::GlesApi api{GlesBinding::AUTOMATIC, library};
    api.LoadGles();
    const auto context = api.egl_get_current_context_();
    const auto draw    = api.egl_get_current_surface_(EGL_DRAW);
    const auto read    = api.egl_get_current_surface_(EGL_READ);
    if (context == EGL_NO_CONTEXT) {
        throw std::runtime_error("Renderer has no physical GLES context");
    }
    Scene             scene;
    PerspectiveCamera camera;
    camera.position_.z_              = 4;
    [[maybe_unused]] const auto cube = scene.CreateChild<Mesh>(
        Geometry::Box(),
        MeshBasicMaterial{
            {1, 0, 0, 1}
    });
    renderer.CreateView<SceneView>(scene, camera);

#if defined(NXR_HAS_SKIA)
    /*
     * Both GPU canvases must observe the same physical EGL binding as the scene. Their
     * distinct color images and clip bounds remain visible in the final composite.
     */
    const auto addLayer = [&](Rect bounds, SkColor color) {
        auto& layer = renderer.CreateView<SkiaView>([&, color](SkCanvas& canvas) {
            VerifyBinding(api, context, draw, read);
            canvas.clear(color);
        });
        layer.SetBounds(bounds);
    };
    addLayer({0, 0, 8, 8}, SK_ColorGREEN);
    addLayer({40, 24, 8, 8}, SK_ColorBLUE);
#endif
    const auto baseline = renderer.RenderToImage();
    const auto pixel    = [&](int x, int y, int channel) {
        return baseline.pixels_.at((y * extent.width_ + x) * 4 + channel);
    };
    if (pixel(24, 16, 0) != 255 || pixel(24, 16, 1) != 0) {
        throw std::runtime_error("Shared context did not render the red mesh");
    }
#if defined(NXR_HAS_SKIA)
    if (pixel(4, 4, 1) != 255 || pixel(44, 28, 2) != 255) {
        throw std::runtime_error("Skia layers did not retain independent colors");
    }
#endif

    /*
     * Mutate state that can silently discard geometry, suppress channels, clip a fullscreen
     * pass or offset a readback outside its tightly packed CPU image.
     */
    api.gl_enable_(GL_RASTERIZER_DISCARD);
    api.gl_color_mask_(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    api.gl_front_face_(GL_CW);
    api.gl_enable_(GL_SCISSOR_TEST);
    api.gl_scissor_(0, 0, 1, 1);
    api.gl_active_texture_(GL_TEXTURE5);

    /*
     * A pack buffer safely catches a missed reset without writing past CPU memory.
     */
    GLuint pack{};
    api.gl_gen_buffers_(1, &pack);
    const ScopeExit releasePack([&]() noexcept { api.gl_delete_buffers_(1, &pack); });
    api.gl_bind_buffer_(GL_PIXEL_PACK_BUFFER, pack);
    AngleContext::ResetContext(renderer);
    AngleContext::ResetContext(renderer);
    if (!api.gl_is_enabled_(GL_RASTERIZER_DISCARD)) {
        throw std::runtime_error("State invalidation eagerly changed the active GL stream");
    }

    /*
     * Compose existing targets first so a Skia repaint cannot mask a missing explicit reset.
     */
    if (renderer.ComposeToImage(extent).pixels_ != baseline.pixels_ ||
        renderer.RenderToImage().pixels_ != baseline.pixels_) {
        throw std::runtime_error(
            "Logical context reset did not preserve the frame and EGL binding");
    }
    VerifyBinding(api, context, draw, read);
#if defined(NXR_HAS_SKIA)
    /*
     * Aborting the painter still returns the physical stream to the next Nerion submission.
     */
    const SkiaView aborted;
    try {
        renderer.Draw(
            aborted, [](SkCanvas&) { throw std::domain_error("Interrupted paint"); }, extent);
        throw std::runtime_error("SkiaView swallowed the painter failure");
    } catch (const std::domain_error&) {
        if (renderer.RenderToImage().pixels_ != baseline.pixels_) {
            throw std::runtime_error("A failed Skia paint contaminated the next frame");
        }
    }
#endif
}

}

/**
 * @brief Run the host-context fixture with the specified ANGLE directory.
 * @param argc Number of command-line arguments.
 * @param argv Argument one is the ANGLE runtime directory.
 * @return Zero when the host successfully consumes the rendered texture.
 */
int main(int argc, char** argv) {
    try {
        if (argc > 2) {
            throw std::invalid_argument("Pass an optional EGL/GLES driver directory");
        }
        const char* library = argc == 2 ? argv[1] : "";
        VerifyHost(library);
        VerifyStateHandoff(library);
        std::cout << "NERION_HOST_GLES_PASSED\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
