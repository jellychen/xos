/**
 * @file network-windows.cc
 * @brief Owns a Wintun adapter and a bounded packet session on Windows.
 */

#include "network-backend.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cstring>
#include <string>
#include <utility>

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif

#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

namespace XOS::NetProxy::Detail {
namespace {

/**
 * @brief Wintun ring capacity in bytes. The driver requires a power of two.
 */
constexpr DWORD kRingCapacity = 4U * 1024U * 1024U;

/**
 * @brief Upper bound on an IP packet supported by the Wintun API.
 */
constexpr std::size_t kWintunPacketLimit = 65535;

/**
 * @brief Convert a Win32 last-error value to the native system error category.
 * @return Last error captured before cleanup can change it.
 */
std::error_code LastError() noexcept {
    return {static_cast<int>(GetLastError()), std::system_category()};
}

/**
 * @brief Configure the optional connected subnet and the adapter MTU.
 * @param luid Identifier of the newly created Wintun adapter.
 * @param options Requested MTU and optional numeric CIDR address.
 * @return Success or a native error. Adapter destruction rolls back its settings on error.
 * @throws std::bad_alloc If copying the address fails.
 */
std::error_code Configure(const NET_LUID& luid, const NetworkOptions& options) {
    MIB_UNICASTIPADDRESS_ROW address{};
    InitializeUnicastIpAddressEntry(&address);
    address.InterfaceLuid = luid;
    if (!options.address_.empty()) {
        const auto slash = options.address_.find('/');
        if (slash == std::string::npos) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        const auto host   = options.address_.substr(0, slash);
        const auto end    = options.address_.data() + options.address_.size();
        unsigned   prefix = 0;
        const auto parsed = std::from_chars(options.address_.data() + slash + 1, end, prefix);
        const bool ipv6   = host.find(':') != std::string::npos;
        const int  family = ipv6 ? AF_INET6 : AF_INET;
        auto*      bytes  = ipv6 ? static_cast<void*>(&address.Address.Ipv6.sin6_addr)
                                 : static_cast<void*>(&address.Address.Ipv4.sin_addr);
        if (parsed.ec != std::errc{} || parsed.ptr != end || prefix == 0 ||
            prefix > (ipv6 ? 128U : 32U) || InetPtonA(family, host.c_str(), bytes) != 1) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        address.Address.si_family  = static_cast<ADDRESS_FAMILY>(family);
        address.OnLinkPrefixLength = static_cast<UINT8>(prefix);
    }

    // Configure each enabled address family before publishing the interface to the caller.
    bool configured = false;
    for (const int family : {AF_INET, AF_INET6}) {
        MIB_IPINTERFACE_ROW row{};
        InitializeIpInterfaceEntry(&row);
        row.InterfaceLuid     = luid;
        row.Family            = static_cast<ADDRESS_FAMILY>(family);
        const auto readStatus = GetIpInterfaceEntry(&row);
        if (readStatus == ERROR_NOT_FOUND && row.Family != address.Address.si_family) {
            continue;
        }
        if (readStatus != NO_ERROR) {
            return {static_cast<int>(readStatus), std::system_category()};
        }
        row.NlMtu              = options.mtu_;
        const auto writeStatus = SetIpInterfaceEntry(&row);
        if (writeStatus != NO_ERROR) {
            return {static_cast<int>(writeStatus), std::system_category()};
        }
        configured = true;
    }
    if (!configured) {
        return std::make_error_code(std::errc::no_such_device);
    }
    if (!options.address_.empty()) {
        const auto status = CreateUnicastIpAddressEntry(&address);
        return {static_cast<int>(status), std::system_category()};
    }
    return {};
}

/**
 * @brief Owns the loaded Wintun library, adapter and packet rings in dependency order.
 */
class WintunDevice final : public PacketDevice {
public:

    /**
     * @brief Store a display name before acquiring Windows resources.
     * @param name Name of the new adapter.
     */
    explicit WintunDevice(const std::string& name) : name_(name) {
    }

    /**
     * @brief End the session, remove the adapter and unload the library.
     */
    ~WintunDevice() override {
        if (session_ != nullptr) {
            end_(session_);
        }
        if (adapter_ != nullptr) {
            close_(adapter_);
        }
        if (module_ != nullptr) {
            FreeLibrary(module_);
        }
    }

