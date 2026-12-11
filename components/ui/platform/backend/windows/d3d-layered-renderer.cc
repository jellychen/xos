/**
 * @file d3d-layered-renderer.cc
 * @brief Draws transparent Win32 windows directly into DXGI textures.
 */

#include "d3d-layered-renderer.h"

#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
#include "../../../renderer/nerion-host.h"
#endif

#if defined(NXR_UI_WINDOWS_D3D)
#include "include/core/SkColorSpace.h"
#include "include/core/SkSize.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"

#include <utility>

#include <dcomp.h>
#include <wrl/client.h>

namespace XOS::UI::Detail {
namespace {

using Microsoft::WRL::ComPtr;

/**
 * @brief Swap-chain and Skia format for premultiplied window pixels.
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
struct D3dLayeredRenderer::State {
    /**
     * @brief Native factory for the compositor-compatible swap chain.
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

#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
    /**
     * @brief Embedded Nerion views share this window's Direct3D graphics queue.
     */
    std::unique_ptr<NerionHost> nerion_;
#endif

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
     * @brief Premultiplied flip-model swap chain associated with the window.
     */
    ComPtr<IDXGISwapChain3> swap_chain_;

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
     * @brief Select a hardware adapter, install Ganesh and attach the lower visual.
     * @param window HWND that receives the compositor's client pixels.
     * @return True when the graphics context and visual are ready.
     */
    bool Initialize(HWND window) {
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
        context_ = GrDirectContext::MakeDirect3D(backend_);
#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
        if (context_) {
            nerion_ = std::make_unique<NerionHost>(
                *context_, Nerion::IsolatedOptions{.host_ = Nerion::HostGraphics::D3D12(backend_.fQueue.get())});
        }
#endif
        return context_ &&
               SUCCEEDED(DCompositionCreateDevice2(
                   nullptr,
                   __uuidof(IDCompositionDevice),
                   reinterpret_cast<void**>(composition_.GetAddressOf()))) &&
               SUCCEEDED(
                   composition_->CreateTargetForHwnd(window, FALSE, target_.GetAddressOf())) &&
               SUCCEEDED(composition_->CreateVisual(visual_.GetAddressOf())) &&
               SUCCEEDED(target_->SetRoot(visual_.Get()));
    }

    /**
     * @brief Allocate or resize the flip-model alpha swap chain.
     * @param size New physical client dimensions.
     * @return True when DXGI supplied a compatible set of buffers.
     */
    bool Resize(SkISize size) {
        if (size == size_) {
            return true;
        }
        if (swap_chain_) {
            // DXGI requires all acquired buffer references to be released before resizing.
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
            description.Scaling          = DXGI_SCALING_STRETCH;
            description.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            description.AlphaMode        = DXGI_ALPHA_MODE_PREMULTIPLIED;
            ComPtr<IDXGISwapChain1> chain;
            if (FAILED(factory_->CreateSwapChainForComposition(
                    backend_.fQueue.get(), &description, nullptr, chain.GetAddressOf())) ||
                FAILED(chain.As(&swap_chain_)) || FAILED(visual_->SetContent(swap_chain_.Get())) ||
                FAILED(composition_->Commit())) {
                return false;
            }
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
 * @brief Initialize a hardware alpha composition renderer.
 * @param window Live HWND reserving the lower visual target.
 */
D3dLayeredRenderer::D3dLayeredRenderer(HWND window) : state_(std::make_unique<State>()) {
    state_->valid_ = state_->Initialize(window);
}

/**
 * @brief Retire GPU work while the native device and target remain valid.
 */
D3dLayeredRenderer::~D3dLayeredRenderer() {
    Finish();
#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
    state_->nerion_.reset();
#endif
    if (state_->context_) {
        state_->context_->releaseResourcesAndAbandonContext();
    }
}

/**
 * @brief Check whether failure requires returning to the CPU window transport.
 * @return True for a live Direct3D context.
 */
bool D3dLayeredRenderer::IsValid() const noexcept {
    return state_->valid_ && !state_->context_->abandoned();
}

/**
 * @brief Acquire the DXGI buffer selected for this frame and wrap it without a copy.
 * @param metrics Physical client dimensions.
 * @return Borrowed GPU backing held by the returned Skia surface, or null after failure.
 */
sk_sp<SkSurface> D3dLayeredRenderer::Acquire(WindowMetrics metrics) {
    auto&      state = *state_;
    const auto size  = SkISize::Make(metrics.pixel_width_, metrics.pixel_height_);
    if (!IsValid() || !state.Resize(size)) {
        state.valid_ = false;
        return {};
    }
    GrD3DTextureResourceInfo resource;
    resource.fFormat        = kFormat;
    resource.fLevelCount    = 1;
    resource.fResourceState = D3D12_RESOURCE_STATE_PRESENT;
    if (FAILED(state.swap_chain_->GetBuffer(
            state.swap_chain_->GetCurrentBackBufferIndex(),
            __uuidof(ID3D12Resource),
            reinterpret_cast<void**>(&resource.fResource)))) {
        state.valid_ = false;
        return {};
    }
    const GrBackendRenderTarget target(size.width(), size.height(), resource);
    state.frame_ = SkSurfaces::WrapBackendRenderTarget(
        state.context_.get(),
        target,
        kTopLeft_GrSurfaceOrigin,
        kRGBA_8888_SkColorType,
        SkColorSpace::MakeSRGB(),
        nullptr);
    state.valid_ = static_cast<bool>(state.frame_);
    return state.frame_;
}

/**
 * @brief Submit the rendered buffer before DXGI advances the composition swap chain.
 * @param surface Current Skia frame.
 * @return True when the shared queue accepted the present operation.
 */
bool D3dLayeredRenderer::Present(SkSurface& surface) {
    auto& state = *state_;
    if (state.frame_.get() != &surface) {
        return false;
    }
    const bool submitted = state.Submit(surface);
    state.frame_.reset();
    // The window's native display clock already paces frames.
    state.valid_ = submitted && SUCCEEDED(state.swap_chain_->Present(0, 0));
    return state.valid_;
}

/**
 * @brief Return an unpresented frame to the correct resource state before the next acquire.
 */
void D3dLayeredRenderer::Finish() noexcept {
    auto& state = *state_;
    if (state.frame_) {
        state.valid_ = state.Submit(*state.frame_);
        state.frame_.reset();
    }
}

}
#endif
