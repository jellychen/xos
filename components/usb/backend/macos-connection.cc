/**
 * @file macos-connection.cc
 * @brief Routes control and endpoint transactions directly through IOKit pipes.
 */

#include "macos-connection.h"

#include "endpoint-address.h"

#include <array>
#include <utility>

namespace XOS::Usb::Detail {

/**
 * @brief Convert IOKit errors without discarding their original numeric status.
 * @param status IOKit status from the device or interface.
 * @param operation USB operation name.
 * @return Typed USB error.
 */
Error MacError(IOReturn status, const char* operation) noexcept {
    ErrorCode code = ErrorCode::IO;
    if (status == kIOReturnNotOpen || status == kIOReturnNoDevice || status == kIOReturnOffline) {
        code = ErrorCode::DISCONNECTED;
    } else if (status == kIOReturnNotPermitted || status == kIOReturnNotPrivileged) {
        code = ErrorCode::ACCESS_DENIED;
    } else if (status == kIOReturnExclusiveAccess || status == kIOReturnBusy) {
        code = ErrorCode::BUSY;
    } else if (status == kIOReturnTimeout || status == kIOUSBTransactionTimeout) {
        code = ErrorCode::TIMED_OUT;
    } else if (status == kIOUSBPipeStalled) {
        code = ErrorCode::STALL;
    } else if (status == kIOReturnUnsupported) {
        code = ErrorCode::UNSUPPORTED;
    } else if (status == kIOReturnBadArgument) {
        code = ErrorCode::INVALID_ARGUMENT;
    } else if (status == kIOReturnNotFound) {
        code = ErrorCode::NOT_FOUND;
    } else if (status == kIOReturnNoMemory) {
        code = ErrorCode::OUT_OF_MEMORY;
    } else if (status == kIOReturnOverrun) {
        code = ErrorCode::BUFFER_OVERFLOW;
    }
    return {code, operation, static_cast<int>(status)};
}

namespace {

using DeviceReference = MacReference<IOUSBDeviceInterface500>;
using Interface       = IOUSBInterfaceInterface500**;

/**
 * @brief Converts IOKit result for an operation with no data to return.
 * @param result Native status code.
 * @param operation Diagnostic operation name.
 * @return Portable success or native error.
 */
Result<void> Status(IOReturn result, const char* operation) {
    if (result != kIOReturnSuccess) {
        return Result<void>::Failure(MacError(result, operation));
    }
    return Result<void>::Success();
}

/**
 * @brief Cached OS pipe identifier for the current alternate setting.
 */
struct Pipe {
    /**
     * @brief Borrowed interface table. Null indicates no claimed pipe at this address.
     */
    Interface interface_ = nullptr;

    /**
     * @brief IOKit pipe index and its transfer type.
     */
    UInt8 index_ = 0;
    UInt8 type_  = 0;
};

/**
 * @brief Owns an IOKit device and a direct pipe index for each claimed endpoint.
 */
class MacConnection final : public Connection {
public:

    /**
     * @brief Adopt an open IOKit device interface.
     * @param device Owning reference to the open device.
     */
    explicit MacConnection(DeviceReference&& device) noexcept : device_(std::move(device)) {
    }

    /**
     * @brief Close claimed interfaces before closing the USB device.
     */
    ~MacConnection() override {
        for (auto* interface : interfaces_) {
            if (interface) {
                (*interface)->USBInterfaceClose(interface);
                ReleaseMacInterface(interface);
            }
        }
        (*device_)->USBDeviceClose(device_.get());
    }

    /**
     * @brief Read the configuration from the system device state.
     * @return Current configuration value or an IOKit error.
     */
    Result<int> GetConfiguration() override {
        UInt8      value  = 0;
        const auto result = (*device_)->GetConfiguration(device_.get(), &value);
        if (result != kIOReturnSuccess) {
            return Result<int>::Failure(MacError(result, "Read USB configuration"));
        }
        return Result<int>::Success(value);
    }

    /**
     * @brief Change the device configuration through IOKit.
     * @param value Configuration value or -1 to unconfigure.
     * @return Success or an IOKit error.
     */
    Result<void> SetConfiguration(int value) override {
        for (auto* interface : interfaces_) {
            if (interface) {
                return Result<void>::Failure({ErrorCode::BUSY, "Set USB configuration"});
            }
        }
        return Status(
            (*device_)->SetConfiguration(device_.get(), static_cast<UInt8>(value < 0 ? 0 : value)),
            "Set USB configuration");
    }

