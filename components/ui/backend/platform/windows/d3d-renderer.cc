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
#include <dxgi1_4.h>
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
constexpr UINT kBufferCount = 3;

/**
 * @brief Allow several composition intervals after the last opaque replacement.
 */
constexpr UINT kResizeGraceMs = 120;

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
    /**
     * @brief Importer bound to this context's D3D12 device.
     */
    std::unique_ptr<D3dVideoImporter> video_;
#endif

#if defined(XOS_UI_HAS_NERION) && defined(NXR_HAS_D3D12)
    /**
     * @brief Embedded Nerion views share this window's Direct3D graphics queue.
     */
    std::unique_ptr<NerionHost> nerion_;
#endif

    /**
     * @brief True for premultiplied content that must never expose an opaque backing.
     */
    bool layered_ = false;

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
     * @brief Flip-model swap chain for the next presentation.
     */
    ComPtr<IDXGISwapChain3> swap_chain_;

    /**
     * @brief Last committed chain, including across abandoned resize acquisitions.
     */
    ComPtr<IDXGISwapChain3> attached_chain_;

    /**
     * @brief Opaque content above the temporary backing held by the root visual.
     */
    ComPtr<IDCompositionVisual> foreground_;

    /**
     * @brief Borrowed host for UI-thread timer delivery until the renderer is destroyed.
     */
    HWND window_ = nullptr;

    /**
     * @brief True while the root visual still covers a swap chain transition.
     */
    bool has_backing_ = false;

    /**
     * @brief Earliest valid timer delivery in system uptime milliseconds, or zero if disarmed.
     */
    ULONGLONG retire_after_ = 0;

    /**
     * @brief Ganesh wrappers indexed by the native flip buffer for the current extent.
     */
    std::array<sk_sp<SkSurface>, kBufferCount> buffers_;

    /**
     * @brief Current frame, retained even if its native geometry changes during painting.
     */
    sk_sp<SkSurface> frame_;

    /**
     * @brief True if the detached buffer is complete and needs only presentation.
     */
    bool prepared_ = false;

    /**
     * @brief Current swap-chain dimensions in physical pixels.
     */
    SkISize size_ = SkISize::MakeEmpty();

    /**
     * @brief Last committed extent, independent of any superseded acquisitions.
     */
    SkISize attached_size_ = SkISize::MakeEmpty();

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

        /*
         * The default output order puts the primary hardware adapter first. Skip WARP so the
         * requested GPU mode can be distinguished from CPU fallback.
         */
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
         * Bind to the lower host visual, below HWND controls and the WebView
         * overlay. A separate child would resize before its new chain is ready.
         */
        window_  = window;
        layered_ = layered;
        return SUCCEEDED(DCompositionCreateDevice2(
                   nullptr,
                   __uuidof(IDCompositionDevice),
                   reinterpret_cast<void**>(composition_.GetAddressOf()))) &&
               SUCCEEDED(
                   composition_->CreateTargetForHwnd(window, FALSE, target_.GetAddressOf())) &&
               SUCCEEDED(composition_->CreateVisual(visual_.GetAddressOf())) &&
               SUCCEEDED(target_->SetRoot(visual_.Get())) &&
               (layered_ || (SUCCEEDED(composition_->CreateVisual(foreground_.GetAddressOf())) &&
                             SUCCEEDED(visual_->AddVisual(foreground_.Get(), TRUE, nullptr))));
    }

    /**
     * @brief Allocate or resize the flip-model swap chain for the host visual.
     * @param metrics New physical client dimensions and window scale.
     * @return True when DXGI supplied a compatible set of buffers.
     */
    bool Resize(WindowMetrics metrics) {
        const auto size = SkISize::Make(metrics.pixel_width_, metrics.pixel_height_);
        if (size == size_) {
            return true;
        }

        /*
         * Keep the current visual alive until the first present at the new size.
         * Resizing the attached chain would force a synchronous GPU drain.
         */
        DXGI_SWAP_CHAIN_DESC1 description{};
        description.Width            = size.width();
        description.Height           = size.height();
        description.Format           = kFormat;
        description.SampleDesc.Count = 1;
        description.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;

        /*
         * Allow an opaque animation to submit while the compositor still owns
         * the preceding buffer. Keep transparent windows on two buffers.
         */
        description.BufferCount = layered_ ? 2 : kBufferCount;

        /*
         * Composition chains require this flag. The visual has no scale transform,
         * so every buffer pixel stays at its native size during a window resize.
         */
        description.Scaling    = DXGI_SCALING_STRETCH;
        description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        description.AlphaMode  = layered_ ? DXGI_ALPHA_MODE_PREMULTIPLIED : DXGI_ALPHA_MODE_IGNORE;

        ComPtr<IDXGISwapChain1> chain;
        ComPtr<IDXGISwapChain3> next;
        if (FAILED(factory_->CreateSwapChainForComposition(
                backend_.fQueue.get(), &description, nullptr, chain.GetAddressOf())) ||
            FAILED(chain.As(&next))) {
            return false;
        }
        buffers_    = {};
        swap_chain_ = std::move(next);
        size_       = size;
        return true;
    }

    /**
     * @brief Disarm the host timer before releasing this renderer or its outgoing visual.
     */
    void CancelRetirement() noexcept {
        if (std::exchange(retire_after_, 0)) {
            KillTimer(window_, kResizeBackingTimer);
        }
    }

    /**
     * @brief Clear the background visual without invalidating or resubmitting the client.
     */
    void RetireBacking() noexcept {
        CancelRetirement();

        /*
         * Keep the flag set on failure so the next present retries detachment.
         */
        if (has_backing_ && SUCCEEDED(visual_->SetContent(nullptr)) &&
            SUCCEEDED(composition_->Commit())) {
            has_backing_ = false;
        }
    }

    /**
     * @brief Record a committed replacement and schedule cleanup even on a static desktop.
     */
    void TrackReplacement() noexcept {
        has_backing_ = !layered_ && attached_chain_.Get() != nullptr;
        if (has_backing_) {
            /*
             * SetTimer resets the previous countdown. A WM_TIMER already in the queue
             * must not detach the new backing before the latest deadline.
             */
            retire_after_ = GetTickCount64() + kResizeGraceMs;
            if (!SetTimer(window_, kResizeBackingTimer, kResizeGraceMs, nullptr)) {
                RetireBacking();
            }
        }
    }

    /**
     * @brief Return the Skia buffer to D3D12's presentation state and submit queued commands.
     * @param surface Current wrapped back buffer.
     * @param sync Wait for completion if the attached visual cannot cover newly exposed pixels.
     * @return True if Skia submitted the work to the command queue.
     */
    bool Submit(SkSurface& surface, GrSyncCpu sync = GrSyncCpu::kNo) {
        context_->flush(&surface, SkSurfaces::BackendSurfaceAccess::kPresent, {});
        return context_->submit(sync);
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
    state_->CancelRetirement();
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

    state_->attached_chain_.Reset();
    state_->swap_chain_.Reset();
}

