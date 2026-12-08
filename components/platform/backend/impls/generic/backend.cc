/**
 * @file backend.cc
 * @brief Provides portable capabilities and optional POSIX system information.
 */

#include "posix-directories.h"
#include "../../backend-internal.h"

#include <utility>

#if defined(__wasi__) || defined(__EMSCRIPTEN__)
#include <cstdlib>
#endif

#if !defined(__wasi__) && !defined(__EMSCRIPTEN__) && __has_include(<sys/utsname.h>)
#define NXR_PLATFORM_GENERIC_UNAME 1
#include <sys/utsname.h>
#include <unistd.h>

#if defined(__NetBSD__)
#include <sys/sysctl.h>
#endif

#include <cerrno>
#include <limits>
#include <thread>
#endif

namespace XOS::Platform {
namespace {

#if defined(__wasi__) || defined(__EMSCRIPTEN__)
/**
 * @brief Resolves a home inside the guest filesystem.
 * @return Visible guest home or an error when the runtime did not expose it.
 */
Result<std::filesystem::path> GuestHome() {
    if (const auto* home = std::getenv("HOME"); home && *home) {
        return Internal::CheckGuestDirectory(home);
    }
#if defined(__EMSCRIPTEN__)
    // Emscripten creates this directory when it initializes its default filesystem.
    return Internal::CheckGuestDirectory("/home/web_user");
#else
    return Internal::Unavailable("The WASI host has not configured HOME");
#endif
}

/**
 * @brief Resolves a sandboxed application directory without creating it.
 * @param directory Directory kind requested by the application.
 * @param appId Validated before adding a scoped application path component.
 * @return A path within a host-exposed base, or a support or access error.
 */
Result<std::filesystem::path> ResolveGuestDirectory(Directory directory, std::string_view appId) {
    const char* variable = nullptr;
    const char* relative = nullptr;
    switch (directory) {
    case Directory::HOME: return GuestHome();
    case Directory::DATA:
    case Directory::LOCAL_APP_DATA:
        variable = "XDG_DATA_HOME";
        relative = ".local/share";
        break;
    case Directory::CONFIGURATION:
        variable = "XDG_CONFIG_HOME";
        relative = ".config";
        break;
    case Directory::CACHE:
        variable = "XDG_CACHE_HOME";
        relative = ".cache";
        break;
    case Directory::STATE:
        variable = "XDG_STATE_HOME";
        relative = ".local/state";
        break;
    default: return Internal::Unsupported();
    }
    const bool appScoped = directory != Directory::LOCAL_APP_DATA;
    if (appScoped && !Internal::ValidApplicationId(appId)) {
        return Internal::Unavailable("A valid application ID is required");
    }

    const char* configured = std::getenv(variable);
    const bool  hasBase    = configured && *configured;
    auto        result     = hasBase ? Internal::CheckGuestDirectory(configured) : GuestHome();
    if (auto* path = std::get_if<std::filesystem::path>(&result)) {
        // The host exposes the base. Application subdirectories can be created by the caller.
        if (!hasBase) {
            *path /= relative;
        }
        if (appScoped) {
            *path /= appId;
        }
    }
    return result;
}
#endif

#if defined(NXR_PLATFORM_GENERIC_UNAME)
/**
 * @brief Maps POSIX kernel names to operating systems reported by the fallback backend.
 * @param name Kernel name returned by uname.
 * @return A recognized system or the unknown sentinel.
 */
OperatingSystem IdentifyKernel(std::string_view name) noexcept {
    // Preserve the system snapshot even when the reported kernel has no portable identifier.
    constexpr std::pair<std::string_view, OperatingSystem> kKernels[] = {
        {    "Linux",         OperatingSystem::LINUX},
        {  "FreeBSD",       OperatingSystem::FREEBSD},
        {  "OpenBSD",       OperatingSystem::OPENBSD},
        {   "NetBSD",        OperatingSystem::NETBSD},
        {"DragonFly", OperatingSystem::DRAGONFLY_BSD},
        {    "SunOS",         OperatingSystem::SUNOS},
        {      "AIX",           OperatingSystem::AIX},
        {    "Haiku",         OperatingSystem::HAIKU},
        {      "QNX",           OperatingSystem::QNX},
    };
    for (const auto& [kernel, system] : kKernels) {
        if (name == kernel) {
            return system;
        }
    }
    return OperatingSystem::UNKNOWN;
}

/**
 * @brief Returns the CPU architecture reported by the operating system.
 * @param kernel Snapshot filled by uname.
 * @return The processor architecture, or the machine field when no finer distinction is available.
 */
std::string Architecture(const utsname& kernel) {
#if defined(__NetBSD__)
    // NetBSD's uname machine field can be a hardware family such as evbarm.
    char        architecture[sizeof(kernel.machine)]{};
    std::size_t size = sizeof(architecture);
    if (sysctlbyname("hw.machine_arch", architecture, &size, nullptr, 0) == 0 && size > 1 &&
        size <= sizeof(architecture) && architecture[size - 1] == '\0') {
        return std::string(architecture, size - 1);
    }
#endif
    return kernel.machine;
}
#endif

/**
 * @brief Uses the standard backend defaults and reports native identity where available.
 */
class GenericBackend final : public Backend {
public:

    /**
     * @brief Stores the application identity used for Unix application directories.
     * @param options Configuration supplied by the caller.
     */
    explicit GenericBackend(BackendOptions options) : options_(std::move(options)) {
    }

    /**
     * @brief Resolves a portable temporary directory or an available Unix directory.
     * @param directory Directory kind to resolve.
     * @return Absolute directory or a support or availability error.
     */
    Result<std::filesystem::path> GetDirectory(Directory directory) const override {
        if (directory == Directory::TEMPORARY) {
            return Backend::GetDirectory(directory);
        }
#if defined(__wasi__) || defined(__EMSCRIPTEN__)
        return ResolveGuestDirectory(directory, options_.application_id_);
#else
        return Internal::ResolvePosixDirectory(directory, options_.application_id_);
#endif
    }

    /**
     * @brief Reports the WebAssembly runtime or a recognized POSIX kernel.
     * @return The system identifier, or the unknown sentinel.
     */
    OperatingSystem System() const noexcept override {
#if defined(__EMSCRIPTEN__)
        return OperatingSystem::EMSCRIPTEN_RUNTIME;
#elif defined(__wasi__)
        return OperatingSystem::WASI;
#elif defined(NXR_PLATFORM_GENERIC_UNAME)
        struct utsname kernel{};
        return uname(&kernel) == 0 ? IdentifyKernel(kernel.sysname) : OperatingSystem::UNKNOWN;
#else
        return OperatingSystem::UNKNOWN;
#endif
    }

#if defined(NXR_PLATFORM_GENERIC_UNAME)
    /**
     * @brief Advertises the POSIX system snapshot alongside portable capabilities.
     * @param capability System operation to inspect.
     * @return Current availability of the operation.
     */
    Availability Query(Capability capability) const override {
        if (capability == Capability::SYSTEM_INFO) {
            return Availability::AVAILABLE;
        }
#if defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
        if (capability == Capability::MEMORY_INFO) {
            const auto  result = GetMemoryInfo();
            const auto* error  = std::get_if<Error>(&result);
            return error ? Internal::ErrorAvailability(*error) : Availability::AVAILABLE;
        }
#endif
        return Backend::Query(capability);
    }

    /**
     * @brief Reads basic system information through uname and the C++ runtime.
     * @return Kernel name, release, architecture and logical processor count, or a native error.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        struct utsname kernel{};
        if (uname(&kernel) != 0) {
            return Internal::FileError({errno, std::generic_category()});
        }
        return SystemInfo{
            .name_              = kernel.sysname,
            .version_           = kernel.release,
            .architecture_      = Architecture(kernel),
            .logical_cpu_count_ = std::thread::hardware_concurrency()};
    }

#if defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
    /**
     * @brief Computes the physical memory capacity from the OS page count and page size.
     * @return Total physical memory in bytes or an error when the OS cannot provide it.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        const long pages    = sysconf(_SC_PHYS_PAGES);
        const long pageSize = sysconf(_SC_PAGESIZE);
        if (pages <= 0 || pageSize <= 0) {
            return Internal::Unavailable("Physical memory sizing is unavailable");
        }
        const auto count = static_cast<std::uint64_t>(pages);
        const auto bytes = static_cast<std::uint64_t>(pageSize);
        if (count > std::numeric_limits<std::uint64_t>::max() / bytes) {
            return Error{
                ErrorCode::SYSTEM_ERROR, "Physical memory size exceeds the supported range"};
        }
        return MemoryInfo{.total_bytes_ = count * bytes, .page_size_bytes_ = bytes};
    }
#endif
#endif
private:

    /**
     * @brief Application identity and configuration.
     */
    BackendOptions options_;
};

}  // namespace

/**
 * @brief Creates an independent fallback adapter for the current operating system.
 * @param options Application configuration used by the backend.
 * @return The caller-owned backend.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions options) {
    return std::make_unique<GenericBackend>(std::move(options));
}

}  // namespace XOS::Platform
