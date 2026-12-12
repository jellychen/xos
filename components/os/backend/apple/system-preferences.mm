/**
 * @file system-preferences.mm
 * @brief Reads Apple product information, preferred language and native appearance.
 */

#include "../system-preferences.h"
#include "../detail/result.h"

#include <TargetConditionals.h>

#if TARGET_OS_IOS
#include "../../environment.h"

#include <sys/utsname.h>
#endif

#import <Foundation/Foundation.h>
#ifdef NXR_OS_HAS_UIKIT_THEME
#import <UIKit/UIKit.h>
#endif

namespace XOS::OS::Detail {
namespace {

#if TARGET_OS_IOS
/**
 * @brief Identify iPads without calling main-thread-only UIKit from a native worker.
 * @return True for an iPad running iPadOS, including a simulated iPad.
 */
bool IsIPadOS() {
    if (@available(iOS 13.0, *)) {
#if TARGET_OS_SIMULATOR
        const auto model = GetEnv("SIMULATOR_MODEL_IDENTIFIER");
        return model && model.GetValue() && model.GetValue()->starts_with("iPad");
#else
        utsname device{};
        return uname(&device) == 0 && std::string_view(device.machine).starts_with("iPad");
#endif
    }
    return false;
}
#elif TARGET_OS_OSX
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
#elif TARGET_OS_IOS
    static const bool isTablet = IsIPadOS();
    return Return::Success(isTablet ? "iPadOS" : "iOS");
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
 * @brief Read the desktop appearance or the system appearance of the main display.
 * @return An explicit theme or an unsupported error outside a valid UI context.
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
    @autoreleasepool {
        if (NSThread.isMainThread) {
            if (@available(iOS 12.0, tvOS 10.0, visionOS 1.0, *)) {
#if TARGET_OS_VISION
                /* A visionOS window supplies its own traits without a global screen. */
                const auto style = UITraitCollection.currentTraitCollection.userInterfaceStyle;
#else
                /* Timer callbacks run outside a view's thread-local trait environment. */
                const auto style = UIScreen.mainScreen.traitCollection.userInterfaceStyle;
#endif
                switch (style) {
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
