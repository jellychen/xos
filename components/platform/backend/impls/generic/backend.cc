/**
 * @file backend.cc
 * @brief Provides portable capabilities and optional POSIX system information.
 */

#include "kernel.h"
#include "posix-directories.h"
#include "../../backend-internal.h"

#if defined(NXR_PLATFORM_HAIKU)
#include "../haiku/directories.h"
#endif

#include <utility>

#if defined(__wasi__) || defined(__EMSCRIPTEN__)
#include <cstdlib>
#endif

#if !defined(NXR_PLATFORM_GENERIC_ONLY) && !defined(__wasi__) && !defined(__EMSCRIPTEN__) && \
    __has_include(<sys/utsname.h>) && __has_include(<unistd.h>)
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
        /*
         * Only append relative constants and a validated application ID. Minimal WASI C++
         * libraries may support owning a path but omit the out-of-line path parser.
         */
        const auto append = [path](std::string_view component) {
            if (!path->native().ends_with('/')) {
                *path += '/';
            }
            *path += component;
        };
        if (!hasBase) {
            append(relative);
        }
        if (appScoped) {
            append(appId);
        }
    }
    return result;
}
#endif

#if defined(NXR_PLATFORM_GENERIC_UNAME)
/**
 * @brief Returns the CPU architecture reported by the operating system.
 * @param kernel Snapshot filled by uname.
 * @return The processor architecture, or the machine field when no finer distinction is available.
 */
std::string Architecture([[maybe_unused]] const utsname& kernel) {
#if defined(_AIX)
    /*
     * On AIX the machine field identifies a particular machine, not its CPU architecture.
     */
#if defined(__64BIT__) || defined(__powerpc64__)
    return "powerpc64";
#else
    return "powerpc";
#endif
#else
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
#endif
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
#if defined(NXR_PLATFORM_HAIKU)
        if (directory == Directory::DESKTOP) {
            return Internal::TrackerDesktop();
        }
#endif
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
     * @brief Reports the target runtime independently of the host used to build this library.
     * @return A specific runtime identifier or the portable fallback.
     */
    OperatingSystem System() const noexcept override {
#if defined(__EMSCRIPTEN__)
        return OperatingSystem::EMSCRIPTEN_RUNTIME;
#elif defined(__wasi__)
        return OperatingSystem::WASI;
#elif defined(NXR_PLATFORM_GENERIC_ONLY)
        return OperatingSystem::GENERIC;
#elif defined(__CYGWIN__)
        return OperatingSystem::CYGWIN_OS;
#elif defined(__DragonFly__)
        return OperatingSystem::DRAGONFLY_BSD;
#elif defined(__FreeBSD__)
        return OperatingSystem::FREEBSD;
#elif defined(__NetBSD__)
        return OperatingSystem::NETBSD;
#elif defined(__OpenBSD__)
        return OperatingSystem::OPENBSD;
#elif defined(__sun)
        return OperatingSystem::SOLARIS;
#elif defined(_AIX)
        return OperatingSystem::AIX;
#elif defined(__HAIKU__)
        return OperatingSystem::HAIKU;
#else
#if defined(NXR_PLATFORM_GENERIC_UNAME)
        /*
         * Some toolchains only identify the BSD family. Consult the running kernel once,
         * without retaining the mutable hostname or other fields of the system snapshot.
         */
        static const auto system = [] {
            struct utsname kernel{};
            return uname(&kernel) >= 0 ? Internal::IdentifyKernel(kernel.sysname)
                                       : OperatingSystem::GENERIC;
        }();
        if (system != OperatingSystem::GENERIC) {
            return system;
        }
#endif
#if defined(NXR_PLATFORM_BSD)
        return OperatingSystem::BSD_OS;
#else
        return OperatingSystem::GENERIC;
#endif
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
            const auto  result = GetSystemInfo();
            const auto* error  = std::get_if<Error>(&result);
            return error ? Internal::ErrorAvailability(*error) : Availability::AVAILABLE;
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
        if (uname(&kernel) < 0) {
            return Internal::FileError({errno, std::generic_category()});
        }
        return SystemInfo{
            .name_ = kernel.sysname,
#if defined(_AIX)
            .version_ = std::string(kernel.version) + "." + kernel.release,
#else
            .version_ = kernel.release,
#endif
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
