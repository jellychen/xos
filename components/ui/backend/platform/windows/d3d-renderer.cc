/**
 * @file d3d-renderer.cc
 * @brief Draws ordinary and transparent Win32 windows directly into DXGI textures.
 */

#include "d3d-renderer.h"

#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
#include "../../../renderer/nerion-host.h"
#endif

#if defined(NXR_UI_WINDOWS_D3D)
#if defined(XOS_UI_VIDEO_D3D)
#include "video/d3d-video-importer.h"
#endif
#include "../../../../nerion/adapter/backend/d3d12/skia-interop.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkSize.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <array>
#include <utility>

#include <dcomp.h>
#include <wrl/client.h>

namespace XOS::UI::Detail {
namespace {

using Microsoft::WRL::ComPtr;

/**
 * @brief Shared Skia and DXGI format for client pixels.
 */
constexpr auto kFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

/**
 * @brief Number of drawable frames held by DXGI.
 */
constexpr UINT kBufferCount = 2;

}

/**
 * @brief Owns the native drawable, device and presentation state for the UI thread.
 */
struct D3dRenderer::State {
    /**
     * @brief Native factory used by both presentation transports.
     */
    ComPtr<IDXGIFactory2> factory_;

    /**
     * @brief Direct3D objects retained for Ganesh and DXGI.
     */
    GrD3DBackendContext backend_;

    /**
     * @brief Skia GPU context that records on the swap chain's command queue.
     */
    sk_sp<GrDirectContext> context_;
#if defined(XOS_UI_VIDEO_D3D)
    std::unique_ptr<D3dVideoImporter> video_;  ///< Shares only this context's D3D12 device.
#endif

#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
    /**
     * @brief Embedded Nerion views share this window's Direct3D graphics queue.
     */
    std::unique_ptr<NerionHost> nerion_;
#endif

    /**
     * @brief Owned child HWND for opaque presentation, or null for DirectComposition.
     */
    HWND drawable_{};

    /**
     * @brief Visual-only compositor device for the client background.
     */
    ComPtr<IDCompositionDevice> composition_;

    /**
     * @brief Lower composition target leaving the browser overlay independent.
     */
    ComPtr<IDCompositionTarget> target_;

    /**
     * @brief Visual containing the DXGI swap chain.
     */
    ComPtr<IDCompositionVisual> visual_;

    /**
     * @brief Flip-model swap chain attached to the child or the composition visual.
     */
    ComPtr<IDXGISwapChain3> swap_chain_;

    /**
     * @brief Ganesh wrappers indexed by the native flip buffer for the current extent.
     */
    std::array<sk_sp<SkSurface>, kBufferCount> buffers_;

    /**
     * @brief Current frame, retained even if its native geometry changes during painting.
     */
    sk_sp<SkSurface> frame_;

    /**
     * @brief Current swap-chain dimensions in physical pixels.
     */
    SkISize size_ = SkISize::MakeEmpty();

    /**
     * @brief Whether failed initialization or presentation has retired this renderer.
     */
    bool valid_ = false;

    /**
     * @brief Select a hardware adapter, install Ganesh and prepare the window transport.
     * @param window Host HWND for either presentation mode.
     * @param layered True when the window requires compositor alpha.
     * @return True when the graphics context and chosen transport are ready.
     */
    bool Initialize(HWND window, bool layered) {
        if (FAILED(CreateDXGIFactory1(
                __uuidof(IDXGIFactory2), reinterpret_cast<void**>(factory_.GetAddressOf())))) {
            return false;
        }
        // The default output order puts the primary hardware adapter first. Skip WARP so the
        // requested GPU mode can be distinguished from CPU fallback.
        for (UINT index = 0; !backend_.fDevice; ++index) {
            gr_cp<IDXGIAdapter1> adapter;
            if (FAILED(factory_->EnumAdapters1(index, &adapter))) {
                return false;
            }
            DXGI_ADAPTER_DESC1 info{};
            if (SUCCEEDED(adapter->GetDesc1(&info)) && !(info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                SUCCEEDED(D3D12CreateDevice(
                    adapter.get(),
                    D3D_FEATURE_LEVEL_11_0,
                    __uuidof(ID3D12Device),
                    reinterpret_cast<void**>(&backend_.fDevice)))) {
                backend_.fAdapter = std::move(adapter);
            }
        }
        D3D12_COMMAND_QUEUE_DESC queue{};
        queue.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(backend_.fDevice->CreateCommandQueue(
                &queue,
                __uuidof(ID3D12CommandQueue),
                reinterpret_cast<void**>(&backend_.fQueue)))) {
            return false;
        }
        context_ = Nerion::Detail::D3D::MakeSkiaContext(backend_);
        if (!context_) {
            return false;
        }
#if defined(XOS_UI_VIDEO_D3D)
        video_ = std::make_unique<D3dVideoImporter>(*context_, *backend_.fDevice.get());
#endif
#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
        nerion_ = std::make_unique<NerionHost>(
            *context_,
            Nerion::IsolatedOptions{.host_ = Nerion::HostGraphics::D3D12(backend_.fQueue.get())});
#endif
        /*
         * An opaque window uses a dedicated child so its flip chain stays independent
         * of GDI fallback and native controls. Alpha presentation uses the host visual.
         */
        if (!layered) {
            drawable_ = CreateGpuDrawable(window, false);
            return drawable_ != nullptr;
        }
        return SUCCEEDED(DCompositionCreateDevice2(
                   nullptr,
                   __uuidof(IDCompositionDevice),
                   reinterpret_cast<void**>(composition_.GetAddressOf()))) &&
               SUCCEEDED(
                   composition_->CreateTargetForHwnd(window, FALSE, target_.GetAddressOf())) &&
               SUCCEEDED(composition_->CreateVisual(visual_.GetAddressOf())) &&
               SUCCEEDED(target_->SetRoot(visual_.Get()));
    }

