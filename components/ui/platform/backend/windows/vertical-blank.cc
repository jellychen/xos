/**
 * @file vertical-blank.cc
 * @brief Delivers native DXGI ticks asynchronously to the window's UI thread.
 */

#include "vertical-blank.h"

#include <objbase.h>

#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Start the native display wait thread.
 * @param window Borrowed HWND valid until teardown.
 * @param message Private result message.
 */
VerticalBlank::VerticalBlank(HWND window, UINT message)
    : window_(window), message_(message), thread_([this] { Run(); }) {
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
 * @brief Wait for an actual vertical blank and post whether the driver delivered it.
 */
void VerticalBlank::Run() noexcept {
    const bool apartment = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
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
        const auto result = output->WaitForVBlank();
        output->Release();
        PostMessageW(window_, message_, token, SUCCEEDED(result) ? 1 : 0);
    }
    if (apartment) {
        CoUninitialize();
    }
}

}
