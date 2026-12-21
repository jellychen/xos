/**
 * @file error.cc
 * @brief Supplies human-readable messages for Bluetooth failures.
 */

#include "error.h"

namespace XOS::Bluetooth {

/**
 * @brief Looks up the message for a Bluetooth result code.
 * @param error Result code to format.
 * @return A string literal describing the result.
 */
std::string_view ErrorMessage(Error error) noexcept {
    switch (error) {
    case Error::NONE:                     return "success";
    case Error::UNSUPPORTED:              return "Bluetooth operation is unsupported";
    case Error::INVALID_ARGUMENT:         return "invalid Bluetooth argument";
    case Error::NO_ADAPTER:               return "no Bluetooth adapter";
    case Error::POWERED_OFF:              return "Bluetooth is turned off";
    case Error::PERMISSION_DENIED:        return "Bluetooth permission denied";
    case Error::NOT_FOUND:                return "Bluetooth device or attribute not found";
    case Error::BUSY:                     return "Bluetooth operation queue or connection is busy";
    case Error::DISCONNECTED:             return "Bluetooth device disconnected";
    case Error::TIMEOUT:                  return "Bluetooth operation timed out";
    case Error::DEVICE_REJECTED:          return "Bluetooth device rejected the request";
    case Error::SYSTEM_ERROR:             return "system Bluetooth service failed";
    case Error::AMBIGUOUS:                return "multiple Bluetooth devices advertise this service";
    case Error::WRONG_THREAD:             return "use an Async Bluetooth operation on the application thread";
    case Error::HOST_NOT_READY:           return "initialize the application's Bluetooth host first";
    case Error::AMBIGUOUS_CHARACTERISTIC: return "multiple GATT characteristics share this UUID";
    }
    return "unknown Bluetooth error";
}

}  // namespace XOS::Bluetooth
