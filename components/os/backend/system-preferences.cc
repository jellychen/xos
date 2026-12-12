/**
 * @file system-preferences.cc
 * @brief Implements system identification and locale for POSIX and restricted runtimes.
 */

#include "system-preferences.h"

#include "detail/environment.h"
#include "detail/result.h"
#include "../identity.h"
#include "../system.h"

#include <algorithm>
#include <array>
#include <fstream>

#if defined(__ANDROID__)
#include <sys/system_properties.h>
#elif defined(__OHOS__)
#include <dlfcn.h>
#endif

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace XOS::OS::Detail {
namespace {

#if defined(__OHOS__)
/**
 * @brief Query the public OpenHarmony device information library when it is available.
 * @param symbol Name of a device information function returning immutable text.
 * @return Borrowed text or null when the SDK function is unavailable.
 */
const char* ReadHarmonyDeviceInfo(const char* symbol) {
    // Keep the library loaded for the lifetime of the strings returned by it.
    static auto* library = dlopen("libdeviceinfo_ndk.z.so", RTLD_LAZY | RTLD_LOCAL);
    using Query          = const char* (*)();
    const auto query     = library ? reinterpret_cast<Query>(dlsym(library, symbol)) : nullptr;
    return query ? query() : nullptr;
}
#endif

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__) && defined(NXR_OS_HAS_POSIX)
/**
 * @brief Read an os-release assignment without evaluating shell syntax.
 * @param key Assignment name including the equal sign.
 * @return The decoded field, or an empty string if unavailable.
 */
std::string ReadReleaseField(std::string_view key) {
    std::ifstream release("/etc/os-release");
    if (!release) {
        release.open("/usr/lib/os-release");
    }
    std::string value;
    std::string line;
    while (std::getline(release, line)) {
        if (!line.starts_with(key)) {
            continue;
        }
        std::string_view field(line);
        field.remove_prefix(key.size());
        // Keep the final assignment if a vendor file repeats a key.
        value.clear();
        if (field.size() >= 2 && field.front() == field.back() &&
            (field.front() == '\'' || field.front() == '"')) {
            const bool doubleQuoted = field.front() == '"';
            field.remove_prefix(1);
            field.remove_suffix(1);
            for (std::size_t index = 0; index < field.size(); ++index) {
                // Double quotes permit shell escapes for these four literal characters.
                if (doubleQuoted && field[index] == '\\' && index + 1 < field.size() &&
                    std::string_view("\\\"$`").find(field[index + 1]) != std::string_view::npos) {
                    ++index;
                }
                value.push_back(field[index]);
            }
        } else {
            value.assign(field);
        }
    }
    return value;
}
#endif

/**
 * @brief Convert a locale spelling to a language tag without changing the process locale.
 * @param locale Locale name, possibly followed by codeset and modifier.
 * @return Language tag or an empty string for a neutral or invalid locale.
 */
std::string LanguageTag(std::string_view locale) {
    locale = locale.substr(0, locale.find_first_of(".@"));
    if (locale.empty() || locale == "C" || locale == "POSIX") {
        return {};
    }
    if (!std::ranges::all_of(locale, [](char unit) {
            return (unit >= 'A' && unit <= 'Z') || (unit >= 'a' && unit <= 'z') ||
                   (unit >= '0' && unit <= '9') || unit == '_' || unit == '-';
        })) {
        return {};
    }
    std::string tag(locale);
    std::ranges::replace(tag, '_', '-');
    if (tag.front() == '-' || tag.back() == '-' || tag.find("--") != tag.npos) {
        return {};
    }
    return tag;
}

#if defined(__EMSCRIPTEN__)
/**
 * @brief Copy the browser's ASCII language tag into a caller-owned buffer.
 * @param output Borrowed destination in WebAssembly linear memory.
 * @param capacity Number of bytes available for the tag.
 * @return Tag length, or zero when the runtime has no browser language.
 */
EM_JS(int, ReadBrowserLanguage, (char* output, int capacity), {
    const language = globalThis.navigator && globalThis.navigator.language;
    const length   = language ? language.length : 0;
    if (length <= capacity) {
        const start = Number(output);
        for (let index = 0; index < length; ++index) {
            HEAPU8[start + index] = language.charCodeAt(index);
        }
    }
    return length;
});

/**
 * @brief Read the browser's explicit light or dark media preference.
 * @return 1 for dark, 0 for light, or -1 without a browser appearance provider.
 */
EM_JS(int, ReadBrowserTheme, (), {
    if (typeof globalThis.matchMedia == 'function') {
        if (globalThis.matchMedia('(prefers-color-scheme: dark)').matches) {
            return 1;
        }
        if (globalThis.matchMedia('(prefers-color-scheme: light)').matches) {
            return 0;
        }
    }
    return -1;
});
#endif

}  // namespace

/**
 * @brief Read the native product name available to this runtime.
 * @return Product name or an unsupported error.
 */
Result<std::string> ReadSystemName() {
    using Return = Result<std::string>;
#if defined(__ANDROID__) && defined(NXR_OS_HAS_POSIX)
    return Return::Success(IsAndroidWatch() ? "Wear OS" : "Android");
#elif defined(__OHOS__) && defined(NXR_OS_HAS_POSIX)
    if (const auto* name = ReadHarmonyDeviceInfo("OH_GetDistributionOSName"); name && *name) {
        return Return::Success(name);
    }
    return Return::Success("OpenHarmony");
#elif defined(__linux__) && defined(NXR_OS_HAS_POSIX)
    auto name = ReadReleaseField("NAME=");
    return Return::Success(name.empty() ? std::string("Linux") : std::move(name));
#elif defined(NXR_OS_HAS_POSIX)
    auto platform = Uname();
    return platform ? Return::Success(std::move(platform).GetValue().system_)
                    : Return::Failure(platform.GetError());
#elif defined(__EMSCRIPTEN__)
    return Return::Success("Emscripten");
#elif defined(__wasi__)
    return Return::Success("WASI");
#else
    return Unsupported<std::string>();
#endif
}

