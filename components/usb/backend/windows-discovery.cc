/**
 * @file windows-discovery.cc
 * @brief Discovers USB device nodes with SetupAPI and resolves registered WinUSB interfaces.
 */

#include "descriptor.h"
#include "discovery.h"
#include "windows-connection.h"

#include <algorithm>
#include <array>
#include <cwchar>
#include <string>
#include <cfgmgr32.h>
#include <objbase.h>
#include <optional>
#include <setupapi.h>
#include <string_view>
#include <utility>

namespace XOS::Usb::Detail {
namespace {

using DeviceSet = std::unique_ptr<void, decltype(&SetupDiDestroyDeviceInfoList)>;

constexpr wchar_t UpperAscii(wchar_t ch) noexcept {
    return ch >= L'a' && ch <= L'z' ? static_cast<wchar_t>(ch - L'a' + L'A') : ch;
}

// Match complete PnP fields, independent of the current locale and instance serial.
constexpr std::wstring_view Field(std::wstring_view descriptor, std::wstring_view label) {
    while (!descriptor.empty()) {
        const auto end = descriptor.find_first_of(L"\\&");
        const auto part = descriptor.substr(0, end);
        if (part.size() >= label.size() &&
            std::equal(label.begin(), label.end(), part.begin(),
                       [](wchar_t a, wchar_t b) { return a == UpperAscii(b); })) {
            return part.substr(label.size());
        }
        if (end == descriptor.npos) {
            break;
        }
        descriptor.remove_prefix(end + 1);
    }
    return {};
}

/**
 * @brief Parse the hexadecimal identifier embedded in a PnP instance path.
 * @param instance Device instance string.
 * @param label Case-insensitive PnP field label in uppercase.
 * @return Descriptor identifier, or an empty optional for non-USB devices.
 */
constexpr std::optional<std::uint16_t> ReadId(std::wstring_view instance, std::wstring_view label) {
    const auto field = Field(instance, label);
    if (field.size() != 4) {
        return std::nullopt;
    }
    unsigned int value = 0;
    for (const auto byte : field) {
        const auto character = UpperAscii(byte);
        auto digit = character >= L'0' && character <= L'9'   ? character - L'0'
                     : character >= L'A' && character <= L'F' ? character - L'A' + 10
                                                              : -1;
        if (digit < 0) {
            return std::nullopt;
        }
        value = (value << 4) | static_cast<unsigned int>(digit);
    }
    return static_cast<std::uint16_t>(value);
}

static_assert(ReadId(L"USB\\vid_aBcD&pid_0012", L"VID_") == 0xabcd);
static_assert(!ReadId(L"USB\\XVID_1234&PID_00000", L"VID_"));
static_assert(!ReadId(L"USB\\VID_1234&PID_00000", L"PID_"));
static_assert(Field(L"USB\\VID_1234&PID_abcd&mi_01", L"MI_") == L"01");

/**
 * @brief Open the first WinUSB-compatible device path for a registered interface GUID.
 * @param instance PnP instance ID, including composite interface suffix when present.
 * @param guid Interface class GUID registered by the driver.
 * @return Native owning connection or the error reading or opening the device path.
 */
Result<std::unique_ptr<Connection>> OpenInterface(const wchar_t* instance, const GUID& guid) {
    DeviceSet infos(
        SetupDiGetClassDevsW(&guid, instance, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE),
        &SetupDiDestroyDeviceInfoList);
    if (infos.get() == INVALID_HANDLE_VALUE) {
        const auto error = WindowsError(GetLastError(), "Find WinUSB interface");
        infos.release();
        return Result<std::unique_ptr<Connection>>::Failure(error);
    }
    SP_DEVICE_INTERFACE_DATA entry{};
    entry.cbSize = sizeof(entry);
    if (!SetupDiEnumDeviceInterfaces(infos.get(), nullptr, &guid, 0, &entry)) {
        return Result<std::unique_ptr<Connection>>::Failure(
            WindowsError(GetLastError(), "Find WinUSB interface"));
    }
    DWORD required = 0;
    SetupDiGetDeviceInterfaceDetailW(infos.get(), &entry, nullptr, 0, &required, nullptr);
    if (required < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) {
        return Result<std::unique_ptr<Connection>>::Failure(
            {ErrorCode::IO, "Read WinUSB device path"});
    }
    auto  storage  = std::make_unique<std::byte[]>(required);
    auto* detail   = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.get());
    detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
    if (!SetupDiGetDeviceInterfaceDetailW(
            infos.get(), &entry, detail, required, nullptr, nullptr)) {
        return Result<std::unique_ptr<Connection>>::Failure(
            WindowsError(GetLastError(), "Read WinUSB device path"));
    }
    const auto file = CreateFileW(
        detail->DevicePath,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return Result<std::unique_ptr<Connection>>::Failure(
            WindowsError(GetLastError(), "Open WinUSB device"));
    }
    return AdoptWinUsbFile(file);
}

/**
 * @brief Look up device interface GUIDs configured for a WinUSB driver instance.
 * @param node PnP device node for a USB device or composite function.
 * @return Owning USB connection or the interface discovery error.
 */
Result<std::unique_ptr<Connection>> OpenNode(DEVINST node) {
    std::array<wchar_t, MAX_DEVICE_ID_LEN> instance{};
    if (CM_Get_Device_IDW(node, instance.data(), static_cast<ULONG>(instance.size()), 0) !=
        CR_SUCCESS) {
        return Result<std::unique_ptr<Connection>>::Failure(
            {ErrorCode::DISCONNECTED, "Find WinUSB device instance"});
    }
    std::array<wchar_t, 512> configuredIds{};
    HKEY                     key = nullptr;
    if (CM_Open_DevNode_Key(
            node, KEY_QUERY_VALUE, 0, RegDisposition_OpenExisting, &key, CM_REGISTRY_HARDWARE) ==
        CR_SUCCESS) {
        DWORD size = static_cast<DWORD>(sizeof(configuredIds) - sizeof(wchar_t));
        if (RegGetValueW(
                key,
                nullptr,
                L"DeviceInterfaceGUIDs",
                RRF_RT_REG_MULTI_SZ | RRF_RT_REG_SZ,
                nullptr,
                configuredIds.data(),
                &size) != ERROR_SUCCESS) {
            size = static_cast<DWORD>(sizeof(configuredIds) - sizeof(wchar_t));
            if (RegGetValueW(
                    key,
                    nullptr,
                    L"DeviceInterfaceGUID",
                    RRF_RT_REG_SZ,
                    nullptr,
                    configuredIds.data(),
                    &size) != ERROR_SUCCESS) {
                configuredIds.front() = 0;
            }
        }
        RegCloseKey(key);
    }

    Error failure{ErrorCode::UNSUPPORTED, "Find registered WinUSB interface"};
    for (const wchar_t* text = configuredIds.data(); *text; text += std::wcslen(text) + 1) {
        GUID guid{};
        if (CLSIDFromString(text, &guid) != S_OK) {
            continue;
        }
        auto open = OpenInterface(instance.data(), guid);
        if (open) {
            return open;
        }
        failure = open.GetError();
    }
    return Result<std::unique_ptr<Connection>>::Failure(failure);
}

/**
 * @brief Holds the physical Windows PnP instance for a USB device.
 */
class WindowsDevice final : public DeviceState {
public:

