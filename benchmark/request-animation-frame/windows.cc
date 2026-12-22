/**
 * @file windows.cc
 * @brief Verify callback delivery through a real Win32 message pump.
 */

#include "../../components/request-animation-frame/request-animation-frame.h"

#include <cstdio>
#include <windows.h>

static int CountFrameWindows() {
    int count = 0;
    HWND window = nullptr;
    while ((window = FindWindowExW(HWND_MESSAGE, window, L"STATIC", nullptr))) {
        if (GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId()) {
            ++count;
        }
    }
    return count;
}

/**
 * @brief Confirm that the pool thread never invokes application code.
 * @return Zero on UI-thread delivery or if composition is unavailable.
 */
int main() {
    using namespace XOS::Animation;
    if (IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        std::puts("Skipped: desktop composition unavailable");
        return 0;
    }

    const auto baseline = CountFrameWindows();
    int cancelledCalls = 0;
    auto cancelled = [&](double) { ++cancelledCalls; };
    for (int i = 0; i < 32; ++i) {
        auto pending = RequestAnimationFrame(cancelled);
        if (GetAnimationFrameStatus(pending) != FrameState::PENDING ||
            CountFrameWindows() != baseline + 1) {
            return 2;
        }
        CancelAnimationFrame(pending);
        CancelAnimationFrame(pending);
        if (GetAnimationFrameStatus(pending) != FrameState::CANCELLED ||
            CountFrameWindows() != baseline) {
            return 3;
        }
    }

    /*
     * Record both thread identities across a real vblank notification.
     */
    const auto caller   = GetCurrentThreadId();
    DWORD      receiver = 0;
    double first = 0, second = 0;
    auto removed = RequestAnimationFrame(cancelled);
    auto handle = RequestAnimationFrame([&](double time) {
        receiver = GetCurrentThreadId();
        first = time;
    });
    auto sibling = RequestAnimationFrame([&](double time) { second = time; });
    CancelAnimationFrame(removed);

    /*
     * Process all thread windows, including message-only windows. Bound the wait
     * even if no compositor frames arrive in a remote session.
     */
    const auto start = GetTickCount();
    while (GetAnimationFrameStatus(handle) == FrameState::PENDING &&
           GetTickCount() - start < 3000) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&message);
        }
        if (!receiver) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        }
    }
    if (receiver != caller || cancelledCalls || first != second ||
        GetAnimationFrameStatus(handle) != FrameState::COMPLETED ||
        GetAnimationFrameStatus(sibling) != FrameState::COMPLETED ||
        CountFrameWindows() != baseline) {
        CancelAnimationFrame(handle);
        CancelAnimationFrame(sibling);
        return 1;
    }
    std::puts("Passed Win32 cancellation, batch timing and UI dispatch");
    return 0;
}