    /**
     * @brief Load a trusted driver DLL and start a private adapter session.
     * @param options Absolute DLL path, MTU and optional CIDR address.
     * @return Success or a driver, privilege, or interface configuration error.
     * @throws std::bad_alloc If converting the adapter name or address requires storage.
     */
    [[nodiscard]] std::error_code Start(const NetworkOptions& options) {
        // Search only protected system directories and the explicitly selected DLL directory.
        module_ = LoadLibraryExW(
            options.driver_path_.c_str(),
            nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module_ == nullptr) {
            return LastError();
        }
        if (!Load(create_, "WintunCreateAdapter") || !Load(close_, "WintunCloseAdapter") ||
            !Load(get_luid_, "WintunGetAdapterLuid") || !Load(start_, "WintunStartSession") ||
            !Load(end_, "WintunEndSession") || !Load(wait_event_, "WintunGetReadWaitEvent") ||
            !Load(receive_, "WintunReceivePacket") ||
            !Load(release_, "WintunReleaseReceivePacket") ||
            !Load(allocate_, "WintunAllocateSendPacket") || !Load(send_, "WintunSendPacket")) {
            return LastError();
        }

        const int length =
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name_.c_str(), -1, nullptr, 0);
        if (length <= 0) {
            return LastError();
        }
        std::wstring wide(static_cast<std::size_t>(length), L'\0');
        if (MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, name_.c_str(), -1, wide.data(), length) == 0) {
            return LastError();
        }
        adapter_ = create_(wide.c_str(), L"XOS", nullptr);
        if (adapter_ == nullptr) {
            return LastError();
        }

        NET_LUID luid{};
        get_luid_(adapter_, &luid);
        if (const auto error = Configure(luid, options); error) {
            return error;
        }

        session_ = start_(adapter_, kRingCapacity);
        return session_ == nullptr ? LastError() : std::error_code{};
    }

    /**
     * @brief Return the logical adapter name.
     * @return View valid while this device lives.
     */
    [[nodiscard]] std::string_view GetName() const noexcept override {
        return name_;
    }

    /**
     * @brief Expose Wintun's native receive event.
     * @param write Select write readiness, which Wintun does not expose.
     * @return Borrowed event or -1 if this direction has no notification.
     */
    [[nodiscard]] std::intptr_t GetReadinessSource(bool write) const noexcept override {
        if (write) {
            return -1;
        }
        const auto event = wait_event_(session_);
        return event ? reinterpret_cast<std::intptr_t>(event) : -1;
    }

    /**
     * @brief Read one complete packet from the driver receive ring.
     * @param buffer Destination for the packet.
     * @param deadline Latest time to wait for an incoming packet.
     * @return Packet size, timeout, or native driver failure.
     */
    [[nodiscard]] Result<std::size_t> ReadPacket(
        std::span<std::byte> buffer,
        Common::Deadline     deadline) noexcept override {
        using namespace std::chrono;
        for (;;) {
            DWORD size = 0;
            if (auto* packet = receive_(session_, &size); packet != nullptr) {
                if (size > buffer.size()) {
                    release_(session_, packet);
                    return Result<std::size_t>::Failure(
                        std::make_error_code(std::errc::message_size));
                }
                std::memcpy(buffer.data(), packet, size);
                release_(session_, packet);
                return Result<std::size_t>::Success(size);
            }
            const auto error = GetLastError();
            if (error != ERROR_NO_MORE_ITEMS) {
                return Result<std::size_t>::Failure(
                    std::error_code(static_cast<int>(error), std::system_category()));
            }
            if (deadline.IsExpired()) {
                return Result<std::size_t>::Failure(std::make_error_code(std::errc::timed_out));
            }
            const auto interval = std::min(
                deadline.Remaining(),
                duration_cast<Common::Deadline::Duration>(milliseconds(INFINITE - 1)));
            const auto timeout = static_cast<DWORD>(ceil<milliseconds>(interval).count());
            if (WaitForSingleObject(wait_event_(session_), timeout) == WAIT_FAILED) {
                return Result<std::size_t>::Failure(LastError());
            }
        }
    }