    /**
     * @brief Preserve the USB PnP instance ID for opens after enumeration.
     * @param instance Device instance string to take ownership of.
     */
    explicit WindowsDevice(std::wstring&& instance) noexcept : instance_(std::move(instance)) {
    }

    /**
     * @brief Open the device or the first WinUSB function of a composite device.
     * @return Native connection or the most specific failure when opening its functions.
     */
    Result<std::unique_ptr<Connection>> Open() const override {
        DEVINST root{};
        if (CM_Locate_DevNodeW(
                &root, const_cast<wchar_t*>(instance_.c_str()), CM_LOCATE_DEVNODE_NORMAL) !=
            CR_SUCCESS) {
            return Result<std::unique_ptr<Connection>>::Failure(
                {ErrorCode::DISCONNECTED, "Open Windows USB device"});
        }
        auto direct = OpenNode(root);
        if (direct) {
            return direct;
        }
        auto    failure = direct.GetError();
        DEVINST child{};
        if (CM_Get_Child(&child, root, 0) == CR_SUCCESS) {
            do {
                auto function = OpenNode(child);
                if (function) {
                    return function;
                }
                if (function.GetError().code_ != ErrorCode::UNSUPPORTED) {
                    failure = function.GetError();
                }
            } while (CM_Get_Sibling(&child, child, 0) == CR_SUCCESS);
        }
        return Result<std::unique_ptr<Connection>>::Failure(failure);
    }

