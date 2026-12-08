/**
 * @file endpoint.h
 * @brief Describes a named local IPC endpoint.
 */

#ifndef XOS_IPC_ENDPOINT_H
#define XOS_IPC_ENDPOINT_H

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::Ipc {

/**
 * @brief Identifies an endpoint for callers in the same user scope.
 */
struct Endpoint {
    /**
     * @brief Selects the default local namespace by application-qualified name.
     * @param name Name copied into the endpoint and validated when used.
     * @return Address requiring no caller-provided runtime directory.
     */
    [[nodiscard]] static Endpoint Named(std::string_view name) {
        return {{}, std::string(name)};
    }

    /**
     * @brief Names an endpoint inside an application-provided runtime directory.
     * @param name Name copied into the endpoint and validated when used.
     * @param directory Absolute, owner-only directory shared by both processes.
     * @return Address in the supplied directory on POSIX, or in the logon namespace on Windows.
     */
    [[nodiscard]] static Endpoint Named(std::string_view name, std::filesystem::path directory) {
        return {std::move(directory), std::string(name)};
    }

    /**
     * @brief Absolute application-owned runtime directory on POSIX, restricted to its owner.
     * @details Create a custom directory before binding. Desktop POSIX uses a per-user default
     *          when empty. Android, HarmonyOS and Apple mobile targets need an app directory.
     *          Windows derives its namespace from the current logon session.
     */
    std::filesystem::path directory_;

    /**
     * @brief Lowercase application-qualified name of 1 to 48 ASCII letters, digits, dots or dashes.
     * @details The first character must be a letter or a digit. Use distinct names for profiles
     *          that may run in the same Windows login session.
     */
    std::string name_;
};

/**
 * @brief Reports whether the build provides a local IPC backend.
 * @return True for a native backend. A native operation can still fail at runtime.
 */
[[nodiscard]] bool IsSupported() noexcept;

}  // namespace XOS::Ipc

#endif  // XOS_IPC_ENDPOINT_H
