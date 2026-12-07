/**
 * @file apple-mobile-backend.h
 * @brief Shares native application services between iOS and visionOS.
 */

#ifndef NXR_PLATFORM_BACKEND_APPLE_MOBILE_BACKEND_H
#define NXR_PLATFORM_BACKEND_APPLE_MOBILE_BACKEND_H

#include "apple-system.h"

#import <UIKit/UIKit.h>

namespace XOS::Platform::Internal {

/**
 * @brief Implements the app-scoped services shared by Apple mobile platforms.
 */
class AppleMobileBackend final : public Backend {
public:

    /**
     * @brief Binds the portable Apple services to the identity of the native target.
     * @param system Operating-system identifier.
     * @param name Process-lifetime display name for system information.
     */
    AppleMobileBackend(OperatingSystem system, std::string_view name)
        : system_(system), name_(name) {
    }

    /**
     * @brief Identifies this implementation’s operating-system target.
     * @return Operating-system identifier for the selected adapter.
     */
    OperatingSystem System() const noexcept override {
        return system_;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param capability Operation or permission to query.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO:
        case Capability::MEMORY_INFO:   return Availability::AVAILABLE;
        case Capability::OPEN_WEB_PAGE: return CanOpen();
        default:                        return Backend::Query(capability);
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param page Native settings page requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(SettingsPage page) const override {
        return page == SettingsPage::THIS_APP ? CanOpen() : Availability::UNSUPPORTED;
    }

    /**
     * @brief Resolves the requested directory using the target’s filesystem conventions.
     * @param directory Directory kind or location to inspect.
     * @return The resolved absolute filesystem path or an error.
     */
    Result<std::filesystem::path> GetDirectory(Directory directory) const override {
        return AppleAppDirectory(directory);
    }

    /**
     * @brief Reads the operating-system and processor snapshot from the target.
     * @return System information or an error obtaining it.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        @autoreleasepool {
            return AppleSystemInfo(std::string(name_));
        }
    }

    /**
     * @brief Reports the physical memory information available on this target.
     * @return Physical memory information or an error obtaining it.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        @autoreleasepool {
            return AppleMemoryCapacity();
        }
    }

    /**
     * @brief Dispatches a supported settings destination through the native desktop or app.
     * @param page Native settings page requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenSettings(SettingsPage page) const override {
        @autoreleasepool {
            if (page != SettingsPage::THIS_APP) {
                return Unsupported();
            }
            return OpenUrl([NSURL URLWithString:UIApplicationOpenSettingsURLString]);
        }
    }

private:

    /**
     * @brief Checks whether the application is active before opening a system destination.
     * @return Current service availability, including permission or support limits.
     */
    static Availability CanOpen() {
        @autoreleasepool {
            if (NSThread.isMainThread &&
                UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
                return Availability::UNAVAILABLE;
            }
            return Availability::AVAILABLE;
        }
    }

    /**
     * @brief Submits the destination to UIApplication on the main thread.
     * @param url Validated destination URL supplied by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    static ActionResult OpenUrl(NSURL* url) {
        if (!url) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Invalid URL"};
        }
        if (NSThread.isMainThread) {
            if (CanOpen() != Availability::AVAILABLE) {
                return Unavailable("Opening a URL requires the active application");
            }
            [UIApplication.sharedApplication openURL:url options:@{} completionHandler:nil];
        } else {
            dispatch_async(dispatch_get_main_queue(), ^{
              UIApplication* app = UIApplication.sharedApplication;
              if (app.applicationState == UIApplicationStateActive) {
                  [app openURL:url options:@{} completionHandler:nil];
              }
            });
        }
        return std::monostate{};
    }

    /**
     * @brief Submits a validated URL through the target’s native open mechanism.
     * @param url Validated destination URL supplied by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenWebPageImpl(std::string_view url) const override {
        @autoreleasepool {
            NSString* address = AppleString(url);
            if (!address) {
                return Error{ErrorCode::INVALID_ARGUMENT, "Invalid UTF-8 URL"};
            }
            return OpenUrl([NSURL URLWithString:address]);
        }
    }

    // The native target supplies a stable identifier and a process-lifetime display name.
    const OperatingSystem  system_;
    const std::string_view name_;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_APPLE_MOBILE_BACKEND_H
