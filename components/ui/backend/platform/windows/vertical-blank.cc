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
 */
std::optional<std::chrono::steady_clock::time_point> VerticalBlank::GetDeliveryTime(WPARAM token) {
    const std::scoped_lock lock(mutex_);
    return token == delivered_token_ ? std::optional(delivered_at_) : std::nullopt;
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
        const auto delivered = std::chrono::steady_clock::now();
        {
            const std::scoped_lock lock(mutex_);
            delivered_token_ = token;
            delivered_at_ = delivered;
        }
        output->Release();
        PostMessageW(window_, kVerticalBlankResult, token, SUCCEEDED(result) ? 1 : 0);
    }
    if (apartment) {
        CoUninitialize();
    }
}

}