    /**
     * @brief Open the chosen IOKit interface and cache all of its pipe addresses.
     * @param number USB interface number.
     * @return Success or an error claiming the interface.
     */
    Result<void> Claim(std::uint8_t number) override {
        if (interfaces_[number]) {
            return Result<void>::Success();
        }
        IOUSBFindInterfaceRequest request{
            kIOUSBFindInterfaceDontCare,
            kIOUSBFindInterfaceDontCare,
            kIOUSBFindInterfaceDontCare,
            kIOUSBFindInterfaceDontCare,
        };
        io_iterator_t iterator = IO_OBJECT_NULL;
        const auto code = (*device_)->CreateInterfaceIterator(device_.get(), &request, &iterator);
        if (code != kIOReturnSuccess) {
            return Result<void>::Failure(MacError(code, "Scan USB interfaces"));
        }

        // IOKit retains each iterator entry until it has been queried and released.
        while (const auto service = IOIteratorNext(iterator)) {
            auto candidate = QueryMacInterface<IOUSBInterfaceInterface500>(
                service, kIOUSBInterfaceUserClientTypeID, kIOUSBInterfaceInterfaceID500);
            IOObjectRelease(service);
            if (!candidate) {
                continue;
            }
            auto& owner = candidate.GetValue();
            UInt8 index = 0;
            if ((*owner)->GetInterfaceNumber(owner.get(), &index) != kIOReturnSuccess ||
                index != number) {
                continue;
            }

            IOObjectRelease(iterator);
            const auto opened = (*owner)->USBInterfaceOpen(owner.get());
            if (opened != kIOReturnSuccess) {
                return Result<void>::Failure(MacError(opened, "Claim USB interface"));
            }
            const auto pipes = RefreshPipes(owner.get());
            if (!pipes) {
                (*owner)->USBInterfaceClose(owner.get());
                DropPipes(owner.get());
                return pipes;
            }
            interfaces_[number] = owner.release();
            return Result<void>::Success();
        }
        IOObjectRelease(iterator);
        return Result<void>::Failure({ErrorCode::NOT_FOUND, "Claim USB interface"});
    }

    /**
     * @brief Close one claimed interface and invalidate its cached pipe entries.
     * @param number USB interface number.
     * @return Release status.
     */
    Result<void> Release(std::uint8_t number) override {
        auto* interface = std::exchange(interfaces_[number], nullptr);
        if (!interface) {
            return Result<void>::Success();
        }
        DropPipes(interface);
        const auto code = (*interface)->USBInterfaceClose(interface);
        ReleaseMacInterface(interface);
        return Status(code, "Release USB interface");
    }

    /**
     * @brief Select an alternate setting and rebuild that interface's pipe mappings.
     * @param number Claimed USB interface number.
     * @param setting Requested alternate.
     * @return Status of the alternate setting or its pipe discovery.
     */
    Result<void> SetAlternate(std::uint8_t number, std::uint8_t setting) override {
        auto* interface = interfaces_[number];
        if (!interface) {
            return Result<void>::Failure({ErrorCode::NOT_FOUND, "Set USB alternate setting"});
        }
        const auto status = (*interface)->SetAlternateInterface(interface, setting);
        if (status != kIOReturnSuccess) {
            return Result<void>::Failure(MacError(status, "Set USB alternate setting"));
        }
        DropPipes(interface);
        auto refreshed = RefreshPipes(interface);
        if (!refreshed) {
            DropPipes(interface);
        }
        return refreshed;
    }

    /**
     * @brief Clear a halt on both the IOKit and device side of a pipe.
     * @param endpoint USB address and direction.
     * @return Success or an IOKit error.
     */
    Result<void> ClearHalt(std::uint8_t endpoint) override {
        const auto& pipe = pipes_[PipeSlot(endpoint)];
        if (!pipe.interface_) {
            return Result<void>::Failure({ErrorCode::NOT_FOUND, "Clear USB endpoint halt"});
        }
        return Status(
            (*pipe.interface_)->ClearPipeStallBothEnds(pipe.interface_, pipe.index_),
            "Clear USB endpoint halt");
    }

    /**
     * @brief Reset the USB device through IOKit.
     * @return Success or the native reset error.
     */
    Result<void> Reset() override {
        return Status((*device_)->ResetDevice(device_.get()), "Reset USB device");
    }

    /**
     * @brief Use the cached IOKit pipe and the caller's data buffer for one transaction.
     * @param type Bulk or interrupt transfer type.
     * @param endpoint USB address and direction.
     * @param bytes Borrowed source or destination buffer.
     * @param timeout Maximum completion time in milliseconds.
     * @return Byte count or an IOKit error with any known partial progress.
     */
    Result<std::size_t> Transfer(
        TransferType            type,
        std::uint8_t            endpoint,
        std::span<std::uint8_t> bytes,
        unsigned int            timeout) override {
        constexpr auto kOperation = "Transfer USB endpoint data";
        const auto&    pipe       = pipes_[PipeSlot(endpoint)];
        if (!pipe.interface_) {
            return Result<std::size_t>::Failure({ErrorCode::NOT_FOUND, kOperation});
        }
        if (pipe.type_ != static_cast<UInt8>(type)) {
            return Result<std::size_t>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
        }
        UInt32     length = static_cast<UInt32>(bytes.size());
        const bool input  = (endpoint & 0x80) != 0;
        const auto code =
            input
                ? (*pipe.interface_)
                      ->ReadPipeTO(pipe.interface_, pipe.index_, bytes.data(), &length, 0, timeout)
                : (*pipe.interface_)
                      ->WritePipeTO(pipe.interface_, pipe.index_, bytes.data(), length, 0, timeout);
        if (code != kIOReturnSuccess) {
            auto error = MacError(code, kOperation);
            if (input && length < bytes.size()) {
                error.transferred_ = length;
            }
            return Result<std::size_t>::Failure(error);
        }
        return Result<std::size_t>::Success(length);
    }