/**
 * @brief Read the product release or fall back to the running kernel's release.
 * @return Owned release identifier or an error.
 */
Result<std::string> ReadSystemVersion() {
    using Return = Result<std::string>;
#ifdef NXR_OS_HAS_POSIX
#if defined(__ANDROID__)
    char version[PROP_VALUE_MAX]{};
    if (__system_property_get("ro.build.version.release", version) > 0) {
        return Return::Success(version);
    }
#elif defined(__OHOS__)
    if (const auto* version = ReadHarmonyDeviceInfo("OH_GetDistributionOSVersion");
        version && *version) {
        return Return::Success(version);
    }
#elif defined(__linux__) && !defined(__OHOS__)
    auto version = ReadReleaseField("VERSION_ID=");
    if (!version.empty()) {
        return Return::Success(std::move(version));
    }
#endif
    auto platform = Uname();
    return platform ? Return::Success(std::move(platform).GetValue().release_)
                    : Return::Failure(platform.GetError());
#else
    return Unsupported<std::string>();
#endif
}

/**
 * @brief Read the native display language or resolve the environment's message locale.
 * @return Language tag or an unsupported error.
 */
Result<std::string> ReadSystemLanguage() {
    using Return = Result<std::string>;
#if defined(__ANDROID__) && defined(NXR_OS_HAS_POSIX)
    auto language = ReadAndroidLanguage();
    if (language || !IsUnsupported(language.GetError())) {
        return language;
    }
#elif defined(__EMSCRIPTEN__)
    std::array<char, 64> local{};
    const auto           length = ReadBrowserLanguage(local.data(), static_cast<int>(local.size()));
    if (length > 0) {
        if (static_cast<std::size_t>(length) <= local.size()) {
            return Return::Success(std::string(local.data(), static_cast<std::size_t>(length)));
        }
        std::string language(static_cast<std::size_t>(length), '\0');
        for (;;) {
            const auto count =
                ReadBrowserLanguage(language.data(), static_cast<int>(language.size()));
            if (count <= 0) {
                break;
            }
            const bool fits = static_cast<std::size_t>(count) <= language.size();
            language.resize(static_cast<std::size_t>(count));
            if (fits) {
                return Return::Success(std::move(language));
            }
        }
    }
#endif
    constexpr std::array<std::string_view, 3> names{"LC_ALL", "LC_MESSAGES", "LANG"};
    std::string                               locale;
    std::optional<std::string>                preferences;
    {
        // Capture only the message locale variables under the existing environment lock.
#ifdef NXR_OS_HAS_ENVIRONMENT_MUTEX
        const std::scoped_lock lock(EnvironmentMutex());
#endif
        for (const auto name : names) {
            auto value = ReadEnv(name);
            if (!value) {
                return Return::Failure(value.GetError());
            }
            if (value.GetValue() && !value.GetValue()->empty()) {
                locale = std::move(*value.GetValue());
                break;
            }
        }
        const std::string_view spelling(locale);
        const auto             base = spelling.substr(0, spelling.find_first_of(".@"));
        if (base == "C" || base == "POSIX") {
            return Unsupported<std::string>();
        }
        auto value = ReadEnv("LANGUAGE");
        if (!value) {
            return Return::Failure(value.GetError());
        }
        preferences = std::move(value).GetValue();
    }
    if (preferences) {
        // The message language list takes precedence outside the neutral POSIX locale.
        std::string_view remaining(*preferences);
        while (!remaining.empty()) {
            const auto separator = remaining.find(':');
            auto       language  = LanguageTag(remaining.substr(0, separator));
            if (!language.empty()) {
                return Return::Success(std::move(language));
            }
            if (separator == remaining.npos) {
                break;
            }
            remaining.remove_prefix(separator + 1);
        }
    }
    auto baseline = LanguageTag(locale);
    return baseline.empty() ? Unsupported<std::string>() : Return::Success(std::move(baseline));
}

/**
 * @brief Query the display preference exposed by the native platform or browser.
 * @return Light, dark, or an unavailable preference.
 */
Result<SystemTheme> ReadSystemTheme() {
#if defined(__ANDROID__) && defined(NXR_OS_HAS_POSIX)
    return ReadAndroidTheme();
#elif defined(NXR_OS_HAS_DESKTOP_PORTAL)
    return ReadDesktopPortalTheme();
#elif defined(__EMSCRIPTEN__)
    const auto theme = ReadBrowserTheme();
    if (theme >= 0) {
        return Result<SystemTheme>::Success(theme == 1 ? SystemTheme::DARK : SystemTheme::LIGHT);
    }
#endif
    return Unsupported<SystemTheme>();
}

}  // namespace XOS::OS::Detail

#if defined(__ANDROID__) && !defined(NXR_OS_HAS_POSIX)
/**
 * @brief The generic backend uses host updates without accessing a Java VM.
 */
void XOS::OS::SetAndroidJavaVM(JavaVM*) noexcept {
}
#endif
