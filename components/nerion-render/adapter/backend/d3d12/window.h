/**
 * @file window.h
 * @brief Present to an ordinary HWND or a per-pixel transparent DirectComposition visual.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_WINDOW_H
#define NXR_RENDER_ADAPTER_D3D12_WINDOW_H

#include "stream.h"
#include "../../../core/pixel-size.h"
#include "../../../platform/surface.h"

#include <dcomp.h>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Own a flip-model swap chain on the same direct queue as scene rendering.
 */
class Window final {
public:

    /**
     * @brief Validate a borrowed HWND and acquire a composition target when alpha is required.
     * @param surface Retained or borrowed platform surface.
     */
    explicit Window(const Surface& surface);

    /**
     * @brief Create or resize the native buffers before encoding commands into them.
     * @param stream Direct queue and factory.
     * @param size Physical pixels requested by the host.
     */
    void Resize(Stream& stream, PixelSize size);

    /**
     * @brief Check whether the retained native handle still refers to a live HWND.
     * @return True until the host destroys its window.
     */
    [[nodiscard]] bool IsAlive() const noexcept {
        return IsWindow(static_cast<HWND>(surface_.NativeHandle())) != FALSE;
    }

    /**
     * @brief Expose the next back buffer only after a complete allocation or resize.
     * @return Borrowed back buffer, or null while the client has no usable drawable.
     */
    [[nodiscard]] ID3D12Resource* Acquire() const noexcept;

    /**
     * @brief Native presentation object, held across zero-size client changes.
     */
    ComPtr<IDXGISwapChain3> chain_;

private:

    /**
     * @brief Backbuffer references published together after successful acquisition.
     */
    std::array<ComPtr<ID3D12Resource>, 3> buffers_;

    /**
     * @brief Window lease and the native swap-chain extent, even during buffer reacquisition.
     */
    Surface   surface_;
    PixelSize allocation_size_{};

    /**
     * @brief Composition objects retained for transparent desktop windows.
     */
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