    /**
     * @brief Issue a control transfer using IOKit's native request structure.
     * @param request USB setup fields.
     * @param bytes Borrowed data.
     * @param timeout Maximum wait in milliseconds.
     * @return Actual byte count or the IOKit error.
     */
    Result<std::size_t> Control(
        const ControlRequest&   request,
        std::span<std::uint8_t> bytes,
        unsigned int            timeout) override {
        IOUSBDevRequestTO native{};
        native.bmRequestType     = request.request_type_;
        native.bRequest          = request.request_;
        native.wValue            = request.value_;
        native.wIndex            = request.index_;
        native.wLength           = static_cast<UInt16>(bytes.size());
        native.pData             = bytes.data();
        native.completionTimeout = timeout;
        const auto code          = (*device_)->DeviceRequestTO(device_.get(), &native);
        if (code != kIOReturnSuccess) {
            auto error         = MacError(code, "Transfer USB control request");
            error.transferred_ = native.wLenDone;
            return Result<std::size_t>::Failure(error);
        }
        return Result<std::size_t>::Success(native.wLenDone);
    }

private:

    /**
     * @brief Remove the pipe entries referring to an interface before closing or switching it.
     * @param interface Borrowed IOKit interface.
     */
    void DropPipes(Interface interface) noexcept {
        for (auto& pipe : pipes_) {
            if (pipe.interface_ == interface) {
                pipe = {};
            }
        }
    }

    /**
     * @brief Build the endpoint lookup once for this interface's active setting.
     * @param interface Borrowed open interface.
     * @return Pipe discovery status.
     */
    Result<void> RefreshPipes(Interface interface) {
        UInt8 count = 0;
        auto  code  = (*interface)->GetNumEndpoints(interface, &count);
        if (code != kIOReturnSuccess) {
            return Result<void>::Failure(MacError(code, "Scan USB endpoint pipes"));
        }
        for (unsigned int index = 1; index <= count; ++index) {
            UInt8  direction = 0, number = 0, type = 0, interval = 0;
            UInt16 packet = 0;
            code          = (*interface)
                       ->GetPipeProperties(
                           interface,
                           static_cast<UInt8>(index),
                           &direction,
                           &number,
                           &type,
                           &packet,
                           &interval);
            if (code != kIOReturnSuccess) {
                return Result<void>::Failure(MacError(code, "Scan USB endpoint pipes"));
            }
            const auto address =
                static_cast<std::uint8_t>((direction == kUSBIn ? 0x80 : 0) | number);
            if (number > 15 || !IsDataEndpoint(address)) {
                return Result<void>::Failure({ErrorCode::IO, "Scan USB endpoint pipes"});
            }
            pipes_[PipeSlot(address)] = {interface, static_cast<UInt8>(index), type};
        }
        return Result<void>::Success();
    }

    /**
     * @brief Owned COM device reference.
     */
    DeviceReference device_;

    /**
     * @brief USB interface number to owning COM table and endpoint address to cached pipe.
     */
    std::array<Interface, 256>       interfaces_{};
    std::array<Pipe, kPipeSlotCount> pipes_{};
};

}  // namespace

/**
 * @brief Open a device with IOKit and hand it to the owning connection.
 * @param service Borrowed IOUSBHostDevice service.
 * @return Open connection or the device open error.
 */
Result<std::unique_ptr<Connection>> OpenMacDevice(io_service_t service) {
    auto opened = QueryMacInterface<IOUSBDeviceInterface500>(
        service, kIOUSBDeviceUserClientTypeID, kIOUSBDeviceInterfaceID500);
    if (!opened) {
        return Result<std::unique_ptr<Connection>>::Failure(opened.GetError());
    }
    auto&      device = opened.GetValue();
    const auto result = (*device)->USBDeviceOpen(device.get());
    if (result != kIOReturnSuccess) {
        return Result<std::unique_ptr<Connection>>::Failure(MacError(result, "Open USB device"));
    }
    try {
        return Result<std::unique_ptr<Connection>>::Success(
            std::make_unique<MacConnection>(std::move(device)));
    } catch (...) {
        (*device)->USBDeviceClose(device.get());
        throw;
    }
}

}  // namespace XOS::Usb::Detail
