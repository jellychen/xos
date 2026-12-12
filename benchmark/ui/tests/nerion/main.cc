/**
 * @file main.cc
 * @brief Runs the embedded viewport fixture on the selected native submission backend.
 */
#include "viewport.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../components/ui/renderer/nerion-host.h"
#include "../../../../components/ui/view/controller/ext/nerion-view.h"
#include "../../../../components/nerion/isolated.h"

#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#if defined(NXR_HAS_D3D12) && defined(SK_DIRECT3D)
#include "../../../../components/nerion/adapter/backend/d3d12/skia-interop.h"
#include "../../../../components/nerion/adapter/backend/d3d12/stream.h"
#endif
#if defined(NXR_HAS_GLES)
#include "../../../../components/nerion/adapter/backend/gles/skia-context.h"

#include <EGL/eglext.h>
#endif
#if defined(NXR_HAS_VULKAN)
#include "../../../../components/nerion/adapter/backend/vulkan/skia-context.h"
#endif

#include <iostream>
#include <stdexcept>
#include <string_view>

/**
 * @brief Exercise native window ticks and mixed UI and scene frame submission.
 * @param layered True when the window uses per-pixel transparency.
 * @param requireD3d12 Require the hosted View to use D3D12 when presenting.
 * @param model Optional animated model in place of the primitive scene.
 */
void VerifyAnimation(bool layered, bool requireD3d12, const std::filesystem::path& model);

#if defined(NERION_TEST_APPKIT_METAL)
/**
 * @brief Verify the actual AppKit drawable and its registered shared producer.
 */
void VerifyAppKitViewport(const std::filesystem::path& model);
#endif

namespace {

/**
 * @brief Draw using the host's native queue and verify that a compositor can sample its output.
 */
void VerifyDevice(
    GrDirectContext&             gpu,
    XOS::Nerion::IsolatedOptions options,
    const std::filesystem::path& model) {
    auto surface =
        SkSurfaces::RenderTarget(&gpu, skgpu::Budgeted::kNo, SkImageInfo::MakeN32Premul(96, 64));
    if (!surface) {
        throw std::runtime_error("Could not create UI host surface");
    }
    int                 setups = 0;
    XOS::UI::NerionView retained;
    retained.ConfigureRenderer([&](XOS::Nerion::Isolated&) { ++setups; });
    retained.SetSize({32, 32});
    retained.Layout({32, 32});

    /*
     * A surface may be ready before its producer is registered. Repainting on the
     * same device after registration must recover without changing the scene or size.
     */
    retained.Paint(*surface->getCanvas());
    if (retained.GetRenderer() || setups != 0 || retained.GetLastError().empty()) {
        throw std::runtime_error("A viewport without a host did not report the missing producer");
    }
    {
        XOS::UI::Detail::NerionHost host(gpu, options);
        retained.Paint(*surface->getCanvas());
        if (!retained.GetRenderer() || setups != 1 || !retained.GetLastError().empty()) {
            throw std::runtime_error("A late host registration did not recover the viewport");
        }
        VerifyViewport(*surface);
        VerifySambaViewport(*surface, model);
        retained.Paint(*surface->getCanvas());
        if (!retained.GetRenderer() || setups != 1) {
            throw std::runtime_error("Could not configure the retained viewport on its first host");
        }
    }

    /*
     * A host can be replaced on the same Ganesh context while the widget and its last
     * texture survive. The next ordinary paint must bind a new renderer and replay setup.
     */
    if (retained.GetRenderer()) {
        throw std::runtime_error("Widget still exposes the renderer of its retired host");
    }
    {
        XOS::UI::Detail::NerionHost replacement(gpu, std::move(options));
        retained.Paint(*surface->getCanvas());
        if (!retained.GetRenderer() || setups != 2) {
            throw std::runtime_error("Restored host did not replay the viewport configuration");
        }
    }
    gpu.flushAndSubmit(GrSyncCpu::kYes);
}
#if defined(NXR_HAS_D3D12) && defined(SK_DIRECT3D)
/**
 * @brief Exercise a Ganesh consumer using the same direct queue as the hosted renderer.
 * @param model Optional model fixture to render after the basic viewport tests.
 */
void VerifyD3D12(const std::filesystem::path& model) {
    using namespace XOS::Nerion;
    Detail::D3D::Stream native({}, false);
    GrD3DBackendContext backend;
    Detail::D3D::Check(
        native.factory_->EnumAdapterByLuid(
            native.device_->GetAdapterLuid(),
            __uuidof(IDXGIAdapter1),
            reinterpret_cast<void**>(&backend.fAdapter)),
        "query Skia test adapter");
    Detail::D3D::Check(
        native.queue_->GetDevice(
            __uuidof(ID3D12Device), reinterpret_cast<void**>(&backend.fDevice)),
        "query Skia test device");
    Detail::D3D::Check(
        native.queue_->QueryInterface(
            __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&backend.fQueue)),
        "retain Skia test queue");
    /*
     * Exercise the same SDK entry point used by the production window and Skia views.
     */
    auto gpu = Detail::D3D::MakeSkiaContext(backend);
    if (!gpu) {
        throw std::runtime_error("Ganesh could not open the Direct3D test queue");
    }
    VerifyDevice(*gpu, {.host_ = HostGraphics::D3D12(native.queue_.Get())}, model);
}
#endif

