/**
 * @file linux-connection.cc
 * @brief Transfers USB data directly with Linux usbfs ioctls.
 */

#include "linux-connection.h"

#include <bitset>
#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace XOS::Usb::Detail {

/**
 * @brief Convert Linux usbfs errors into portable operation failures.
 * @param code Captured errno.
 * @param operation USB operation name.
 * @return Portable code with the original errno.
 */
Error LinuxError(int code, const char* operation) noexcept {
    ErrorCode portable = ErrorCode::IO;
    switch (code) {
    case EINVAL:     portable = ErrorCode::INVALID_ARGUMENT; break;
    case EPERM:
    case EACCES:     portable = ErrorCode::ACCESS_DENIED; break;
    case ENODEV:
    case ENXIO:
    case ESHUTDOWN:  portable = ErrorCode::DISCONNECTED; break;
    case ENOENT:     portable = ErrorCode::NOT_FOUND; break;
    case EBUSY:      portable = ErrorCode::BUSY; break;
    case ETIMEDOUT:  portable = ErrorCode::TIMED_OUT; break;
    case EOVERFLOW:  portable = ErrorCode::BUFFER_OVERFLOW; break;
    case EPIPE:      portable = ErrorCode::STALL; break;
    case EINTR:      portable = ErrorCode::INTERRUPTED; break;
    case ENOMEM:     portable = ErrorCode::OUT_OF_MEMORY; break;
    case ENOTTY:
    case EOPNOTSUPP: portable = ErrorCode::UNSUPPORTED; break;
    }
    return {portable, operation, code};
}

namespace {

/**
 * @brief Owns one usbfs device descriptor and records driver and interface ownership.
 */
class LinuxConnection final : public Connection {
public:

    /**
     * @brief Adopt a usbfs descriptor.
     * @param fd Open device file.
     */
    explicit LinuxConnection(int fd) noexcept : fd_(fd) {
    }

    /**
     * @brief Return any automatically detached interfaces and close the device.
     */
    ~LinuxConnection() override {
        if (detached_.any()) {
            for (std::size_t index = 0; index < detached_.size(); ++index) {
                if (detached_[index]) {
                    static_cast<void>(Release(static_cast<std::uint8_t>(index)));
                }
            }
        }
        close(fd_);
    }

    /**
     * @brief Select a configuration on the USB device.
     * @param configuration USB configuration value or -1 to unconfigure.
     * @return Success or the errno returned by usbfs.
     */
    Result<void> SetConfiguration(int configuration) override {
        if (claimed_.any()) {
            return Result<void>::Failure({ErrorCode::BUSY, "Set USB configuration"});
        }
        unsigned int value = configuration < 0 ? 0 : static_cast<unsigned int>(configuration);
        return Ioctl(USBDEVFS_SETCONFIGURATION, &value, "Set USB configuration");
    }

    /**
     * @brief Enable opt-in reattachment on interfaces claimed from another driver.
     * @param enabled Whether claiming may detach a driver.
     * @return Success.
     */
    Result<void> SetAutoDetach(bool enabled) override {
        auto_detach_ = enabled;
        return Result<void>::Success();
    }

    /**
     * @brief Claim an interface, atomically detaching its driver when explicitly enabled.
     * @param number USB interface number.
     * @return Success or the errno returned by usbfs.
     */
    Result<void> Claim(std::uint8_t number) override {
        if (claimed_[number]) {
            return Result<void>::Success();
        }
        unsigned int value   = number;
        auto         claimed = Ioctl(USBDEVFS_CLAIMINTERFACE, &value, "Claim USB interface");
        if (claimed) {
            claimed_.set(number);
            return claimed;
        }
        if (!auto_detach_ || claimed.GetError().code_ != ErrorCode::BUSY) {
            return claimed;
        }
        usbdevfs_disconnect_claim request{};
        request.interface = number;
        auto detached     = Ioctl(USBDEVFS_DISCONNECT_CLAIM, &request, "Claim USB interface");
        if (detached) {
            claimed_.set(number);
            detached_.set(number);
        }
        return detached;
    }

    /**
     * @brief Release a claim and restore kernel probing after an explicit detach.
     * @param number USB interface number.
     * @return Success or the release or reconnect error.
     */
    Result<void> Release(std::uint8_t number) override {
        if (claimed_[number]) {
            unsigned int value  = number;
            auto         status = Ioctl(USBDEVFS_RELEASEINTERFACE, &value, "Release USB interface");
            if (!status) {
                return status;
            }
            claimed_.reset(number);
        }
        if (detached_[number]) {
            usbdevfs_ioctl reconnect{
                .ifno = number, .ioctl_code = USBDEVFS_CONNECT, .data = nullptr};
            auto status = Ioctl(USBDEVFS_IOCTL, &reconnect, "Reattach USB driver");
            if (!status) {
                return status;
            }
            detached_.reset(number);
        }
        return Result<void>::Success();
    }

    /**
     * @brief Set an alternate setting on a claimed interface.
     * @param number USB interface number.
     * @param setting Alternate setting.
     * @return Success or the errno returned by usbfs.
     */
    Result<void> SetAlternate(std::uint8_t number, std::uint8_t setting) override {
        usbdevfs_setinterface request{.interface = number, .altsetting = setting};
        return Ioctl(USBDEVFS_SETINTERFACE, &request, "Set USB alternate setting");
    }

