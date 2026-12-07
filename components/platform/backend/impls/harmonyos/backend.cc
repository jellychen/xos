/**
 * @file backend.cc
 * @brief Implements system information, memory, and storage on the HarmonyOS native target.
 */

#include "../../proc-memory.h"
#include "observation.h"

#include <array>
#include <cstdlib>
#include <dlfcn.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

namespace XOS::Platform {
namespace {

using Path = std::filesystem::path;

/**
 * @brief Maps documented directory statuses from Ability Kit and File Management.
 * @param status Native error code returned by the directory API.
 * @return The corresponding portable directory error.
 */
Error DirectoryFailure(int status) {
    switch (status) {
    case 801: return Internal::Unsupported();
    case 201:
    case 13900001:
        return {ErrorCode::PERMISSION_DENIED, "HarmonyOS denied access to the directory"};
    case 16000011: return Internal::Unavailable("The HarmonyOS application context is not ready");
    default:
        return {
            ErrorCode::SYSTEM_ERROR,
            "HarmonyOS directory lookup failed (" + std::to_string(status) + ")"};
    }
}

/**
 * @brief Validates an absolute path reported by a HarmonyOS provider.
 * @param text Borrowed path bytes.
 * @return Owned directory or an unavailable error.
 */
Result<Path> NativeDirectory(std::string_view text) {
    if (!text.empty() && text.find('\0') == text.npos) {
        Path path(text);
        if (path.is_absolute()) {
            return path;
        }
    }
    return Internal::Unavailable("HarmonyOS did not return an absolute directory path");
}

/**
 * @brief Reads an app context directory through a runtime-optional NDK entry point.
 * @param symbol Ability Runtime function that writes to the caller's path buffer.
 * @return Application directory or the provider error.
 */
Result<Path> ReadApplicationDirectory(const char* symbol) {
    const std::unique_ptr<void, decltype(&dlclose)> library(
        dlopen("libability_runtime.so", RTLD_NOW | RTLD_LOCAL), dlclose);
    using Read      = int (*)(char*, std::int32_t, std::int32_t*);
    const auto read = Internal::HarmonySymbol<Read>(library.get(), symbol);
    if (!read) {
        return Internal::Unsupported();
    }
    std::array<char, 4096> bytes{};
    std::int32_t           written = 0;
    const int status = read(bytes.data(), static_cast<std::int32_t>(bytes.size()), &written);
    if (status) {
        return DirectoryFailure(status);
    }
    if (written <= 0 || static_cast<std::size_t>(written) > bytes.size()) {
        return Internal::Unavailable("Invalid HarmonyOS application directory length");
    }
    std::string_view path(bytes.data(), static_cast<std::size_t>(written));
    if (path.back() == '\0') {
        path.remove_suffix(1);
    }
    return NativeDirectory(path);
}

/**
 * @brief Resolves a public user folder from File Management on supported devices.
 * @param symbol File Management function that allocates the returned path.
 * @return Directory path or a support or availability error.
 */
Result<Path> ReadUserDirectory(const char* symbol) {
    const std::unique_ptr<void, decltype(&dlclose)> library(
        dlopen("libohenvironment.so", RTLD_NOW | RTLD_LOCAL), dlclose);
    const auto read = Internal::HarmonySymbol<int (*)(char**)>(library.get(), symbol);
    if (!read) {
        return Internal::Unsupported();
    }
    char*                                             buffer = nullptr;
    const int status = read(&buffer);
    const std::unique_ptr<char, decltype(&std::free)> path(buffer, std::free);
    return status ? Result<Path>(DirectoryFailure(status)) : NativeDirectory(path ? path.get() : "");
}

/**
 * @brief Identifies whether the native HarmonyOS runtime is running on a wearable.
 * @return The HarmonyOS operating-system variant reported by the device API.
 */
OperatingSystem HarmonySystem() noexcept {
    static const auto system = [] {
        const auto library = dlopen("libdeviceinfo_ndk.z.so", RTLD_NOW | RTLD_LOCAL);
        const auto reader = Internal::HarmonySymbol<const char* (*)()>(library, "OH_GetDeviceType");
        const auto value  = reader ? reader() : nullptr;
        const auto type   = std::string_view(value ? value : "");
        const auto result = type == "wearable" || type == "liteWearable"
                                ? OperatingSystem::HARMONYOS_WEARABLE
                                : OperatingSystem::HARMONYOS;
        if (library) {
            dlclose(library);
        }
        return result;
    }();
    return system;
}

/**
 * @brief Reads version information from the runtime when its native symbol is available.
 * @return System version text returned by the runtime.
 */
std::string HarmonyVersion() {
    const auto library = dlopen("libdeviceinfo_ndk.z.so", RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        return {};
    }
    using Read          = const char* (*)();
    const auto  read    = reinterpret_cast<Read>(dlsym(library, "OH_GetOSFullName"));
    const auto  value   = read ? read() : nullptr;
    std::string version = value ? value : "";
    dlclose(library);
    return version;
}

class HarmonyBackend final : public Backend {
public:

