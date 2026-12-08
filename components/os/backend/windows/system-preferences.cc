/**
 * @file system-preferences.cc
 * @brief Reads the Windows version, display language and shell appearance.
 */

#include "../system-preferences.h"
#include "../detail/result.h"

#include "common/path/detail.h"

#include <algorithm>
#include <vector>

#include <windows.h>

namespace XOS::OS::Detail {

/**
 * @brief Identify the Windows system family.
 * @return Windows product family name.
 */
Result<std::string> ReadSystemName() {
    return Result<std::string>::Success("Windows");
}

/**
 * @brief Query the running Windows build independently of application manifest settings.
 * @return Major, minor and build number, or an error.
 */
Result<std::string> ReadSystemVersion() {
    using Return       = Result<std::string>;
    using QueryVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    const auto query   = reinterpret_cast<QueryVersion>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    if (!query) {
        return Unsupported<std::string>();
    }
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    if (query(&version) != 0) {
        return Return::Failure(std::make_error_code(std::errc::io_error));
    }
    return Return::Success(
        std::to_string(version.dwMajorVersion) + "." + std::to_string(version.dwMinorVersion) +
        "." + std::to_string(version.dwBuildNumber));
}

/**
 * @brief Read the first language in the current user's UI preference list.
 * @return Language tag or a Win32 error.
 */
Result<std::string> ReadSystemLanguage() {
    using Return = Result<std::string>;
    ULONG count  = 0;
    ULONG length = 0;
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &length)) {
        return Return::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
    }
    std::vector<wchar_t> languages(length);
    for (;;) {
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, languages.data(), &length)) {
            const auto end = std::ranges::find(languages, L'\0');
            return end == languages.begin() ? Unsupported<std::string>()
                                            : Return::Success(std::string(languages.begin(), end));
        }
        const auto error = GetLastError();
        if (error != ERROR_INSUFFICIENT_BUFFER || length <= languages.size()) {
            return Return::Failure(XOS::Common::Path::Detail::WinError(error));
        }
        // The preference list can change between the length query and the read.
        languages.resize(length);
    }
}

/**
 * @brief Read the current user's Windows personalization setting.
 * @return The system theme, or an error when the setting is unavailable.
 */
Result<SystemTheme> ReadSystemTheme() {
    using Return = Result<SystemTheme>;
    constexpr wchar_t kPath[] =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    DWORD      value  = 0;
    DWORD      length = sizeof(value);
    const auto status = RegGetValueW(
        HKEY_CURRENT_USER,
        kPath,
        L"SystemUsesLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &length);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        return Unsupported<SystemTheme>();
    }
    if (status != ERROR_SUCCESS) {
        return Return::Failure(XOS::Common::Path::Detail::WinError(status));
    }
    if (value > 1) {
        return Unsupported<SystemTheme>();
    }
    return Return::Success(value == 0 ? SystemTheme::DARK : SystemTheme::LIGHT);
}

}  // namespace XOS::OS::Detail
