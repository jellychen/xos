/**
 * @file write-mode.h
 * @brief Declares the available GATT write modes.
 */

#ifndef XOS_IO_BLUETOOTH_WRITE_MODE_H
#define XOS_IO_BLUETOOTH_WRITE_MODE_H

namespace XOS::Bluetooth {

/**
 * @brief Selects the acknowledgment semantics of a GATT write.
 */
enum class WriteMode {
    /**
     * @brief Wait for the device to acknowledge the write.
     */
    WITH_RESPONSE,
    /**
     * @brief Submit the write without waiting for device acknowledgment.
     */
    WITHOUT_RESPONSE,
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_WRITE_MODE_H