/**
 * @brief Check whether failure requires returning to the CPU window transport.
 * @return True for a live Direct3D context.
 */
bool D3dRenderer::IsValid() const noexcept {
    return state_->valid_ && !state_->context_->abandoned();
}

/**
 * @brief Inspect the outgoing composition visual on the host thread.
 * @return True while the root visual retains old content.
 */
bool D3dRenderer::HasResizeBacking() const noexcept {
    return state_->has_backing_;
}

/**
 * @brief Check for a current or previously published chain.
 * @return True while the renderer retains presentation textures.
 */
bool D3dRenderer::HasPresentationBuffers() const noexcept {
    return state_->swap_chain_ || state_->attached_chain_;
}

/**
 * @brief Retire both visual layers after a sustained minimize without losing the GPU context.
 */
void D3dRenderer::ReleaseMinimizedBuffers() noexcept {
    auto& state = *state_;
    if (state.frame_ || !HasPresentationBuffers() || !IsValid()) {
        return;
    }

    /*
     * Drain the last submission before releasing the wrapped back buffers. Keep the
     * existing chain on failure and let the next acquire handle device loss.
     */
    if (!state.context_->submit(GrSyncCpu::kYes) || !IsIconic(state.window_)) {
        return;
    }
    state.CancelRetirement();
    if (FAILED(state.visual_->SetContent(nullptr)) ||
        (state.foreground_ && FAILED(state.foreground_->SetContent(nullptr))) ||
        FAILED(state.composition_->Commit())) {
        /*
         * A pending detach can still be applied by a later commit. Force the
         * next present to republish the foreground even at the same extent.
         */
        state.attached_chain_.Reset();
        return;
    }
    state.has_backing_ = false;
    state.buffers_     = {};
    state.attached_chain_.Reset();
    state.swap_chain_.Reset();
    state.size_ = SkISize::MakeEmpty();
}