    /**
     * @brief Identifies this implementation’s operating-system target.
     * @return Operating-system identifier for the selected adapter.
     */
    OperatingSystem System() const noexcept override {
        return HarmonySystem();
    }

    /**
     * @brief Resolves native app and user folders on the current HarmonyOS device.
     * @param directory Portable directory kind to resolve.
     * @return Absolute path or a portable access, availability or support error.
     */
    Result<Path> GetDirectory(Directory directory) const override {
        switch (directory) {
        case Directory::TEMPORARY: {
            auto temp = ReadApplicationDirectory("OH_AbilityRuntime_ApplicationContextGetTempDir");
            if (const auto* error = std::get_if<Error>(&temp);
                error && error->code_ == ErrorCode::UNSUPPORTED) {
                temp = ReadApplicationDirectory("OH_AbilityRuntime_ApplicationContextGetCacheDir");
                if (const auto* cacheError = std::get_if<Error>(&temp);
                    cacheError && cacheError->code_ == ErrorCode::UNSUPPORTED) {
                    return Backend::GetDirectory(directory);
                }
            }
            return temp;
        }
        case Directory::CACHE:
            return ReadApplicationDirectory("OH_AbilityRuntime_ApplicationContextGetCacheDir");
        case Directory::CONFIGURATION:
            return ReadApplicationDirectory(
                "OH_AbilityRuntime_ApplicationContextGetPreferencesDir");
        case Directory::HOME:
        case Directory::LOCAL_APP_DATA:
        case Directory::DATA:           {
            auto files =
                ReadApplicationDirectory("OH_AbilityRuntime_ApplicationContextGetFilesDir");
            if (auto* path = std::get_if<Path>(&files); path && directory != Directory::DATA) {
                // Ability Kit exposes the internal files child rather than a container getter.
                if (path->filename() != "files" || path->parent_path() == path->root_path()) {
                    return Internal::Unavailable(
                        "The HarmonyOS application data root is unavailable");
                }
                *path = path->parent_path();
            }
            return files;
        }
        case Directory::DOWNLOADS: return ReadUserDirectory("OH_Environment_GetUserDownloadDir");
        case Directory::DESKTOP:   return ReadUserDirectory("OH_Environment_GetUserDesktopDir");
        case Directory::DOCUMENTS: return ReadUserDirectory("OH_Environment_GetUserDocumentDir");
        default:                   return Internal::Unsupported();
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param capability Operation or permission to query.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO: return Availability::AVAILABLE;
        case Capability::MEMORY_INFO:
            return std::holds_alternative<MemoryInfo>(GetMemoryInfo()) ? Availability::AVAILABLE
                                                                       : Availability::UNAVAILABLE;
        default: return Backend::Query(capability);
        }
    }

    /**
     * @brief Reads the operating-system and processor snapshot from the target.
     * @return System information or an error obtaining it.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        struct utsname kernel{};
        if (uname(&kernel) != 0) {
            return Internal::FileError({errno, std::generic_category()});
        }
        const auto cores = sysconf(_SC_NPROCESSORS_ONLN);
        SystemInfo info{
            System() == OperatingSystem::HARMONYOS_WEARABLE ? "HarmonyOS Wearable" : "HarmonyOS",
            HarmonyVersion(),
            kernel.machine,
            std::nullopt,
            cores > 0 ? static_cast<unsigned int>(cores) : 0,
            std::nullopt};
#ifdef CLOCK_BOOTTIME
        struct timespec uptime{};
        if (clock_gettime(CLOCK_BOOTTIME, &uptime) == 0) {
            info.uptime_ = std::chrono::seconds(uptime.tv_sec);
        }
#endif
        return info;
    }

    /**
     * @brief Reports the physical memory information available on this target.
     * @return Physical memory information or an error obtaining it.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        auto result = Internal::ProcMemoryInfo();
        if (auto* error = std::get_if<Error>(&result)) {
            return Internal::PosixMemoryCapacity(std::move(*error));
        }
        return result;
    }
};

}  // namespace

/**
 * @brief Creates an independent adapter for the current operating system.
 * @return The caller-owned backend.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions) {
    return std::make_unique<HarmonyBackend>();
}

}  // namespace XOS::Platform
