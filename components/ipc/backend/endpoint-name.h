/**
 * @file endpoint-name.h
 * @brief Validates names shared by the native endpoint namespaces.
 */

#ifndef XOS_IPC_BACKEND_ENDPOINT_NAME_H
#define XOS_IPC_BACKEND_ENDPOINT_NAME_H

#include <string_view>

namespace XOS::Ipc::Detail {

/**
 * @brief Checks the portable alphabet and length of an endpoint name.
 * @param name Application-qualified endpoint name.
 * @return True for a valid name.
 */
[[nodiscard]] inline bool IsEndpointName(std::string_view name) noexcept {
    if (name.empty() || name.size() > 48 || name.front() == '.' || name.front() == '-') {
        return false;
    }
    for (const char symbol : name) {
        if (!(symbol >= 'a' && symbol <= 'z') && !(symbol >= '0' && symbol <= '9') &&
            symbol != '.' && symbol != '-') {
            return false;
        }
    }
    return true;
}

}  // namespace XOS::Ipc::Detail

#endif  // XOS_IPC_BACKEND_ENDPOINT_NAME_H