/**
 * @brief Sample the same adapter used by the Skia command queue.
 * @return Process usage on the local segment of node zero, or no value on failure.
 */
std::optional<std::uint64_t> D3dRenderer::GetLocalVideoMemoryBytes() const noexcept {
    /*
     * Do not query DXGI during normal drawing. The active adapter can differ
     * from the first enumerated adapter on a multi-GPU system.
     */
    ComPtr<IDXGIAdapter3>        adapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (!state_->backend_.fAdapter ||
        FAILED(state_->backend_.fAdapter->QueryInterface(IID_PPV_ARGS(adapter.GetAddressOf()))) ||
        FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
        return std::nullopt;
    }
    return info.CurrentUsage;
}

/**
 * @brief Ignore stale deliveries after a newer resize or same-size present.
 */
void D3dRenderer::OnResizeTimer() noexcept {
    if (state_->retire_after_ && GetTickCount64() >= state_->retire_after_) {
        state_->RetireBacking();
    }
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
     * A minimized host has no drawable. Reallocate only when real dimensions return.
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
 * @brief Complete the existing resize fence while the outgoing visual still fits.
 * @param surface Acquired buffer for the proposed client rectangle.
 */
void D3dRenderer::PrepareResize(SkSurface& surface) noexcept {
    /*
     * A regular animation or a premultiplied overlay must not pay for a
     * synchronous fence. Detached opaque growth already needs this wait.
     */
    auto& state = *state_;
    if (state.frame_.get() == &surface && !state.layered_ && !state.prepared_ &&
        state.swap_chain_.Get() != state.attached_chain_.Get() &&
        (state.size_.width() > state.attached_size_.width() ||
         state.size_.height() > state.attached_size_.height())) {
        state.valid_    = state.Submit(surface, GrSyncCpu::kYes);
        state.prepared_ = true;
    }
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

    /*
     * The previous opaque visual can cover a shrinking client until the flip
     * completes. Wait for newly exposed pixels on either axis before committing
     * a larger visual, especially on maximize. Never use an abandoned extent.
     */
    const bool attach = state.attached_chain_.Get() != state.swap_chain_.Get();

    /*
     * Neither a new window nor a restore after trimming has a previous visual
     * to cover outstanding GPU work. Only startup needs a composition fence.
     */
    const bool startup = state.attached_size_.isEmpty();
    const bool exposed =
        !state.attached_chain_ || (attach && !state.layered_ &&
                                   (state.size_.width() > state.attached_size_.width() ||
                                    state.size_.height() > state.attached_size_.height()));
    const bool submitted = std::exchange(state.prepared_, false)
                               ? state.valid_
                               : state.Submit(surface, exposed ? GrSyncCpu::kYes : GrSyncCpu::kNo);
    state.frame_.reset();
    state.valid_ = submitted && SUCCEEDED(state.swap_chain_->Present(0, 0));
    if (state.valid_ && attach) {
        /*
         * A child visual composites above its parent's content. Publish the
         * opaque replacement and its previous backing in the same transaction.
         * Never place stale content under a translucent frame.
         */
        const auto next = state.layered_ ? state.visual_.Get() : state.foreground_.Get();
        state.valid_ =
            (state.layered_ || SUCCEEDED(state.visual_->SetContent(state.attached_chain_.Get()))) &&
            SUCCEEDED(next->SetContent(state.swap_chain_.Get())) &&
            SUCCEEDED(state.composition_->Commit()) &&
            (!startup || SUCCEEDED(state.composition_->WaitForCommitCompletion()));
        if (state.valid_) {
            state.TrackReplacement();
            state.attached_chain_ = state.swap_chain_;
            state.attached_size_  = state.size_;
        }
    } else if (state.valid_ && state.has_backing_) {
        /*
         * Active animation already supplied another frame. Skip the idle grace period.
         */
        state.RetireBacking();
    }

    return state.valid_;
}

/**
 * @brief Return an unpresented frame to the correct resource state before the next acquire.
 */
void D3dRenderer::Finish() noexcept {
    auto& state = *state_;
    if (state.frame_) {
        if (!std::exchange(state.prepared_, false)) {
            state.valid_ = state.Submit(*state.frame_);
        }
        state.frame_.reset();
    }
}

}
#endif
