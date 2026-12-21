/**
 * @file error.h
 * @brief Lists portable failures reported by Bluetooth operations.
 */

#ifndef XOS_IO_BLUETOOTH_ERROR_H
#define XOS_IO_BLUETOOTH_ERROR_H

#include <string_view>

namespace XOS::Bluetooth {

/**
 * @brief Describes why a Bluetooth operation could not complete.
 */
enum class Error {
    /**
     * @brief The operation completed successfully.
     */
    NONE,
    /**
     * @brief The operation is unavailable on this system or adapter.
     */
    UNSUPPORTED,
    /**
     * @brief An argument is malformed or outside its documented range.
     */
    INVALID_ARGUMENT,
    /**
     * @brief The system reports no compatible local Bluetooth adapter.
     */
    NO_ADAPTER,
    /**
     * @brief The local adapter is turned off.
     */
    POWERED_OFF,
    /**
     * @brief The system denied Bluetooth access.
     */
    PERMISSION_DENIED,
    /**
     * @brief The device, service or characteristic could not be found.
     */
    NOT_FOUND,
    /**
     * @brief This client already has an active or closing connection.
     */
    BUSY,
    /**
     * @brief The device is disconnected.
     */
    DISCONNECTED,
    /**
     * @brief The operation exceeded its time limit.
     */
    TIMEOUT,
    /**
     * @brief The device rejected a GATT request.
     */
    DEVICE_REJECTED,
    /**
     * @brief The operating system or its Bluetooth service failed.
     */
    SYSTEM_ERROR,
    /**
     * @brief More than one scanned device matched an automatic connection request.
     */
    AMBIGUOUS,
    /**
     * @brief The current host thread must use a Bluetooth async operation.
     */
    WRONG_THREAD,
    /**
     * @brief The application has not registered its platform Bluetooth host.
     */
    HOST_NOT_READY,
    /**
     * @brief More than one attribute on the connected device has the requested UUID.
     */
    AMBIGUOUS_CHARACTERISTIC,
};

/**
 * @brief Describes a portable error in English.
 * @param error Result code to format.
 * @return A message backed by static storage.
 */
[[nodiscard]] std::string_view ErrorMessage(Error error) noexcept;

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_ERROR_H