    /**
     * @brief Allocate or resize the flip-model swap chain and its child when present.
     * @param metrics New physical client dimensions and window scale.
     * @return True when DXGI supplied a compatible set of buffers.
     */
    bool Resize(WindowMetrics metrics) {
        const auto size = SkISize::Make(metrics.pixel_width_, metrics.pixel_height_);
        if (size == size_) {
            return true;
        }

        /*
         * Size the native child before requesting new DXGI buffers so both use the same extent.
         */
        if (drawable_ && !SizeGpuDrawable(drawable_, metrics)) {
            return false;
        }
        if (swap_chain_) {
            /*
             * End the old extent before DXGI checks references. Ganesh can still hold
             * the previous buffers through queued draws after its wrappers are dropped.
             */
            buffers_ = {};
            context_->flushAndSubmit(GrSyncCpu::kYes);
            if (FAILED(swap_chain_->ResizeBuffers(
                    kBufferCount, size.width(), size.height(), kFormat, 0))) {
                return false;
            }
        } else {
            DXGI_SWAP_CHAIN_DESC1 description{};
            description.Width            = size.width();
            description.Height           = size.height();
            description.Format           = kFormat;
            description.SampleDesc.Count = 1;
            description.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            description.BufferCount      = kBufferCount;
            // Only composition chains require stretch. Keep HWND pixels at native size.
            description.Scaling = drawable_ ? DXGI_SCALING_NONE : DXGI_SCALING_STRETCH;
            description.SwapEffect = drawable_ ? DXGI_SWAP_EFFECT_FLIP_DISCARD
                                               : DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            description.AlphaMode = drawable_ ? DXGI_ALPHA_MODE_IGNORE : DXGI_ALPHA_MODE_PREMULTIPLIED;

            /*
             * DirectComposition requires sequential flip and attaches the color through a
             * visual. The ordinary chain belongs to the child HWND and redraws it every frame.
             */
            ComPtr<IDXGISwapChain1> chain;
            const auto created = drawable_
                                     ? factory_->CreateSwapChainForHwnd(
                                           backend_.fQueue.get(), drawable_, &description,
                                           nullptr, nullptr, chain.GetAddressOf())
                                     : factory_->CreateSwapChainForComposition(
                                           backend_.fQueue.get(), &description, nullptr,
                                           chain.GetAddressOf());
            ComPtr<IDXGISwapChain3> next;
            if (FAILED(created) || FAILED(chain.As(&next))) {
                return false;
            }
            if (visual_ && (FAILED(visual_->SetContent(next.Get())) ||
                            FAILED(composition_->Commit()))) {
                return false;
            }
            swap_chain_ = std::move(next);
        }
        size_ = size;
        return true;
    }