    /**
     * @brief Clear a stalled endpoint.
     * @param endpoint Endpoint address including the direction.
     * @return Success or the errno returned by usbfs.
     */
    Result<void> ClearHalt(std::uint8_t endpoint) override {
        unsigned int value = endpoint;
        return Ioctl(USBDEVFS_CLEAR_HALT, &value, "Clear USB endpoint halt");
    }

    /**
     * @brief Reset the device using the usbfs reset ioctl.
     * @return Success or the errno returned by usbfs.
     */
    Result<void> Reset() override {
        return Ioctl(USBDEVFS_RESET, nullptr, "Reset USB device");
    }

    /**
     * @brief Forward a bulk or interrupt transfer using the caller's buffer.
     * @param type Transfer type checked by the USB core based on the endpoint descriptor.
     * @param endpoint Endpoint address including direction.
     * @param bytes Borrowed data storage.
     * @param timeout Timeout in milliseconds.
     * @return Transferred length or errno.
     */
    Result<std::size_t> Transfer(
        [[maybe_unused]] TransferType type,
        std::uint8_t                  endpoint,
        std::span<std::uint8_t>       bytes,
        unsigned int                  timeout) override {
        usbdevfs_bulktransfer request{
            .ep      = endpoint,
            .len     = static_cast<unsigned int>(bytes.size()),
            .timeout = timeout,
            .data    = bytes.data(),
        };
        return TransferIoctl(USBDEVFS_BULK, &request, "Transfer USB endpoint data");
    }

    /**
     * @brief Forward a control transfer without constructing a separate setup buffer.
     * @param request Control setup fields and direction.
     * @param bytes Borrowed data storage.
     * @param timeout Timeout in milliseconds.
     * @return Transferred length or errno.
     */
    Result<std::size_t> Control(
        const ControlRequest&   request,
        std::span<std::uint8_t> bytes,
        unsigned int            timeout) override {
        usbdevfs_ctrltransfer transaction{
            .bRequestType = request.request_type_,
            .bRequest     = request.request_,
            .wValue       = request.value_,
            .wIndex       = request.index_,
            .wLength      = static_cast<std::uint16_t>(bytes.size()),
            .timeout      = timeout,
            .data         = bytes.data(),
        };
        return TransferIoctl(USBDEVFS_CONTROL, &transaction, "Transfer USB control request");
    }

private:

    /**
     * @brief Execute a descriptor command whose return value has no payload.
     * @param request Native ioctl number.
     * @param argument Optional request structure.
     * @param operation Error diagnostic context.
     * @return Status of the native request.
     */
    Result<void> Ioctl(unsigned long request, void* argument, const char* operation) {
        if (ioctl(fd_, request, argument) < 0) {
            return Result<void>::Failure(LinuxError(errno, operation));
        }
        return Result<void>::Success();
    }

    /**
     * @brief Execute a data ioctl that returns the transferred byte count.
     * @param request Native ioctl number.
     * @param argument Native request structure.
     * @param operation Error diagnostic context.
     * @return Transferred bytes or the native error.
     */
    Result<std::size_t>
    TransferIoctl(unsigned long request, void* argument, const char* operation) {
        const int size = ioctl(fd_, request, argument);
        if (size < 0) {
            return Result<std::size_t>::Failure(LinuxError(errno, operation));
        }
        return Result<std::size_t>::Success(static_cast<std::size_t>(size));
    }

    /**
     * @brief USB device descriptor owned by this connection.
     */
    int fd_;

    /**
     * @brief Claims and driver detachments made through this connection.
     */
    std::bitset<256> claimed_;
    std::bitset<256> detached_;

    /**
     * @brief Explicit opt-in to disconnect kernel drivers on a busy interface.
     */
    bool auto_detach_ = false;
};

}  // namespace

/**
 * @brief Adopt an open Linux file descriptor before allocating its owning state.
 * @param fd Descriptor to adopt.
 * @return Connection owning the descriptor.
 * @throws std::bad_alloc If connection state cannot be allocated.
 */
std::unique_ptr<Connection> AdoptLinuxDescriptor(int fd) {
    try {
        return std::make_unique<LinuxConnection>(fd);
    } catch (...) {
        close(fd);
        throw;
    }
}

/**
 * @brief Duplicate an authorized descriptor, as used by Android UsbDeviceConnection.
 * @param value Borrowed Linux usbfs file descriptor.
 * @return An independent descriptor owner or an errno.
 */
Result<std::unique_ptr<Connection>> Wrap(std::intptr_t value) {
    if (value < 0 || value > std::numeric_limits<int>::max()) {
        return Result<std::unique_ptr<Connection>>::Failure(
            {ErrorCode::INVALID_ARGUMENT, "Open USB system descriptor"});
    }
    const int fd = fcntl(static_cast<int>(value), F_DUPFD_CLOEXEC, 0);
    if (fd < 0) {
        return Result<std::unique_ptr<Connection>>::Failure(
            LinuxError(errno, "Open USB system descriptor"));
    }
    std::uint32_t capabilities = 0;
    if (ioctl(fd, USBDEVFS_GET_CAPABILITIES, &capabilities) < 0) {
        const auto error = LinuxError(errno, "Validate USB system descriptor");
        close(fd);
        return Result<std::unique_ptr<Connection>>::Failure(error);
    }
    return Result<std::unique_ptr<Connection>>::Success(AdoptLinuxDescriptor(fd));
}

}  // namespace XOS::Usb::Detail
