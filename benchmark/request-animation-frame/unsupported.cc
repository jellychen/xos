/**
 * @file unsupported.cc
 * @brief Check the portable fallback without any display SDK.
 */

#include "../../components/request-animation-frame/request-animation-frame.h"
#include "../../components/request-animation-frame/screens.h"

/**
 * @brief Ensure no synthetic callbacks or displays appear without platform support.
 * @return Zero if every operation reports its capability accurately.
 */
int main() {
    using namespace XOS::Animation;

    /*
     * Failed requests retain their reason after cancellation.
     */
    bool called = false;
    auto handle = RequestAnimationFrame([&](double) { called = true; });
    CancelAnimationFrame(handle);
    if (called || GetAnimationFrameStatus(handle) != FrameState::UNSUPPORTED ||
        IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }

    /*
     * Check both implicit window queries and explicit output placement.
     */
    void*                window = nullptr;
    Display              display;
    std::vector<Display> displays;
    if (GetDefaultWindow(window) != DisplayStatus::UNSUPPORTED ||
        EnumerateDisplays(displays) != DisplayStatus::UNSUPPORTED ||
        GetWindowDisplay(display) != DisplayStatus::UNSUPPORTED ||
        MoveWindowToDisplay(1) != DisplayStatus::UNSUPPORTED) {
        return 2;
    }
    /*
     * An unavailable window must not be reported as a window on a secondary monitor.
     */
    bool onPrimary = true;
    if (GetPrimaryDisplay(display) != DisplayStatus::UNSUPPORTED ||
        IsWindowOnPrimaryDisplay(onPrimary) != DisplayStatus::UNSUPPORTED || !onPrimary ||
        MoveWindowToPrimaryDisplay() != DisplayStatus::UNSUPPORTED) {
        return 3;
    }
    return 0;
}
