/**
 * @file macos.mm
 * @brief Resolves macOS bundle resources and preferred language with ARC.
 */

#include "platform.h"
#import <AppKit/AppKit.h>
#include "../components/res/assets.h"
#include "../components/res/languages.h"
#include <array>

#import <Foundation/Foundation.h>

namespace XOS::Sr3d::Detail {

/**
 * @brief Copy the executable location before the autorelease pool drains.
 * @return Bundle resources in the app or executable-relative assets for command-line tests.
 */
std::filesystem::path FindAssets() {
    @autoreleasepool {
        /*
         * Foundation owns the path bytes until the end of this scope.
         */
        NSBundle* bundle = NSBundle.mainBundle;
        if ([bundle.bundlePath.pathExtension isEqualToString:@"app"] && bundle.resourcePath.length) {
            return std::filesystem::path(bundle.resourcePath.fileSystemRepresentation) / "assets";
        }
        NSString* executable = bundle.executablePath;
        if (executable.length == 0) {
            return {};
        }
        return std::filesystem::path(executable.fileSystemRepresentation).parent_path() / "assets";
    }
}

/**
 * @brief Walk the user's preferred languages until a complete translation is available.
 * @return Canonical catalog ID, with English as the fallback.
 */
std::string GetSystemLanguage() {
    @autoreleasepool {
        for (NSString* tag in NSLocale.preferredLanguages) {
            const auto catalog = CatalogFor(tag.UTF8String);
            if (!catalog.empty()) {
                return std::string(catalog);
            }
        }
        return "en";
    }
}

/**
 * @brief Select the native frame layout.
 * @return True on Windows.
 */
bool UsesClientChrome() noexcept {
    return false;
}

/**
 * @brief List platform GPU backends in preference order.
 * @return A static list valid until process exit.
 */
std::span<const UI::Win32GpuBackend> GraphicsBackends() noexcept {
    /*
     * The implicit macOS device uses Metal. Windows tries D3D12 before Vulkan and ANGLE.
     */
    static constexpr std::array kDevices = {UI::Win32GpuBackend::NONE};
    return kDevices;
}
}

/**
 * @brief Enter the AppKit event loop on the main thread.
 * @return Process status.
 */
int main() {
    return XOS::Sr3d::Detail::Launch();
}
