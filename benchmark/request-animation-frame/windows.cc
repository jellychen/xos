/**
 * @file windows.cc
 * @brief Verify callback delivery through a real Win32 message pump.
 */

#include "../../components/request-animation-frame/request-animation-frame.h"

#include <windows.h>

/**
 * @brief Confirm that the pool thread never invokes application code.
 * @return Zero on UI-thread delivery or if composition is unavailable.
 */
int main() {
    using namespace XOS::Animation;
    if (IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        return 0;
    }

    /*
     * Record both thread identities across a real vblank notification.
     */
    const auto caller   = GetCurrentThreadId();
    DWORD      receiver = 0;
    auto       handle   = RequestAnimationFrame([&](double) { receiver = GetCurrentThreadId(); });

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
    CancelAnimationFrame(handle);
    return receiver == caller ? 0 : 1;
}
