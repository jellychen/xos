/**
 * @file vertical-blank.cc
 * @brief Delivers native DXGI ticks asynchronously to the window's UI thread.
 */

#include "vertical-blank.h"

#include <objbase.h>
#if defined(_MSC_VER) && __has_include(<d3dkmthk.h>)
#include <winternl.h>
#include <d3dkmthk.h>
#define NXR_UI_WDDM_VBLANK 1
#endif

#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Start the native display wait thread.
 * @param window Borrowed HWND valid until teardown.
 */
VerticalBlank::VerticalBlank(HWND window) : window_(window), thread_([this] { Run(); }) {
}

/**
 * @brief Stop consuming jobs and release queued output references.
 */
VerticalBlank::~VerticalBlank() {
    {
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_one();
    thread_.join();
    if (pending_) {
        pending_->Release();
    }
}

/**
 * @brief Retain the newest requested DXGI output for asynchronous waiting.
 * @param output Active native monitor.
 * @param token Generation checked when the result arrives.
 */
void VerticalBlank::Request(IDXGIOutput* output, WPARAM token) {
    output->AddRef();
    IDXGIOutput* discarded = nullptr;
    {
        const std::scoped_lock lock(mutex_);
        discarded = std::exchange(pending_, output);
        token_    = token;
    }
    if (discarded) {
        discarded->Release();
    }
    wake_.notify_one();
}

/**
 * @brief A delayed message from a former monitor must never time the new window output.
 * @param token Token.
 * @return The matching value, or no value if unavailable.
 */
std::optional<std::chrono::steady_clock::time_point> VerticalBlank::TakeDeliveryTime(WPARAM token) {
    const std::scoped_lock lock(mutex_);
    if (token != delivered_token_) {
        return {};
    }
    return std::exchange(delivered_at_, std::nullopt);
}

/**
 * @brief Wait for an actual vertical blank and post whether the driver delivered it.
 */
void VerticalBlank::Run() noexcept {
    const bool apartment = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
#if defined(NXR_UI_WDDM_VBLANK)
    /*
     * Wait directly on the monitor source when available. Keep the adapter
     * on this worker and reopen it only on output replacement.
     */
    IDXGIOutput*                         current = nullptr;
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME source{};
    const auto                           release = [&]() noexcept {
        if (source.hAdapter) {
            const D3DKMT_CLOSEADAPTER close{source.hAdapter};
            static_cast<void>(D3DKMTCloseAdapter(&close));
            source = {};
        }
        if (current) {
            std::exchange(current, nullptr)->Release();
        }
    };
#endif
    for (;;) {
        IDXGIOutput* output = nullptr;
        WPARAM       token  = 0;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [&] { return stopping_ || pending_; });
            if (stopping_) {
                break;
            }
            output = std::exchange(pending_, nullptr);
            token  = token_;
        }
        bool waited = false;
#if defined(NXR_UI_WDDM_VBLANK)
        if (output != current) {
            release();
            current = output;
            current->AddRef();
            DXGI_OUTPUT_DESC description{};
            if (SUCCEEDED(output->GetDesc(&description))) {
                wcscpy_s(source.DeviceName, description.DeviceName);
                if (D3DKMTOpenAdapterFromGdiDisplayName(&source) != 0) {
                    source = {};
                }
            }
        }
        if (source.hAdapter) {
            const D3DKMT_WAITFORVERTICALBLANKEVENT wait{source.hAdapter, 0, source.VidPnSourceId};
            waited = D3DKMTWaitForVerticalBlankEvent(&wait) == 0;
            if (!waited) {
                release();
            }
        }
#endif
        const auto result    = waited ? S_OK : output->WaitForVBlank();
        const auto delivered = std::chrono::steady_clock::now();
        {
            const std::scoped_lock lock(mutex_);
            delivered_token_ = token;
            delivered_at_    = SUCCEEDED(result) ? std::optional(delivered) : std::nullopt;
        }

        /*
         * Do not wait for a driver-side reference release before notifying the UI.
         */
        PostMessageW(window_, kVerticalBlankResult, token, SUCCEEDED(result) ? 1 : 0);
        output->Release();
    }
#if defined(NXR_UI_WDDM_VBLANK)
    release();
#endif
    if (apartment) {
        CoUninitialize();
    }
}

}
