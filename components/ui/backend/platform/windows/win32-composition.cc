/**
 * @file win32-composition.cc
 * @brief Manages the native visual transaction for layered WebViews.
 */

#include "win32-composition.h"

#if defined(NXR_UI_WEBVIEW2)
#include "include/core/SkBitmap.h"
#include "include/core/SkImage.h"
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Attach a visual-only desktop composition device to the window.
 * @param window Live same-process HWND.
 * @return True when the root visual was submitted.
 */
bool Win32Composition::Start(HWND window) {
    /*
     * WebView2 owns the browser surfaces, so this device allocates only visuals and effects.
     */
    return SUCCEEDED(DCompositionCreateDevice2(
               nullptr,
               __uuidof(IDCompositionDevice),
               reinterpret_cast<void**>(device_.GetAddressOf()))) &&
           SUCCEEDED(device_->CreateTargetForHwnd(window, TRUE, target_.GetAddressOf())) &&
           SUCCEEDED(device_->CreateVisual(root_.GetAddressOf())) &&
           SUCCEEDED(target_->SetRoot(root_.Get())) && Commit();
}

/**
 * @brief Restrict the composition surface to the visible window shape.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 * @param radius Corner radius in local units.
 */
void Win32Composition::ClipFrame(int width, int height, float radius) noexcept {
    if (clip_width_ == width && clip_height_ == height && clip_radius_ == radius) {
        return;
    }
    Microsoft::WRL::ComPtr<IDCompositionRectangleClip> clip;

    /*
     * Keep the browser inside the two physical pixels painted by the frame.
     */
    const auto inner = std::max(0.f, radius - 2.f);
    if (radius > 0 &&
        (FAILED(device_->CreateRectangleClip(&clip)) || FAILED(clip->SetLeft(2.f)) ||
         FAILED(clip->SetTop(2.f)) || FAILED(clip->SetRight(width - 2.f)) ||
         FAILED(clip->SetBottom(height - 2.f)) || FAILED(clip->SetTopLeftRadiusX(inner)) ||
         FAILED(clip->SetTopLeftRadiusY(inner)) || FAILED(clip->SetTopRightRadiusX(inner)) ||
         FAILED(clip->SetTopRightRadiusY(inner)) || FAILED(clip->SetBottomLeftRadiusX(inner)) ||
         FAILED(clip->SetBottomLeftRadiusY(inner)) || FAILED(clip->SetBottomRightRadiusX(inner)) ||
         FAILED(clip->SetBottomRightRadiusY(inner)))) {
        return;
    }
    if (SUCCEEDED(root_->SetClip(clip.Get())) && Commit()) {
        clip_width_  = width;
        clip_height_ = height;
        clip_radius_ = radius;
    }
}

/**
 * @brief Create an independent viewport under the shared window visual.
 * @param viewport Visible portion of the content.
 * @param visual Owned result slot for the viewport.
 * @param opacity Owned result slot for its alpha effect.
 * @return True when the window's tree owns the viewport.
 */
bool Win32Composition::Append(
    Microsoft::WRL::ComPtr<IDCompositionVisual>&      viewport,
    Microsoft::WRL::ComPtr<IDCompositionVisual>&      visual,
    Microsoft::WRL::ComPtr<IDCompositionEffectGroup>& opacity) {
    Microsoft::WRL::ComPtr<IDCompositionVisual>      child, container;
    Microsoft::WRL::ComPtr<IDCompositionEffectGroup> effect;
    if (FAILED(device_->CreateVisual(child.GetAddressOf())) ||
        FAILED(device_->CreateEffectGroup(effect.GetAddressOf())) ||
        FAILED(child->SetEffect(effect.Get())) ||
        FAILED(device_->CreateVisual(container.GetAddressOf())) ||
        FAILED(container->AddVisual(child.Get(), TRUE, nullptr)) ||
        FAILED(root_->AddVisual(container.Get(), TRUE, nullptr))) {
        return false;
    }
    viewport = std::move(container);
    visual   = std::move(child);
    opacity  = std::move(effect);
    return true;
}

/**
 * @brief Upload a passive raster overlay once, independently of browser opacity.
 * @param image Image available to the renderer.
 * @return COM reference to the overlay visual, or null on failure.
 */
Microsoft::WRL::ComPtr<IDCompositionVisual> Win32Composition::MakeOverlay(const SkImage& image) {
    using Microsoft::WRL::ComPtr;
    if (!surfaces_) {
        /*
         * DirectComposition accepts a DXGI rendering device for surface uploads.
         * The Skia window and its presentation queue remain independent.
         */
        ComPtr<IDCompositionDevice2> device;
        ComPtr<ID3D11Device>         graphics;
        ComPtr<IDXGIDevice>          dxgi;
        if (FAILED(device_.As(&device)) ||
            FAILED(D3D11CreateDevice(
                nullptr,
                D3D_DRIVER_TYPE_HARDWARE,
                nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,
                0,
                D3D11_SDK_VERSION,
                &graphics,
                nullptr,
                &upload_)) ||
            FAILED(graphics.As(&dxgi)) ||
            FAILED(device->CreateSurfaceFactory(dxgi.Get(), &surfaces_))) {
            return {};
        }
    }
    SkBitmap   converted;
    SkPixmap   pixels;
    const auto info = SkImageInfo::Make(
        image.width(), image.height(), kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    if (!image.peekPixels(&pixels) || pixels.info() != info) {
        if (!converted.tryAllocPixels(info) ||
            !image.readPixels(nullptr, converted.pixmap(), 0, 0)) {
            return {};
        }
        pixels = converted.pixmap();
    }
    ComPtr<IDCompositionSurface> surface;
    ComPtr<IDCompositionVisual>  visual;
    ComPtr<IDXGISurface>         update;
    POINT                        offset{};
    if (FAILED(surfaces_->CreateSurface(
            image.width(),
            image.height(),
            DXGI_FORMAT_B8G8R8A8_UNORM,
            DXGI_ALPHA_MODE_PREMULTIPLIED,
            &surface)) ||
        FAILED(surface->BeginDraw(nullptr, IID_PPV_ARGS(&update), &offset))) {
        return {};
    }
    ComPtr<ID3D11Texture2D> texture;
    if (SUCCEEDED(update.As(&texture))) {
        const auto      x = static_cast<UINT>(offset.x);
        const auto      y = static_cast<UINT>(offset.y);
        const D3D11_BOX box{x, y, 0, x + image.width(), y + image.height(), 1};
        upload_->UpdateSubresource(
            texture.Get(), 0, &box, pixels.addr(), static_cast<UINT>(pixels.rowBytes()), 0);
    }
    if (FAILED(surface->EndDraw()) || !texture || FAILED(device_->CreateVisual(&visual)) ||
        FAILED(visual->SetContent(surface.Get()))) {
        return {};
    }
    return visual;
}

/**
 * @brief Release the window tree's reference to a retired viewport.
 * @param visual Browser visual owned by this tree.
 */
void Win32Composition::Remove(IDCompositionVisual* visual) noexcept {
    if (SUCCEEDED(root_->RemoveVisual(visual))) {
        static_cast<void>(Commit());
    }
}

/**
 * @brief Publish pending visual properties and attachment changes.
 * @return True if the device accepted the transaction.
 */
bool Win32Composition::Commit() const noexcept {
    return SUCCEEDED(device_->Commit());
}

}
#endif
