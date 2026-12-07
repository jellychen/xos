/**
 * @file backend.mm
 * @brief Implements the watchOS system identity and application directories.
 */

#include "../../apple-system.h"

namespace XOS::Platform {
namespace {

/**
 * @brief Implements the system capabilities available to a watchOS application.
 */
class WatchBackend final : public Backend {
public:

    /**
     * @brief Identifies the selected watchOS adapter.
     * @return The watchOS operating-system identifier.
     */
    OperatingSystem System() const noexcept override {
        return OperatingSystem::WATCHOS;
    }

    /**
     * @brief Reports native information support and delegates other capability queries.
     * @param capability System operation to inspect.
     * @return Current availability on watchOS.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO:
        case Capability::MEMORY_INFO: return Availability::AVAILABLE;
        default:                      return Backend::Query(capability);
        }
    }

    /**
     * @brief Resolves a directory inside the Watch application's sandbox.
     * @param directory Kind of app directory to locate.
     * @return The corresponding native path or a portable error.
     */
    Result<std::filesystem::path> GetDirectory(Directory directory) const override {
        return Internal::AppleAppDirectory(directory);
    }

    /**
     * @brief Reads the watchOS version, processor and uptime information.
     * @return The system snapshot or a native error.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        @autoreleasepool {
            return Internal::AppleSystemInfo("watchOS");
        }
    }

    /**
     * @brief Reads physical memory from the Watch process information.
     * @return Total physical memory with an optional available-memory value.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        @autoreleasepool {
            return Internal::AppleMemoryCapacity();
        }
    }
};

}  // namespace

/**
 * @brief Creates a watchOS adapter using the application sandbox.
 * @return The caller-owned backend.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions) {
    return std::make_unique<WatchBackend>();
}

}  // namespace XOS::Platform
