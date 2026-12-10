/**
 * @file metal.mm
 * @brief Runs the viewport through the same AppKit Metal target used by desktop windows.
 */
#include "viewport.h"
#include "../../../../components/ui/platform/backend/macos/metal-renderer.h"

#include <stdexcept>

/**
 * @brief Acquire a real native Metal drawable and paint the mixed UI tree onto it.
 */
void VerifyAppKitViewport(const std::filesystem::path& model) {
    @autoreleasepool {
        XOS::UI::Detail::MetalRenderer renderer(true);
        auto surface = renderer.Acquire({96, 64, 1}, CGRectMake(0, 0, 96, 64));
        if (!surface) {
            throw std::runtime_error("Could not acquire the AppKit Metal drawable");
        }
        VerifyViewport(*surface);
        VerifySambaViewport(*surface, model);
        renderer.Finish();
    }
}