    /**
     * @brief Return the Skia buffer to D3D12's presentation state and submit queued commands.
     * @param surface Current wrapped back buffer.
     * @return True if Skia submitted the work to the command queue.
     */
    bool Submit(SkSurface& surface) {
        context_->flush(&surface, SkSurfaces::BackendSurfaceAccess::kPresent, {});
        return context_->submit();
    }
};

/**
 * @brief Initialize a D3D12 UI renderer for the requested presentation transport.
 * @param window Live host HWND.
 * @param layered True when this window uses per-pixel transparency.
 */
D3dRenderer::D3dRenderer(HWND window, bool layered) : state_(std::make_unique<State>()) {
    state_->valid_ = state_->Initialize(window, layered);
}

/**
 * @brief Retire GPU work while the native device and target remain valid.
 */
D3dRenderer::~D3dRenderer() {
    Finish();
#if defined(XOS_UI_VIDEO_D3D)
    state_->video_.reset();
#endif
#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
    state_->nerion_.reset();
#endif
    state_->buffers_ = {};
    if (state_->context_) {
        state_->context_->releaseResourcesAndAbandonContext();
    }

    /*
     * Drop the flip chain before destroying its child so DXGI can retire its HWND binding.
     */
    state_->swap_chain_.Reset();
    if (state_->drawable_ && IsWindow(state_->drawable_)) {
        DestroyWindow(state_->drawable_);
    }
}

/**
 * @brief Check whether failure requires returning to the CPU window transport.
 * @return True for a live Direct3D context.
 */
bool D3dRenderer::IsValid() const noexcept {
    return state_->valid_ && !state_->context_->abandoned();
}

/**
 * @brief Identify which child belongs to this presentation transport.
 * @return Borrowed opaque drawable, or null for a host visual.
 */
HWND D3dRenderer::GetNativeDrawable() const noexcept {
    return state_->drawable_;
}

/**
 * @brief Acquire the DXGI buffer selected for this frame and reuse its Ganesh wrapper.
 * @param metrics Physical client dimensions.
 * @return Borrowed GPU backing held by the returned Skia surface, or null after failure.
 */
sk_sp<SkSurface> D3dRenderer::Acquire(WindowMetrics metrics) {
    auto&      state = *state_;
    const auto size  = SkISize::Make(metrics.pixel_width_, metrics.pixel_height_);
    /*
     * A minimized window can temporarily have no drawable. Keep its device and buffers.
     */
    if (size.isEmpty()) {
        return {};
    }
    if (!IsValid() || !state.Resize(metrics)) {
        state.valid_ = false;
        return {};
    }
    /*
     * DXGI owns the flip index. Each wrapper preserves Ganesh's tracked state for
     * that buffer and can be reused until Resize replaces the native resources.
     */
    const auto index  = state.swap_chain_->GetCurrentBackBufferIndex();
    auto&      buffer = state.buffers_[index];
    if (!buffer) {
        GrD3DTextureResourceInfo resource;
        resource.fFormat        = kFormat;
        resource.fLevelCount    = 1;
        resource.fResourceState = D3D12_RESOURCE_STATE_PRESENT;
        if (FAILED(state.swap_chain_->GetBuffer(
                index, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&resource.fResource)))) {
            state.valid_ = false;
            return {};
        }
        const auto target =
            Nerion::Detail::D3D::MakeSkiaRenderTarget(size.width(), size.height(), resource);
        buffer = SkSurfaces::WrapBackendRenderTarget(
            state.context_.get(),
            target,
            kTopLeft_GrSurfaceOrigin,
            kRGBA_8888_SkColorType,
            SkColorSpace::MakeSRGB(),
            nullptr);
    }
    state.frame_ = buffer;
    state.valid_ = static_cast<bool>(state.frame_);
    return state.frame_;
}

/**
 * @brief Submit the rendered buffer before DXGI advances the composition swap chain.
 * @param surface Current Skia frame.
 * @return True when the shared queue accepted the present operation.
 */
bool D3dRenderer::Present(SkSurface& surface) {
    auto& state = *state_;
    if (state.frame_.get() != &surface) {
        return false;
    }
    const bool submitted = state.Submit(surface);
    state.frame_.reset();
    if (submitted && state.drawable_) {
        RECT bounds{};
        if (!GetClientRect(state.drawable_, &bounds) || bounds.right != surface.width() ||
            bounds.bottom != surface.height()) return false;
    }
    // The window's native display clock already paces frames.
    state.valid_ = submitted && SUCCEEDED(state.swap_chain_->Present(0, 0));

    /*
     * A successful opaque present covers any pending exposures on the child.
     */
    if (state.valid_ && state.drawable_) {
        ValidateRect(state.drawable_, nullptr);
    }
    return state.valid_;
}

/**
 * @brief Return an unpresented frame to the correct resource state before the next acquire.
 */
void D3dRenderer::Finish() noexcept {
    auto& state = *state_;
    if (state.frame_) {
        state.valid_ = state.Submit(*state.frame_);
        state.frame_.reset();
    }
}

}
#endif
