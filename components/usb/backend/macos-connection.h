/**
 * @file macos-connection.h
 * @brief Owns IOKit USB interface references and their native connection factory.
 */

#ifndef XOS_USB_BACKEND_MACOS_CONNECTION_H
#define XOS_USB_BACKEND_MACOS_CONNECTION_H

#include "connection.h"

#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>

#include <memory>

namespace XOS::Usb::Detail {

/**
 * @brief Release a USB COM interface reference.
 * @tparam Interface IOKit device or interface interface table.
 * @param pointer Interface reference returned by QueryInterface.
 */
template <class Interface>
void ReleaseMacInterface(Interface** pointer) noexcept {
    (*pointer)->Release(pointer);
}

/**
 * @brief Owning IOKit COM interface reference.
 * @tparam Interface IOKit interface table type.
 */
template <class Interface>
using MacReference = std::unique_ptr<Interface*, decltype(&ReleaseMacInterface<Interface>)>;

/**
 * @brief Convert IOKit USB status into portable error information.
 * @param status Native IOKit result code.
 * @param operation USB operation name.
 * @return OS code and portable error classification.
 */
[[nodiscard]] Error MacError(IOReturn status, const char* operation) noexcept;

/**
 * @brief Create an IOKit plugin and query a USB interface from it.
 * @tparam Interface Requested IOKit interface table.
 * @param service Borrowed IOKit service reference.
 * @param plugin Plugin identifier for the service kind.
 * @param revision Requested COM interface version.
 * @return A retained interface reference or the native plugin error.
 */
template <class Interface>
Result<MacReference<Interface>>
QueryMacInterface(io_service_t service, CFUUIDRef plugin, CFUUIDRef revision) {
    IOCFPlugInInterface** raw   = nullptr;
    SInt32                score = 0;
    const auto            code =
        IOCreatePlugInInterfaceForService(service, plugin, kIOCFPlugInInterfaceID, &raw, &score);
    if (code != kIOReturnSuccess || !raw) {
        return Result<MacReference<Interface>>::Failure(MacError(code, "Open IOKit USB service"));
    }
    const std::unique_ptr<IOCFPlugInInterface*, decltype(&IODestroyPlugInInterface)> owner(
        raw, &IODestroyPlugInInterface);
    Interface** result = nullptr;
    if ((*raw)->QueryInterface(
            raw, CFUUIDGetUUIDBytes(revision), reinterpret_cast<LPVOID*>(&result)) != S_OK ||
        !result) {
        return Result<MacReference<Interface>>::Failure(
            {ErrorCode::UNSUPPORTED, "Query IOKit USB service"});
    }
    return Result<MacReference<Interface>>::Success(
        MacReference<Interface>(result, &ReleaseMacInterface<Interface>));
}

/**
 * @brief Open an IOKit USB device without seizing it from other applications.
 * @param service Borrowed IOKit USB device service.
 * @return A native connection or the device open error.
 */
[[nodiscard]] Result<std::unique_ptr<Connection>> OpenMacDevice(io_service_t service);

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_MACOS_CONNECTION_H