#if defined(NXR_HAS_GLES)
/**
 * @brief Supply a real application's single current EGL context before embedding Nerion.
 */
void VerifyGles(const char* library, const std::filesystem::path& model) {
    using namespace XOS::Nerion;
    using XOS::Common::ScopeExit;
    Detail::GlesApi api{GlesBinding::AUTOMATIC, library};
#if defined(__APPLE__)
    /*
     * Use this SDK's desktop GL implementation on macOS. Its emulator Vulkan shim
     * expects to own the Vulkan loader and cannot bootstrap inside a native Vulkan process.
     */
    const auto platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        api.egl_get_proc_address_("eglGetPlatformDisplayEXT"));
    const EGLint attributes[]{0x3203, 0x320D, EGL_NONE};
    const auto   display = platform ? platform(0x3202, nullptr, attributes) : EGL_NO_DISPLAY;
#else
    const auto display = api.egl_get_display_(EGL_DEFAULT_DISPLAY);
#endif
    if (!display || !api.egl_initialize_(display, nullptr, nullptr)) {
        throw std::runtime_error("Host EGL initialization failed");
    }
    const ScopeExit terminate([&]() noexcept { api.egl_terminate_(display); });
    const EGLint    cfg[]{
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_NONE};
    EGLConfig config{};
    EGLint    count{};
    if (!api.egl_bind_api_(EGL_OPENGL_ES_API) ||
        !api.egl_choose_config_(display, cfg, &config, 1, &count) || !count) {
        throw std::runtime_error("Host EGL lacks an ES3 pbuffer");
    }
    const EGLint version[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const auto   egl = api.egl_create_context_(display, config, EGL_NO_CONTEXT, version);
    if (!egl) {
        throw std::runtime_error("Creating host ES3 context failed");
    }
    const ScopeExit closeContext([&]() noexcept { api.egl_destroy_context_(display, egl); });
    const EGLint    size[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    const auto      buffer = api.egl_create_pbuffer_surface_(display, config, size);
    if (!buffer) {
        throw std::runtime_error("Creating host EGL surface failed");
    }
    const ScopeExit closeSurface([&]() noexcept { api.egl_destroy_surface_(display, buffer); });
    if (!api.egl_make_current_(display, buffer, buffer, egl)) {
        throw std::runtime_error("Binding host EGL context failed");
    }
    const ScopeExit release([&]() noexcept {
        api.egl_make_current_(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    });
    api.LoadGles();
    auto gpu = Detail::CreateGlesSkiaContext(Detail::AssembleGlesSkiaInterface(api));
    VerifyDevice(
        *gpu, {.angle_library_directory_ = library, .host_ = HostGraphics::CurrentGles()}, model);
    if (api.egl_get_current_context_() != egl || api.egl_get_current_surface_(EGL_DRAW) != buffer) {
        throw std::runtime_error("UI rendering changed the physical EGL binding");
    }
}

#endif

}

/**
 * @brief Select one backend per process so a failure cannot mask another backend's results.
 */
int main(int argc, char** argv) {
    using namespace XOS::Nerion;
    const std::string_view mode = argc > 1 ? argv[1] : "raster";
    try {
        std::filesystem::path model;
        for (int index = 2; index < argc; ++index) {
            const std::string_view arg(argv[index]);
            if (arg.starts_with("--samba=")) {
                model = arg.substr(8);
            }
        }
        if (mode == "window" || mode == "layered" || mode == "d3d12-window" ||
            mode == "d3d12-layered") {
            VerifyAnimation(mode.ends_with("layered"), mode.starts_with("d3d12-"), model);
        } else if (mode == "raster") {
            auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(96, 64));
            VerifyViewport(*surface);
#if defined(NERION_TEST_APPKIT_METAL)
        } else if (mode == "metal") {
            VerifyAppKitViewport(model);
#endif
#if defined(NXR_HAS_VULKAN)
        } else if (mode == "vulkan") {
            Detail::VulkanContext native;
            native.OpenDevice();
            auto gpu = Detail::CreateVulkanSkiaContext(native);
            VerifyDevice(
                *gpu,
                {.host_ = HostGraphics::Vulkan(
                     native.instance_,
                     native.physical_,
                     native.device_,
                     native.graphics_queue_,
                     native.graphics_family_,
                     native.SupportsConstantAlphaColorBlend())},
                model);
#endif
#if defined(NXR_HAS_D3D12) && defined(SK_DIRECT3D)
        } else if (mode == "d3d12") {
            VerifyD3D12(model);
#endif
#if defined(NXR_HAS_GLES)
        } else if (mode == "gles") {
            VerifyGles(
                argc > 2 && !std::string_view(argv[2]).starts_with("--") ? argv[2] : "", model);
#endif
        } else {
            throw std::runtime_error("Backend unavailable in this test build");
        }
        std::cout << "NerionView " << mode << " passed\n";
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << mode << ": " << failure.what() << '\n';
        return 1;
    }
}
