/**
 * @file windows-connection.cc
 * @brief Implements USB I/O directly against the Windows WinUSB system API.
 */

#include "windows-connection.h"

#include "endpoint-address.h"

#include <array>
#include <utility>

namespace XOS::Usb::Detail {

/**
 * @brief Preserve the Win32 error while mapping common USB failures.
 * @param code GetLastError from the failed operation.
 * @param operation Name of the failed USB operation.
 * @return Portable error with Win32 detail.
 */
Error WindowsError(DWORD code, const char* operation) noexcept {
    ErrorCode portable = ErrorCode::IO;
    switch (code) {
    case ERROR_INVALID_PARAMETER:    portable = ErrorCode::INVALID_ARGUMENT; break;
    case ERROR_ACCESS_DENIED:        portable = ErrorCode::ACCESS_DENIED; break;
    case ERROR_DEVICE_NOT_CONNECTED:
    case ERROR_NO_SUCH_DEVICE:
    case ERROR_INVALID_HANDLE:       portable = ErrorCode::DISCONNECTED; break;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_NOT_FOUND:
    case ERROR_NO_MORE_ITEMS:        portable = ErrorCode::NOT_FOUND; break;
    case ERROR_BUSY:
    case ERROR_SHARING_VIOLATION:    portable = ErrorCode::BUSY; break;
    case ERROR_SEM_TIMEOUT:
    case ERROR_TIMEOUT:              portable = ErrorCode::TIMED_OUT; break;
    case ERROR_MORE_DATA:
    case ERROR_INSUFFICIENT_BUFFER:  portable = ErrorCode::BUFFER_OVERFLOW; break;
    case ERROR_GEN_FAILURE:          portable = ErrorCode::STALL; break;
    case ERROR_OPERATION_ABORTED:    portable = ErrorCode::INTERRUPTED; break;
    case ERROR_NOT_SUPPORTED:
    case ERROR_INVALID_FUNCTION:     portable = ErrorCode::UNSUPPORTED; break;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY:          portable = ErrorCode::OUT_OF_MEMORY; break;
    }
    return {portable, operation, static_cast<int>(code)};
}

namespace {

/**
 * @brief Associate a claimed endpoint with its WinUSB handle and most recent timeout.
 */
struct WinPipe {
    /**
     * @brief Interface owning the endpoint and its discovered transfer type.
     */
    WINUSB_INTERFACE_HANDLE handle_ = nullptr;

    /**
     * @brief Last suggested pipe timeout and whether it has been applied.
     */
    ULONG        timeout_     = 0;
    std::uint8_t type_        = UsbdPipeTypeControl;
    bool         timeout_set_ = false;
};

/**
 * @brief Convert a Win32 success flag to a portable USB status.
 * @param ok Result of the WinUSB call.
 * @param operation USB operation name.
 * @return Success or the captured error.
 */
Result<void> Status(BOOL ok, const char* operation) {
    if (!ok) {
        return Result<void>::Failure(WindowsError(GetLastError(), operation));
    }
    return Result<void>::Success();
}

/**
 * @brief Owns the WinUSB interface handles and their cached data endpoint bindings.
 */
class WindowsConnection final : public Connection {
public:

    /**
     * @brief Adopt a WinUSB file and its initialized primary handle.
     * @param file Owning device file.
     * @param primary Primary WinUSB interface.
     */
    WindowsConnection(HANDLE file, WINUSB_INTERFACE_HANDLE primary) noexcept
        : file_(file), primary_(primary) {
    }

    /**
     * @brief Release associated interfaces before releasing the primary interface and file.
     */
    ~WindowsConnection() override {
        for (const auto handle : associated_) {
            if (handle) {
                WinUsb_Free(handle);
            }
        }
        WinUsb_Free(primary_);
        CloseHandle(file_);
    }

    /**
     * @brief Find and claim the requested primary or associated interface.
     * @param number USB interface number as it appears on the wire.
     * @return Success or the interface discovery failure.
     */
    Result<void> Claim(std::uint8_t number) override {
        if (interfaces_[number]) {
            return Result<void>::Success();
        }
        USB_INTERFACE_DESCRIPTOR description{};
        auto                     candidate = primary_;
        for (int index = -1; index < 255; ++index) {
            if (index >= 0) {
                auto& associated = associated_[static_cast<std::size_t>(index)];
                if (!associated && !WinUsb_GetAssociatedInterface(
                                       primary_, static_cast<UCHAR>(index), &associated)) {
                    return Result<void>::Failure(
                        WindowsError(GetLastError(), "Claim USB interface"));
                }
                candidate = associated;
            }
            if (WinUsb_QueryInterfaceSettings(candidate, 0, &description) &&
                description.bInterfaceNumber == number) {
                const auto result = IndexPipes(candidate);
                if (result) {
                    interfaces_[number] = candidate;
                }
                return result;
            }
        }
        return Result<void>::Failure({ErrorCode::NOT_FOUND, "Claim USB interface"});
    }

