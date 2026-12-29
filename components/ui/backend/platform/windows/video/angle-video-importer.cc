/**
 * @file angle-video-importer.cc
 * @brief Imports NV12 and P010 planes through EGL_ANGLE_image_d3d11_texture.
 */

#include "angle-video-importer.h"

namespace XOS::UI::Detail {
namespace {
constexpr int kDisplayDevice = 0x322C;
constexpr int kD3D11Device   = 0x33A1;
constexpr int kD3D11Texture  = 0x3484;
constexpr int kTexturePlane  = 0x3492;
constexpr int kNone          = 0x3038;
}  // namespace

/**
 * @brief Reject missing extensions, alternative ANGLE backends and incompatible adapters.
 * @param context Context for the current operation.
 * @param gl OpenGL entry points for the active context.
 * @param api Api.
 * @param display Native display connection.
 * @param vulkan Vulkan.
 */
AngleVideoImporter::AngleVideoImporter(
    GrDirectContext&           context,
    sk_sp<const GrGLInterface> gl,
    const Win32AngleApi&       api,
    void*                      display,
    bool                       vulkan)
    : GlVideoImporter(context, std::move(gl)), vulkan_(vulkan) {
    if (vulkan_) {
        if (gl_->hasExtension("GL_EXT_memory_object") &&
            gl_->hasExtension("GL_EXT_memory_object_win32")) {
            create_memory_ = reinterpret_cast<decltype(create_memory_)>(
                api.GetGlProc("glCreateMemoryObjectsEXT"));
            delete_memory_ = reinterpret_cast<decltype(delete_memory_)>(
                api.GetGlProc("glDeleteMemoryObjectsEXT"));
            set_parameter_ = reinterpret_cast<decltype(set_parameter_)>(
                api.GetGlProc("glMemoryObjectParameterivEXT"));
            import_handle_ = reinterpret_cast<decltype(import_handle_)>(
                api.GetGlProc("glImportMemoryWin32HandleEXT"));
            storage_ = reinterpret_cast<decltype(storage_)>(api.GetGlProc("glTexStorageMem2DEXT"));
        }
        return;
    }
    using Query                = unsigned(WINAPI*)(void*, int, std::intptr_t*);
    const auto    queryDisplay = reinterpret_cast<Query>(api.GetGlProc("eglQueryDisplayAttribEXT"));
    const auto    queryDevice  = reinterpret_cast<Query>(api.GetGlProc("eglQueryDeviceAttribEXT"));
    std::intptr_t eglDevice{}, d3d{};
    if (!api.HasDisplayExtension(display, "EGL_ANGLE_image_d3d11_texture") || !queryDisplay ||
        !queryDevice || !queryDisplay(display, kDisplayDevice, &eglDevice) ||
        !queryDevice(reinterpret_cast<void*>(eglDevice), kD3D11Device, &d3d) || !d3d) {
        return;
    }
    device_  = reinterpret_cast<ID3D11Device*>(d3d);
    display_ = display;
    create_  = reinterpret_cast<decltype(create_)>(api.GetGlProc("eglCreateImageKHR"));
    destroy_ = reinterpret_cast<DestroyImage>(api.GetGlProc("eglDestroyImageKHR"));
    bind_    = reinterpret_cast<BindImage>(api.GetGlProc("glEGLImageTargetTexture2DOES"));
}

/**
 * @brief Require the full import and lifetime contract before requesting shared handles.
 * @return True if the operation succeeds.
 */
bool AngleVideoImporter::Available() const noexcept {
    if (!vulkan_) {
        return create_ && GlVideoImporter::Available();
    }
    return create_memory_ && delete_memory_ && set_parameter_ && import_handle_ && storage_ &&
           CanSynchronize();
}

/**
 * @brief D3D11 accepts YUV planes, Vulkan needs a shareable RGB image.
 * @return Frame format negotiated with the video decoder.
 */
AV::FrameOutput AngleVideoImporter::Output() const noexcept {
    return vulkan_ ? AV::FrameOutput::SHARED_RGBA : AV::FrameOutput::PRESENTATION;
}

/**
 * @brief Import only with GL_EXT_memory_object_win32 and restore the current GL binding.
 * @param source Source of the operation.
 * @param info Metadata for the current operation.
 * @return Imported image, or null when this path cannot handle the frame.
 */
sk_sp<SkImage> AngleVideoImporter::Import(
    const std::shared_ptr<const AV::VideoSurface>& source,
    const SkYUVAInfo&                              info) {
    if (!vulkan_) {
        return GlVideoImporter::Import(source, info);
    }
    if (!Available() || source->storage_ != AV::VideoSurface::Storage::DXGI_RGBA ||
        !source->native_handle_ || context_.abandoned()) {
        return {};
    }
    constexpr unsigned kTexture = 0x0DE1, kBinding = 0x8069, kRgba8 = 0x8058;
    constexpr unsigned kDedicated = 0x9581, kD3d11Image = 0x958B;
    const auto&        gl   = gl_->fFunctions;
    const auto         size = info.dimensions();
    unsigned           memory{}, name{};
    const int          dedicated = 1;
    create_memory_(1, &memory);
    if (!memory) {
        return {};
    }
    set_parameter_(memory, kDedicated, &dedicated);
    import_handle_(memory, 0, kD3d11Image, source->native_handle_);
    if (!gl.fGetError()) {
        int previous{};
        gl.fGetIntegerv(kBinding, &previous);
        gl.fGenTextures(1, &name);
        if (name) {
            gl.fBindTexture(kTexture, name);
            storage_(kTexture, 1, kRgba8, size.width(), size.height(), memory, 0);
            gl.fBindTexture(kTexture, previous);
        }
    }
    delete_memory_(1, &memory);
    if (gl.fGetError() || !name) {
        gl.fDeleteTextures(1, &name);
        return {};
    }
    return WrapRgba(name, size);
}

/**
 * @brief Hold the keyed mutex until Ganesh and the GPU release both textures.
 * @param source Source of the operation.
 * @param size Requested dimensions.
 * @param images Source images for rendering.
 * @return Shared owner for the imported resource, or null if import failed.
 */
std::shared_ptr<const void> AngleVideoImporter::Create(
    const std::shared_ptr<const AV::VideoSurface>& source,
    SkISize                                        size,
    void*                                          images[2]) {
    using Microsoft::WRL::ComPtr;
    if (!device_ || !create_ || source->storage_ != AV::VideoSurface::Storage::DXGI_SHARED) {
        return {};
    }
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<IDXGIKeyedMutex> mutex;
    if (FAILED(device_->OpenSharedResource(source->native_handle_, IID_PPV_ARGS(&texture))) ||
        FAILED(texture.As(&mutex))) {
        return {};
    }
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    const auto expected =
        source->format_ == AV::VideoSurface::Format::P010 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    if (desc.Width != UINT(size.width()) || desc.Height != UINT(size.height()) ||
        desc.Format != expected || desc.ArraySize != 1 || desc.MipLevels != 1 ||
        desc.SampleDesc.Count != 1) {
        return {};
    }
    const auto acquired = mutex->AcquireSync(1, 0);
    if (acquired != S_OK) {
        busy_ = acquired == WAIT_TIMEOUT;
        return {};
    }
    std::shared_ptr<const void> lease(mutex.Detach(), [source](IDXGIKeyedMutex* lock) {
        lock->ReleaseSync(1);
        lock->Release();
        static_cast<void>(source);
    });
    for (int i = 0; i < 2; ++i) {
        const int attributes[]{kTexturePlane, i, kNone};
        images[i] = create_(display_, nullptr, kD3D11Texture, texture.Get(), attributes);
        if (!images[i]) {
            return {};
        }
    }
    return lease;
}

}  // namespace XOS::UI::Detail