    /**
     * @brief Read a configuration from a device available through WinUSB.
     * @param index Zero-based configuration descriptor index.
     * @return Descriptor data or native error.
     */
    Result<std::vector<std::uint8_t>> ConfigurationBytes(std::uint8_t index) const override {
        auto connection = Open();
        if (!connection) {
            return Result<std::vector<std::uint8_t>>::Failure(connection.GetError());
        }
        return ReadConfiguration(*connection.GetValue(), index);
    }

private:

    /**
     * @brief Original PnP instance ID, including the device's OS path identity.
     */
    std::wstring instance_;
};

}  // namespace

/**
 * @brief Report whether the Windows SetupAPI and WinUSB backend is compiled in.
 * @return True.
 */
bool HasNativeBackend() noexcept {
    return true;
}

/**
 * @brief Enumerate present USB PnP nodes, excluding duplicate composite interface children.
 * @param output Caller-owned result storage.
 * @param filter Optional vendor and product IDs for first-match discovery.
 * @param complete Optional output indicating whether enumeration completed without skipped records.
 * @return Success or the platform discovery error.
 */
Result<void> Scan(DiscoveryOutput output, const DeviceFilter* filter, bool* complete) {
    if (complete) {
        *complete = true;
    }

    DeviceSet infos(
        SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES),
        &SetupDiDestroyDeviceInfoList);
    if (infos.get() == INVALID_HANDLE_VALUE) {
        const auto error = WindowsError(GetLastError(), "List USB devices");
        infos.release();
        return Result<void>::Failure(error);
    }
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA entry{};
        entry.cbSize = sizeof(entry);
        if (!SetupDiEnumDeviceInfo(infos.get(), index, &entry)) {
            const auto code = GetLastError();
            if (code != ERROR_NO_MORE_ITEMS) {
                return Result<void>::Failure(WindowsError(code, "List USB devices"));
            }
            break;
        }
        std::array<wchar_t, MAX_DEVICE_ID_LEN> instance{};
        if (!SetupDiGetDeviceInstanceIdW(
                infos.get(),
                &entry,
                instance.data(),
                static_cast<DWORD>(instance.size()),
                nullptr)) {
            if (complete) {
                *complete = false;
            }
            continue;
        }
        const std::wstring_view id(instance.data());
        const auto              descriptor = id.substr(0, id.rfind(L'\\'));
        if (!Field(descriptor, L"MI_").empty()) {
            continue;
        }
        const auto vendor  = ReadId(descriptor, L"VID_");
        const auto product = ReadId(descriptor, L"PID_");
        if (!vendor || !product || (filter && !filter->Matches(*vendor, *product))) {
            continue;
        }
        DeviceInfo info{.vendor_id_ = *vendor, .product_id_ = *product};
        output.Add(DeviceState::Make(info, std::make_shared<WindowsDevice>(std::wstring(id))));
        if (filter) {
            break;
        }
    }
    return Result<void>::Success();
}

}  // namespace XOS::Usb::Detail