    /**
     * @brief Clear pipe lookups and release an associated WinUSB interface.
     * @param number Claimed USB interface number.
     * @return Success.
     */
    Result<void> Release(std::uint8_t number) override {
        const auto candidate = std::exchange(interfaces_[number], nullptr);
        if (candidate) {
            DropPipes(candidate);
            for (auto& handle : associated_) {
                if (handle == candidate) {
                    WinUsb_Free(std::exchange(handle, nullptr));
                    break;
                }
            }
        }
        return Result<void>::Success();
    }

    /**
     * @brief Select an alternate setting and refresh its pipe bindings.
     * @param number Claimed interface number.
     * @param setting Alternate interface setting.
     * @return Native status of the switch and pipe lookup.
     */
    Result<void> SetAlternate(std::uint8_t number, std::uint8_t setting) override {
        const auto handle = interfaces_[number];
        if (!handle) {
            return Result<void>::Failure({ErrorCode::NOT_FOUND, "Set USB alternate setting"});
        }
        if (!WinUsb_SetCurrentAlternateSetting(handle, setting)) {
            return Result<void>::Failure(WindowsError(GetLastError(), "Set USB alternate setting"));
        }
        DropPipes(handle);
        return IndexPipes(handle);
    }

    /**
     * @brief Clear a stalled data pipe.
     * @param endpoint USB address, including direction.
     * @return WinUSB reset status.
     */
    Result<void> ClearHalt(std::uint8_t endpoint) override {
        const auto& pipe = pipes_[PipeSlot(endpoint)];
        if (!pipe.handle_) {
            return Result<void>::Failure({ErrorCode::NOT_FOUND, "Clear USB endpoint halt"});
        }
        return Status(WinUsb_ResetPipe(pipe.handle_, endpoint), "Clear USB endpoint halt");
    }

    /**
     * @brief Transfer bytes using the cached WinUSB pipe and timeout.
     * @param type Bulk or interrupt transfer type.
     * @param endpoint USB pipe address.
     * @param bytes Borrowed transfer storage.
     * @param timeout Wait limit in milliseconds.
     * @return Actual length or failure with any reported progress.
     */
    Result<std::size_t> Transfer(
        TransferType            type,
        std::uint8_t            endpoint,
        std::span<std::uint8_t> bytes,
        unsigned int            timeout) override {
        constexpr auto kOperation = "Transfer USB endpoint data";
        auto&          pipe       = pipes_[PipeSlot(endpoint)];
        if (!pipe.handle_) {
            return Result<std::size_t>::Failure({ErrorCode::NOT_FOUND, kOperation});
        }
        if (static_cast<unsigned int>(pipe.type_) != static_cast<unsigned int>(type)) {
            return Result<std::size_t>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
        }
        if (!pipe.timeout_set_ || pipe.timeout_ != timeout) {
            ULONG value = timeout;
            if (!WinUsb_SetPipePolicy(
                    pipe.handle_, endpoint, PIPE_TRANSFER_TIMEOUT, sizeof(value), &value)) {
                return Result<std::size_t>::Failure(
                    WindowsError(GetLastError(), "Set USB timeout"));
            }
            pipe.timeout_     = value;
            pipe.timeout_set_ = true;
        }
        ULONG      actual = 0;
        const auto length = static_cast<ULONG>(bytes.size());
        const auto success =
            (endpoint & 0x80) != 0
                ? WinUsb_ReadPipe(pipe.handle_, endpoint, bytes.data(), length, &actual, nullptr)
                : WinUsb_WritePipe(pipe.handle_, endpoint, bytes.data(), length, &actual, nullptr);
        if (!success) {
            auto error         = WindowsError(GetLastError(), kOperation);
            error.transferred_ = actual;
            return Result<std::size_t>::Failure(error);
        }
        return Result<std::size_t>::Success(actual);
    }

    /**
     * @brief Issue a WinUSB control request with completion or cancellation before returning.
     * @param request USB setup fields including direction.
     * @param bytes Borrowed USB control data.
     * @param timeout Wait limit in milliseconds. Zero allows an indefinite wait.
     * @return Transferred bytes or an error.
     */
    Result<std::size_t> Control(
        const ControlRequest&   request,
        std::span<std::uint8_t> bytes,
        unsigned int            timeout) override {
        constexpr auto      kOperation = "Transfer USB control request";
        WINUSB_SETUP_PACKET setup{
            request.request_type_,
            request.request_,
            request.value_,
            request.index_,
            static_cast<USHORT>(bytes.size()),
        };
        OVERLAPPED pending{};
        pending.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!pending.hEvent) {
            return Result<std::size_t>::Failure(WindowsError(GetLastError(), kOperation));
        }
        ULONG      actual    = 0;
        const bool immediate = WinUsb_ControlTransfer(
            primary_, setup, bytes.data(), static_cast<ULONG>(bytes.size()), &actual, &pending);
        DWORD error = immediate ? ERROR_SUCCESS : GetLastError();
        if (error == ERROR_IO_PENDING) {
            const auto waited =
                WaitForSingleObject(pending.hEvent, timeout == 0 ? INFINITE : timeout);
            const auto waitError = waited == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
            if (waited != WAIT_OBJECT_0) {
                CancelIoEx(file_, &pending);
            }
            const auto completed = WinUsb_GetOverlappedResult(primary_, &pending, &actual, TRUE);
            error                = waited == WAIT_TIMEOUT    ? ERROR_TIMEOUT
                                   : waited != WAIT_OBJECT_0 ? waitError
                                   : completed               ? ERROR_SUCCESS
                                                             : GetLastError();
        }
        CloseHandle(pending.hEvent);
        if (error != ERROR_SUCCESS) {
            auto failure         = WindowsError(error, kOperation);
            failure.transferred_ = actual;
            return Result<std::size_t>::Failure(failure);
        }
        return Result<std::size_t>::Success(actual);
    }

private:

    /**
     * @brief Discard pipe lookups for one interface.
     * @param owner Interface whose pipes were closed or replaced.
     */
    void DropPipes(WINUSB_INTERFACE_HANDLE owner) {
        for (auto& pipe : pipes_) {
            if (pipe.handle_ == owner) {
                pipe = {};
            }
        }
    }

    /**
     * @brief Populate pipe routing for the selected interface setting.
     * @param owner Open WinUSB interface handle.
     * @return Success or the first WinUSB pipe discovery error.
     */
    Result<void> IndexPipes(WINUSB_INTERFACE_HANDLE owner) {
        UCHAR                    active = 0;
        USB_INTERFACE_DESCRIPTOR interface{};
        if (!WinUsb_GetCurrentAlternateSetting(owner, &active) ||
            !WinUsb_QueryInterfaceSettings(owner, active, &interface)) {
            return Result<void>::Failure(WindowsError(GetLastError(), "Scan USB endpoint pipes"));
        }
        for (UCHAR index = 0; index < interface.bNumEndpoints; ++index) {
            WINUSB_PIPE_INFORMATION pipe{};
            if (!WinUsb_QueryPipe(owner, active, index, &pipe)) {
                const auto error = WindowsError(GetLastError(), "Scan USB endpoint pipes");
                DropPipes(owner);
                return Result<void>::Failure(error);
            }
            if (!IsDataEndpoint(pipe.PipeId)) {
                DropPipes(owner);
                return Result<void>::Failure({ErrorCode::IO, "Scan USB endpoint pipes"});
            }
            pipes_[PipeSlot(pipe.PipeId)] = {
                .handle_ = owner,
                .type_   = static_cast<std::uint8_t>(pipe.PipeType),
            };
        }
        return Result<void>::Success();
    }

    /**
     * @brief File and primary interface acquired during initialization.
     */
    HANDLE                  file_;
    WINUSB_INTERFACE_HANDLE primary_;

    /**
     * @brief Claimed interface and endpoint routing indexed by their USB addresses.
     */
    std::array<WINUSB_INTERFACE_HANDLE, 255> associated_{};
    std::array<WINUSB_INTERFACE_HANDLE, 256> interfaces_{};
    std::array<WinPipe, kPipeSlotCount>      pipes_{};
};

}  // namespace

/**
 * @brief Initialize WinUSB and take ownership of the underlying file.
 * @param file WinUSB-compatible file to adopt.
 * @return Owning connection or a WinUSB error.
 */
Result<std::unique_ptr<Connection>> AdoptWinUsbFile(HANDLE file) {
    WINUSB_INTERFACE_HANDLE primary = nullptr;
    if (!WinUsb_Initialize(file, &primary)) {
        const auto error = WindowsError(GetLastError(), "Initialize WinUSB device");
        CloseHandle(file);
        return Result<std::unique_ptr<Connection>>::Failure(error);
    }
    try {
        return Result<std::unique_ptr<Connection>>::Success(
            std::make_unique<WindowsConnection>(file, primary));
    } catch (...) {
        WinUsb_Free(primary);
        CloseHandle(file);
        throw;
    }
}

/**
 * @brief Duplicate and initialize a WinUSB-compatible file supplied by a host application.
 * @param value Borrowed HANDLE represented as an integer.
 * @return Owning connection or the Win32 duplication or initialization error.
 */
Result<std::unique_ptr<Connection>> Wrap(std::intptr_t value) {
    HANDLE     duplicate = nullptr;
    const auto process   = GetCurrentProcess();
    if (!DuplicateHandle(
            process,
            reinterpret_cast<HANDLE>(value),
            process,
            &duplicate,
            0,
            FALSE,
            DUPLICATE_SAME_ACCESS)) {
        return Result<std::unique_ptr<Connection>>::Failure(
            WindowsError(GetLastError(), "Open USB system handle"));
    }
    return AdoptWinUsbFile(duplicate);
}

}  // namespace XOS::Usb::Detail