    /**
     * @brief Deliver one IP packet using the driver send ring.
     * @param packet Complete packet borrowed during the copy.
     * @param deadline Latest time to wait for free ring space.
     * @return Success, timeout, or native driver failure.
     */
    [[nodiscard]] Result<void> WritePacket(
        std::span<const std::byte> packet,
        Common::Deadline           deadline) noexcept override {
        if (packet.size() > kWintunPacketLimit) {
            return Result<void>::Failure(std::make_error_code(std::errc::message_size));
        }
        for (;;) {
            if (auto* target = allocate_(session_, static_cast<DWORD>(packet.size())); target) {
                std::memcpy(target, packet.data(), packet.size());
                send_(session_, target);
                return Result<void>::Success();
            }
            const auto error = GetLastError();
            if (error != ERROR_BUFFER_OVERFLOW) {
                return Result<void>::Failure(
                    std::error_code(static_cast<int>(error), std::system_category()));
            }
            if (deadline.IsExpired()) {
                return Result<void>::Failure(std::make_error_code(std::errc::timed_out));
            }

            // Wintun supplies a receive event only. Yield while the send ring is full.
            Sleep(1);
        }
    }

private:

    /**
     * @brief Resolve an entry point from the explicitly loaded library.
     * @tparam Function Windows function pointer type matching the Wintun ABI.
     * @param destination Slot to receive the function pointer.
     * @param name Export name required by this backend.
     * @return True if the DLL exports the required function.
     */
    template <class Function>
    bool Load(Function& destination, const char* name) noexcept {
        destination = std::bit_cast<Function>(GetProcAddress(module_, name));
        return destination != nullptr;
    }

    /**
     * @brief Owns the module and resources released through its API.
     */
    HMODULE module_  = nullptr;
    void*   adapter_ = nullptr;
    void*   session_ = nullptr;

    /**
     * @brief Loaded Wintun functions for adapter creation and configuration.
     */
    void*(WINAPI* create_)(LPCWSTR, LPCWSTR, const GUID*) = nullptr;
    void(WINAPI* close_)(void*)                           = nullptr;
    void(WINAPI* get_luid_)(void*, NET_LUID*)             = nullptr;

    /**
     * @brief Loaded Wintun functions for packet session ownership and readiness.
     */
    void*(WINAPI* start_)(void*, DWORD) = nullptr;
    void(WINAPI* end_)(void*)           = nullptr;
    HANDLE(WINAPI* wait_event_)(void*)  = nullptr;

    /**
     * @brief Loaded Wintun functions for receiving and sending packets.
     */
    BYTE*(WINAPI* receive_)(void*, DWORD*)     = nullptr;
    void(WINAPI* release_)(void*, const BYTE*) = nullptr;
    BYTE*(WINAPI* allocate_)(void*, DWORD)     = nullptr;
    void(WINAPI* send_)(void*, const BYTE*)    = nullptr;

    /**
     * @brief Logical interface name returned to the caller.
     */
    std::string name_;
};

}  // namespace

/**
 * @brief Report that this build can use Wintun.
 * @return True. An application must provide a driver DLL and run with sufficient privileges.
 */
bool SupportsVirtualNetwork() noexcept {
    return true;
}

/**
 * @brief Create a new Wintun adapter using a trusted absolute DLL path.
 * @param options Requested adapter settings and absolute driver path.
 * @return Owned adapter or a validation or driver error.
 * @throws std::bad_alloc If device allocation fails.
 */
Result<std::unique_ptr<PacketDevice>> OpenVirtualNetwork(const NetworkOptions& options) {
    using DeviceResult = Result<std::unique_ptr<PacketDevice>>;
    if (options.driver_path_.empty() || !options.driver_path_.is_absolute() ||
        options.driver_path_.native().find(L'\0') != std::wstring::npos ||
        options.name_.size() > 127) {
        return DeviceResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    auto device = std::make_unique<WintunDevice>(
        options.name_.empty() ? "XOS Virtual Network" : options.name_);
    if (const auto error = device->Start(options); error) {
        return DeviceResult::Failure(error);
    }
    return DeviceResult::Success(std::move(device));
}

}  // namespace XOS::NetProxy::Detail
