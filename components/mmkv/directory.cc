/**
 * @file directory.cc
 * @brief Locates persistent settings directories on Windows and POSIX systems.
 */

#include "directory.h"

#include <cstdlib>

#if defined(_WIN32)
#include <memory>
#include <string>

#include <windows.h>
#include <shlobj.h>
#elif defined(__OHOS__)
#include <array>
#include <cstdint>
#include <memory>

#include <dlfcn.h>
#endif

namespace XOS::MMKV::Detail {

/**
 * @brief Resolve an application-specific data directory without using the working directory.
 * @return An absolute path or an empty path when explicit initialization is required.
 * @throws std::filesystem::filesystem_error If the executable link cannot be read.
 */
std::filesystem::path DefaultDirectory() {
#if defined(_WIN32)
    /*
     * The shell owns the allocation protocol for redirected user profiles.
     */
    PWSTR path = nullptr;
    const auto result = SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> base(path, CoTaskMemFree);
    if (FAILED(result) || !base || !*base) {
        return {};
    }

    /*
     * Use the Unicode executable stem, with room for extended Windows paths.
     */
    std::wstring executable(32768, L'\0');
    const auto   length = GetModuleFileNameW(nullptr, executable.data(), executable.size());
    if (!length || length >= executable.size()) {
        return {};
    }
    executable.resize(length);
    const auto name = std::filesystem::path(executable).stem();
    if (name.empty() || name == L"." || name == L"..") {
        return {};
    }
    return std::filesystem::path(base.get()) / name / L"mmkv";
#elif defined(__OHOS__)
    /*
     * Older Ability Kit runtimes need the host to supply context.filesDir explicitly.
     */
    const std::unique_ptr<void, decltype(&dlclose)> library(
        dlopen("libability_runtime.so", RTLD_NOW | RTLD_LOCAL), dlclose);
    if (!library) {
        return {};
    }
    using ReadFiles = int (*)(char*, std::int32_t, std::int32_t*);
    const auto read = reinterpret_cast<ReadFiles>(
        dlsym(library.get(), "OH_AbilityRuntime_ApplicationContextGetFilesDir"));
    std::array<char, 4096> bytes{};
    std::int32_t           written = 0;
    if (!read || read(bytes.data(), bytes.size(), &written) != 0 || written <= 0 ||
        static_cast<std::size_t>(written) > bytes.size()) {
        return {};
    }

    /*
     * Some runtimes include the trailing null in the reported length.
     */
    const auto size = static_cast<std::size_t>(written);
    return std::filesystem::path(bytes.data(), bytes.data() + size - (bytes[size - 1] == '\0')) /
           "mmkv";
#elif defined(__ANDROID__)
    /*
     * Native code has no application Context. Never guess a user or package from /proc.
     */
    return {};
#else
    /*
     * XDG ignores relative values. A relative HOME cannot safely identify a user profile.
     */
    std::filesystem::path base;
    if (const char* data = std::getenv("XDG_DATA_HOME")) {
        base = data;
    }
    if (!base.is_absolute()) {
        const char* home = std::getenv("HOME");
        if (!home || home[0] != '/') {
            return {};
        }
        base = std::filesystem::path(home) / ".local/share";
    }

    /*
     * Resolve the executable rather than argv[0], which may be a shell alias.
     */
#if defined(__linux__)
    const auto name = std::filesystem::read_symlink("/proc/self/exe").filename();
#else
    const char* program = getprogname();
    const auto  name    = std::filesystem::path(program ? program : "").filename();
#endif
    if (name.empty() || name == "." || name == "..") {
        return {};
    }
    return base / name / "mmkv";
#endif
}

}  // namespace XOS::MMKV::Detail
