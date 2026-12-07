/**
 * @file system-preferences.mm
 * @brief Reads Apple product information, preferred language and desktop appearance.
 */

#include "../system-preferences.h"
#include "../detail/result.h"

#include <TargetConditionals.h>

#import <Foundation/Foundation.h>
#ifdef NXR_OS_HAS_UIKIT_THEME
#import <UIKit/UIKit.h>
#endif

namespace XOS::OS::Detail {
namespace {

#if TARGET_OS_OSX
/**
 * @brief Fetch a global user preference from the current preference domain.
 * @param key Global preference identifier.
 * @return Owned Core Foundation value or null.
 */
CFPropertyListRef CopyGlobalPreference(CFStringRef key) {
    CFPreferencesSynchronize(
        kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    return CFPreferencesCopyValue(
        key, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
}
#endif

}  // namespace

/**
 * @brief Identify the running Apple system from the SDK target.
 * @return Apple product family name.
 */
Result<std::string> ReadSystemName() {
    using Return = Result<std::string>;
#if TARGET_OS_OSX
    return Return::Success("macOS");
#elif TARGET_OS_TV
    return Return::Success("tvOS");
#elif TARGET_OS_WATCH
    return Return::Success("watchOS");
#elif TARGET_OS_VISION
    return Return::Success("visionOS");
#else
    return Return::Success("iOS");
#endif
}

/**
 * @brief Read the numeric release reported by Foundation.
 * @return Product version in major.minor.patch form.
 */
Result<std::string> ReadSystemVersion() {
    @autoreleasepool {
        const auto version = NSProcessInfo.processInfo.operatingSystemVersion;
        return Result<std::string>::Success(
            std::to_string(version.majorVersion) + "." + std::to_string(version.minorVersion) +
            "." + std::to_string(version.patchVersion));
    }
}

/**
 * @brief Read the user's primary language using the current global or application settings.
 * @return Language tag or an unsupported error.
 */
Result<std::string> ReadSystemLanguage() {
    @autoreleasepool {
#if TARGET_OS_OSX
        // Read the current value so changes remain visible in long-running command-line clients.
        const auto value = CopyGlobalPreference(CFSTR("AppleLanguages"));
        if (value) {
            std::string language;
            if (CFGetTypeID(value) == CFArrayGetTypeID()) {
                const auto languages = static_cast<CFArrayRef>(value);
                if (CFArrayGetCount(languages) > 0) {
                    id first = (__bridge id)CFArrayGetValueAtIndex(languages, 0);
                    if ([first isKindOfClass:NSString.class]) {
                        const auto* utf8 = [(NSString*)first UTF8String];
                        if (utf8) {
                            language = utf8;
                        }
                    }
                }
            }
            CFRelease(value);
            if (!language.empty()) {
                return Result<std::string>::Success(std::move(language));
            }
        }
#endif
        const auto* language = NSLocale.preferredLanguages.firstObject.UTF8String;
        return language && *language ? Result<std::string>::Success(language)
                                     : Unsupported<std::string>();
    }
}

/**
 * @brief Read the desktop's current appearance or leave appearance to the mobile host.
 * @return The explicit desktop theme or an unsupported error.
 */
Result<SystemTheme> ReadSystemTheme() {
#if TARGET_OS_OSX
    const auto value = CopyGlobalPreference(CFSTR("AppleInterfaceStyle"));
    // macOS leaves this preference unset for its standard light appearance.
    if (!value) {
        return Result<SystemTheme>::Success(SystemTheme::LIGHT);
    }
    const bool dark  = CFEqual(value, CFSTR("Dark"));
    const bool light = CFEqual(value, CFSTR("Light"));
    CFRelease(value);
    return light || dark
               ? Result<SystemTheme>::Success(dark ? SystemTheme::DARK : SystemTheme::LIGHT)
               : Unsupported<SystemTheme>();
#elif defined(NXR_OS_HAS_UIKIT_THEME)
    // UIKit only guarantees the current trait environment within the active UI context.
    @autoreleasepool {
        if (NSThread.isMainThread) {
            if (@available(iOS 12.0, tvOS 10.0, visionOS 1.0, *)) {
                switch (UITraitCollection.currentTraitCollection.userInterfaceStyle) {
                case UIUserInterfaceStyleLight:
                    return Result<SystemTheme>::Success(SystemTheme::LIGHT);
                case UIUserInterfaceStyleDark:
                    return Result<SystemTheme>::Success(SystemTheme::DARK);
                default: break;
                }
            }
        }
    }
    return Unsupported<SystemTheme>();
#else
    return Unsupported<SystemTheme>();
#endif
}

}  // namespace XOS::OS::Detail
