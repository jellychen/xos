/**
 * @file window.cc
 * @brief Native HWND and alpha composition use the same GPU-only presentation path.
 */

#include "window.h"

#include <utility>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Validate the native target and attach a DirectComposition root when requested.
 * @param surface Windows surface owned by the caller or retained through its lease.
 */
Window::Window(const Surface& surface) : surface_(surface) {
    if (surface.Kind() != SurfaceKind::WIN32_WINDOW ||
        !IsWindow(static_cast<HWND>(surface.NativeHandle()))) {
        throw std::invalid_argument("D3D12 presentation requires a live HWND");
    }
    if (surface.RequiresCompositorAlpha()) {
        Check(
            DCompositionCreateDevice2(nullptr, IID_PPV_ARGS(&composition_)),
            "create composition device");
        Check(
            composition_->CreateTargetForHwnd(
                static_cast<HWND>(surface.NativeHandle()), FALSE, &target_),
            "attach composition target");
        Check(composition_->CreateVisual(&visual_), "create composition visual");
        Check(target_->SetRoot(visual_.Get()), "install composition root");
    }
}

/**
 * @brief Release acquired backbuffers only after completion and rebuild them at the new extent.
 * @param stream Queue also used by the renderer.
 * @param size Desired drawable dimensions.
 */
void Window::Resize(Stream& stream, PixelSize size) {
    if (!size.width_ || !size.height_ || !IsAlive() ||
        (size == allocation_size_ && buffers_.front())) {
        return;
    }
    constexpr auto kFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (!chain_) {
        DXGI_SWAP_CHAIN_DESC1 description{};
        description.Width            = size.width_;
        description.Height           = size.height_;
        description.Format           = kFormat;
        description.SampleDesc.Count = 1;
        description.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount      = 3;
        description.Scaling          = DXGI_SCALING_STRETCH;
        description.SwapEffect =
            composition_ ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL : DXGI_SWAP_EFFECT_FLIP_DISCARD;
        description.AlphaMode =
            composition_ ? DXGI_ALPHA_MODE_PREMULTIPLIED : DXGI_ALPHA_MODE_IGNORE;
        ComPtr<IDXGISwapChain1> chain;
        if (composition_) {
            Check(
                stream.factory_->CreateSwapChainForComposition(
                    stream.queue_.Get(), &description, nullptr, &chain),
                "create transparent swap chain");
            Check(visual_->SetContent(chain.Get()), "bind composition content");
            Check(composition_->Commit(), "commit composition content");
        } else {
            Check(
                stream.factory_->CreateSwapChainForHwnd(
                    stream.queue_.Get(),
                    static_cast<HWND>(surface_.NativeHandle()),
                    &description,
                    nullptr,
                    nullptr,
                    &chain),
                "create window swap chain");
        }
        Check(chain.As(&chain_), "query swap-chain buffers");
    } else if (size != allocation_size_) {
        /*
         * Release the renderer's GPU references before DXGI can replace its buffers.
         * If DXGI rejects the resize, keep the actual native extent for a later retry.
         */
        stream.Drain();
        buffers_           = {};
        const auto resized = chain_->ResizeBuffers(3, size.width_, size.height_, kFormat, 0);
        if (FAILED(resized)) {
            DXGI_SWAP_CHAIN_DESC1 current{};
            allocation_size_ =
                SUCCEEDED(chain_->GetDesc1(&current))
                    ? PixelSize{static_cast<int>(current.Width), static_cast<int>(current.Height)}
                    : PixelSize{};
            Check(resized, "resize swap chain");
        }
    }

    /*
     * If only the buffer acquisition failed, retry it at this extent without another resize.
     * Publish the complete array together so presentation never sees a partial allocation.
     */
    allocation_size_ = size;
    decltype(buffers_) next;
    for (UINT index = 0; index < next.size(); ++index) {
        Check(chain_->GetBuffer(index, IID_PPV_ARGS(&next[index])), "acquire swap-chain buffer");
    }
    buffers_ = std::move(next);
}

/**
 * @brief Borrow the current buffer after checking that all resize work completed.
 * @return Buffer valid until the next resize or detach.
 */
ID3D12Resource* Window::Acquire() const noexcept {
    if (!chain_ || !buffers_.front()) {
        return nullptr;
    }
    return buffers_[chain_->GetCurrentBackBufferIndex()].Get();
}

}  // namespace XOS::Nerion::Detail::D3D
