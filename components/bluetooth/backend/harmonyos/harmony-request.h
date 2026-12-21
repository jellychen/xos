/**
 * @file harmony-request.h
 * @brief Defines the arguments delivered to the HarmonyOS Bluetooth application host.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_REQUEST_H
#define XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_REQUEST_H

#include "../../notification.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Command numbers shared with the ArkTS Bluetooth host.
 */
enum class HarmonyCommand : std::uint32_t {
    /**
     * @brief Reads adapter power and authorization.
     */
    STATUS,
    /**
     * @brief Scans for Bluetooth LE devices.
     */
    SCAN,
    /**
     * @brief Opens and discovers the GATT connection.
     */
    CONNECT,
    /**
     * @brief Disconnects while retaining the scan list for a later connection.
     */
    DISCONNECT,
    /**
     * @brief Returns the connected device's services and characteristics.
     */
    SERVICES,
    /**
     * @brief Reads a GATT characteristic.
     */
    READ,
    /**
     * @brief Writes a GATT characteristic.
     */
    WRITE,
    /**
     * @brief Enables or disables notifications or indications.
     */
    NOTIFY,
    /**
     * @brief Closes and releases the entire host session without awaiting a reply.
     */
    RELEASE,
};

/**
 * @brief Owns request inputs until the ArkTS event loop processes them.
 */
struct HarmonyRequest {
    /**
     * @brief Correlation ID, with zero reserved for release commands.
     */
    std::uint32_t id_ = 0;
    /**
     * @brief Identifier of the native client session.
     */
    std::uint32_t session_ = 0;
    /**
     * @brief Platform operation to execute.
     */
    HarmonyCommand command_ = HarmonyCommand::STATUS;
    /**
     * @brief Device ID or service UUID, and optional characteristic UUID.
     */
    std::string first_;
    std::string second_;
    /**
     * @brief Owned bytes for a write request.
     */
    Bytes value_;
    /**
     * @brief Scan duration in milliseconds, write mode or subscription flag.
     */
    std::uint32_t option_ = 0;
};

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_REQUEST_H
