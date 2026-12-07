/**
 * @file backend.mm
 * @brief Provides system information and temporary filesystem locations for Apple TV.
 */

#include "../../apple-system.h"

namespace XOS::Platform {
namespace {

/**
 * @brief Implements the system services available to a sandboxed tvOS application.
 */
class TvBackend final : public Backend {
public:

    /**
     * @brief Reports the native operating-system identity.
     * @return The tvOS identifier.
     */
    OperatingSystem System() const noexcept override {
        return OperatingSystem::TVOS;
    }

    /**
     * @brief Reports native system and memory information and the portable defaults.
     * @param capability System operation to inspect.
     * @return Current availability on tvOS.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO:
        case Capability::MEMORY_INFO: return Availability::AVAILABLE;
        default:                      return Backend::Query(capability);
        }
    }

    /**
     * @brief Resolves the sandbox home or a temporary or purgeable cache directory.
     * @param directory Directory kind to locate.
     * @return The native path or an error for unavailable or unsupported locations.
     */
    Result<std::filesystem::path> GetDirectory(Directory directory) const override {
        // tvOS filesystem storage is purgeable. The persistent directory API cannot promise it.
        if (directory != Directory::TEMPORARY && directory != Directory::CACHE &&
            directory != Directory::HOME) {
            return Internal::Unsupported();
        }
        return Internal::AppleAppDirectory(directory);
    }

    /**
     * @brief Reads the tvOS version, processor architecture and uptime.
     * @return The system snapshot or a native error.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        @autoreleasepool {
            return Internal::AppleSystemInfo("tvOS");
        }
    }

    /**
     * @brief Reads the device's physical memory from Foundation.
     * @return Total physical memory in bytes with available memory left unset.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        @autoreleasepool {
            return Internal::AppleMemoryCapacity();
        }
    }
};

}  // namespace

/**
 * @brief Creates the native Apple TV adapter.
 * @return Owning backend for the current application.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions) {
    return std::make_unique<TvBackend>();
}

}  // namespace XOS::Platform
