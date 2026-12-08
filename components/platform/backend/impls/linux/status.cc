/**
 * @file status.cc
 * @brief Reads Linux system status from kernel and desktop providers.
 */

#include "commands.h"
#include "clipboard-observation.h"
#include "input-method.h"
#include "../../pointer-internal.h"
#include "observation.h"
#include "power-status.h"
#include "../../posix-status.h"
#include "../../status-internal.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace XOS::Platform::Internal {
namespace {

using Path = std::filesystem::path;

/**
 * @brief Reads the first line of a sysfs or configuration value.
 * @param file Local sysfs or configuration file to open.
 * @return The first available text line, or an empty string when it cannot be read.
 */
std::string ReadLine(const Path& file) {
    std::string line;
    std::getline(std::ifstream(file), line);
    return line;
}

/**
 * @brief Parses a complete numeric field reported by a Linux provider.
 * @return Decoded numeric value, absent when the field is invalid.
 */
template <typename T>
std::optional<T> Number(std::string_view text) {
    T          value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

/**
 * @brief Reads desktop trash counts and falls back to the XDG home trash directory.
 * @return Trash status for the visible scope or an error obtaining it.
 */
Result<TrashStatus> LinuxTrash() {
    if (HasLinuxCommand("gio")) {
        auto result = RunLinuxCommand("gio", {"info", "-a", "trash::item-count", "trash:///"});
        if (const auto* output = std::get_if<std::string>(&result)) {
            constexpr std::string_view prefix = "trash::item-count: ";
            const auto                 start  = output->find(prefix);
            if (start != std::string::npos) {
                auto count = std::string_view(*output).substr(start + prefix.size());
                if (auto value =
                        Number<std::uint64_t>(count.substr(0, count.find_first_of("\r\n")))) {
                    return TrashStatus{
                        *value ? TrashState::NON_EMPTY : TrashState::EMPTY,
                        TrashScope::DESKTOP_USER,
                        *value,
                        std::nullopt};
                }
            }
        }
    }
    const auto files = LinuxTrashFiles();
    if (files.empty()) {
        return Unavailable("The XDG data directory is unavailable");
    }
    std::error_code                     error;
    std::filesystem::directory_iterator item(files, error), end;
    if (error == std::errc::no_such_file_or_directory) {
        return TrashStatus{TrashState::EMPTY, TrashScope::HOME_VOLUME, 0, std::nullopt};
    }
    std::uint64_t count = 0;
    while (!error && item != end) {
        ++count;
        item.increment(error);
    }
    if (error) {
        if (count != 0) {
            return TrashStatus{
                TrashState::NON_EMPTY, TrashScope::HOME_VOLUME, std::nullopt, std::nullopt};
        }
        return FileError(error);
    }
    return TrashStatus{
        count ? TrashState::NON_EMPTY : TrashState::EMPTY,
        TrashScope::HOME_VOLUME,
        count,
        std::nullopt};
}

/**
 * @brief Maps the kernel power-supply status text to a portable charging state.
 * @return Portable state mapped from the battery provider.
 * @param value Status text returned by the kernel battery provider.
 */
ChargeState BatteryState(std::string_view value) {
    if (value == "Charging") {
        return ChargeState::CHARGING;
    }
    if (value == "Discharging") {
        return ChargeState::DISCHARGING;
    }
    if (value == "Full") {
        return ChargeState::FULL;
    }
    if (value == "Not charging") {
        return ChargeState::NOT_CHARGING;
    }
    return ChargeState::UNKNOWN;
}

/**
 * @brief Maps a Linux supply type to an external power source.
 * @param type Value reported by the kernel type attribute.
 * @return The external source kind or UNKNOWN when the entry is not a recognized input.
 */
PowerSource ExternalSource(std::string_view type) {
    if (type == "Mains") {
        return PowerSource::AC;
    }
    if (type.starts_with("USB")) {
        return PowerSource::USB;
    }
    if (type == "Wireless") {
        return PowerSource::WIRELESS;
    }
    if (type == "UPS") {
        return PowerSource::UPS;
    }
    return PowerSource::UNKNOWN;
}

/**
 * @brief Finds the object path of a local BlueZ Bluetooth adapter.
 * @return The selected adapter path, no adapter, or a provider error.
 */
Result<std::optional<std::string>> BluezAdapter() {
    auto tree =
        RunLinuxCommand("busctl", {"--system", "--timeout=2s", "--list", "tree", "org.bluez"});
    if (auto* error = std::get_if<Error>(&tree)) {
        return *error;
    }
    std::istringstream lines(std::get<std::string>(tree));
    std::string        line;
    while (lines >> line) {
        if (line.starts_with("/org/bluez/hci") && line.size() > 14 &&
            line.find_first_not_of("0123456789", 14) == std::string::npos) {
            return std::move(line);
        }
    }
    return std::nullopt;
}

/**
 * @brief Uses BlueZ inventory to check for an adapter even when its power state is inaccessible.
 * @return Adapter presence or the inventory provider error.
 */
Result<bool> LinuxHasBluetooth() {
    auto adapter = BluezAdapter();
    if (auto* error = std::get_if<Error>(&adapter)) {
        return std::move(*error);
    }
    return std::get<std::optional<std::string>>(adapter).has_value();
}

/**
 * @brief Reads the adapter power flag from the local BlueZ service.
 * @return Bluetooth status or an error obtaining it.
 */
Result<BluetoothStatus> LinuxBluetooth() {
    auto adapter = BluezAdapter();
    if (const auto* error = std::get_if<Error>(&adapter)) {
        return *error;
    }
    const auto& path = std::get<std::optional<std::string>>(adapter);
    if (!path) {
        return BluetoothStatus{BluetoothState::NOT_PRESENT, {}};
    }
    auto result = RunLinuxCommand(
        "busctl",
        {"--system",
         "--timeout=2s",
         "get-property",
         "org.bluez",
         *path,
         "org.bluez.Adapter1",
         "Powered"});
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& reply = std::get<std::string>(result);
    if (reply != "b true\n" && reply != "b false\n") {
        return Unavailable("BlueZ did not report the Bluetooth power state");
    }
    return BluetoothStatus{
        reply == "b true\n" ? BluetoothState::ON : BluetoothState::OFF,
        path->substr(path->rfind('/') + 1)};
}

/**
 * @brief Translates a completed Linux helper command into a portable action result.
 * @param name Name of the object looked up by the operation.
 * @param args Arguments passed directly to the native helper.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult CommandAction(std::string_view name, const std::vector<std::string>& args) {
    auto result = RunLinuxCommand(name, args);
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    return std::monostate{};
}

/**
 * @brief Requests a change to the local BlueZ adapter power property.
 * @param enabled Whether the requested setting should be enabled.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult LinuxSetBluetooth(bool enabled) {
    auto adapter = BluezAdapter();
    if (const auto* error = std::get_if<Error>(&adapter)) {
        return *error;
    }
    const auto& path = std::get<std::optional<std::string>>(adapter);
    if (!path) {
        return Unavailable("No BlueZ Bluetooth adapter");
    }
    return CommandAction(
        "busctl",
        {"--system",
         "--timeout=2s",
         "set-property",
         "org.bluez",
         *path,
         "org.bluez.Adapter1",
         "Powered",
         "b",
         enabled ? "true" : "false"});
}

/**
 * @brief Reads the default output through a PulseAudio-compatible sound server.
 * @return A volume snapshot or failure when the server does not expose a default sink.
 */
Result<AudioStatus> ReadPulseAudio() {
    const auto  name   = RunLinuxCommand("pactl", {"get-default-sink"});
    const auto* output = std::get_if<std::string>(&name);
    if (!output) {
        return std::get<Error>(name);
    }
    const auto end = output->find_last_not_of(" \r\n\t");
    if (end == std::string::npos || !ValidNativeText(*output)) {
        return Unavailable("The audio service did not report a default output");
    }
    const auto  sink   = output->substr(0, end + 1);
    const auto  volume = RunLinuxCommand("pactl", {"get-sink-volume", sink});
    const auto* detail = std::get_if<std::string>(&volume);
    if (!detail) {
        return std::get<Error>(volume);
    }
    // The C-locale response supplies one percentage per channel.
    AudioStatus status;
    status.output_ = sink;
    for (auto end = detail->find('%'); end != std::string::npos; end = detail->find('%', end + 1)) {
        auto start = end;
        while (start != 0 && (*detail)[start - 1] >= '0' && (*detail)[start - 1] <= '9') {
            --start;
        }
        int        level  = 0;
        const auto parsed = std::from_chars(detail->data() + start, detail->data() + end, level);
        if (parsed.ec == std::errc{}) {
            status.volume_percent_ =
                std::max(status.volume_percent_.value_or(0), std::min(level, 100));
        }
    }
    if (!status.volume_percent_) {
        return Unavailable("The audio service did not report a valid output volume");
    }
    const auto mute = RunLinuxCommand("pactl", {"get-sink-mute", sink});
    if (const auto* hasMute = std::get_if<std::string>(&mute)) {
        if (hasMute->starts_with("Mute: yes")) {
            status.muted_ = true;
        } else if (hasMute->starts_with("Mute: no")) {
            status.muted_ = false;
        }
    }
    return status;
}

/**
 * @brief Reads volume and mute from PulseAudio or the current WirePlumber default sink.
 * @return Output audio state or an error obtaining it.
 */
Result<AudioStatus> LinuxAudio() {
    if (HasLinuxCommand("pactl")) {
        auto pulse = ReadPulseAudio();
        if (std::holds_alternative<AudioStatus>(pulse) || !HasLinuxCommand("wpctl")) {
            return pulse;
        }
    }
    auto result = RunLinuxCommand("wpctl", {"get-volume", "@DEFAULT_AUDIO_SINK@"});
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    std::istringstream tokens(std::get<std::string>(result));
    tokens.imbue(std::locale::classic());
    std::string prefix, flag;
    double      level = 0;
    if (!(tokens >> prefix >> level) || prefix != "Volume:" || !std::isfinite(level) || level < 0) {
        return Unavailable("The audio service did not report a valid output volume");
    }
    tokens >> flag;
    AudioStatus audio;
    audio.volume_percent_ = ValidPercent(std::lround(std::min(level, 1.0) * 100));
    audio.muted_          = flag == "[MUTED]";
    return audio;
}

/**
 * @brief Applies an output level to the default audio sink.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult LinuxSetVolume(int percent) {
    if (HasLinuxCommand("pactl")) {
        auto pulse = CommandAction(
            "pactl", {"set-sink-volume", "@DEFAULT_SINK@", std::to_string(percent) + "%"});
        if (std::holds_alternative<std::monostate>(pulse) || !HasLinuxCommand("wpctl")) {
            return pulse;
        }
    }
    return CommandAction(
        "wpctl", {"set-volume", "@DEFAULT_AUDIO_SINK@", std::to_string(percent) + "%"});
}

/**
 * @brief Updates the default output sink mute state.
 * @param muted Whether the output should be muted.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult LinuxSetMute(bool muted) {
    if (HasLinuxCommand("pactl")) {
        auto pulse = CommandAction("pactl", {"set-sink-mute", "@DEFAULT_SINK@", muted ? "1" : "0"});
        if (std::holds_alternative<std::monostate>(pulse) || !HasLinuxCommand("wpctl")) {
            return pulse;
        }
    }
    return CommandAction("wpctl", {"set-mute", "@DEFAULT_AUDIO_SINK@", muted ? "1" : "0"});
}

/**
 * @brief Reads local Wi-Fi state and link metrics exposed by NetworkManager.
 * @return Local Wi-Fi link information or an error obtaining it.
 */
Result<WifiStatus> LinuxWifi() {
    auto radio = RunLinuxCommand("nmcli", {"-t", "-f", "WIFI", "general"});
    if (const auto* error = std::get_if<Error>(&radio)) {
        return *error;
    }
    WifiStatus  status;
    const auto& state = std::get<std::string>(radio);
    if (state == "enabled\n" || state == "disabled\n") {
        status.enabled_ = state == "enabled\n";
    }
    if (status.enabled_ == false) {
        status.connected_ = false;
        return status;
    }
    auto links = RunLinuxCommand(
        "nmcli", {"-t", "-f", "IN-USE,SIGNAL,SSID", "device", "wifi", "list", "--rescan", "no"});
    if (const auto* error = std::get_if<Error>(&links)) {
        return *error;
    }
    std::istringstream lines(std::get<std::string>(links));
    std::string        line;
    status.connected_ = false;
    while (std::getline(lines, line)) {
        if (!line.starts_with("*:")) {
            continue;
        }
        status.connected_    = true;
        const auto separator = line.find(':', 2);
        if (separator == std::string::npos) {
            break;
        }
        if (auto strength = Number<int>(std::string_view(line).substr(2, separator - 2))) {
            status.quality_percent_ = ValidPercent(*strength);
        }
        std::string ssid;
        for (auto i = separator + 1; i < line.size(); ++i) {
            if (line[i] == '\\' && i + 1 < line.size()) {
                ++i;
            }
            ssid += line[i];
        }
        if (!ssid.empty() && ssid != "--") {
            status.ssid_ = std::move(ssid);
        }
        break;
    }
    return status;
}

struct Backlight {
    Path path_;
    int  current_;
    int  maximum_;
};

/**
 * @brief Selects a usable sysfs backlight and its supported numeric range.
 * @return The selected backlight and its range or an availability error.
 */
Result<Backlight> LinuxBacklight() {
    std::vector<Path>                   devices;
    std::error_code                     error;
    std::filesystem::directory_iterator item("/sys/class/backlight", error), end;
    while (!error && item != end) {
        devices.push_back(item->path());
        item.increment(error);
    }
    if (error) {
        return FileError(error);
    }
    std::sort(devices.begin(), devices.end());
    for (const auto& path : devices) {
        const auto maximum = Number<int>(ReadLine(path / "max_brightness"));
        auto       current = Number<int>(ReadLine(path / "actual_brightness"));
        if (!current) {
            current = Number<int>(ReadLine(path / "brightness"));
        }
        if (maximum && *maximum > 0 && current && *current >= 0 && *current <= *maximum) {
            return Backlight{path, *current, *maximum};
        }
    }
    return Unavailable("No Linux backlight device");
}

/**
 * @brief Normalizes the selected backlight level to a percentage.
 * @return Display state or an error obtaining it.
 */
Result<DisplayStatus> LinuxDisplay() {
    auto result = LinuxBacklight();
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& backlight = std::get<Backlight>(result);
    return DisplayStatus{
        ValidPercent(std::lround(backlight.current_ * 100.0 / backlight.maximum_)),
        backlight.path_.filename().string(),
        false};
}

/**
 * @brief Applies the requested percentage to the selected sysfs backlight.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult LinuxSetBrightness(int percent) {
    auto result = LinuxBacklight();
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto&   backlight = std::get<Backlight>(result);
    std::ofstream target(backlight.path_ / "brightness");
    if (!(target << std::lround(backlight.maximum_ * (percent / 100.0)) << std::endl)) {
        return FileError({errno ? errno : EIO, std::generic_category()});
    }
    return std::monostate{};
}

/**
 * @brief Checks which status controls the local desktop and kernel providers expose.
 * @param control Native system control to check or invoke.
 * @return Current service availability, including permission or support limits.
 */
Availability LinuxControl(SystemControl control) {
    switch (control) {
    case SystemControl::CLIPBOARD_TEXT:    return LinuxClipboardWriteAvailability();
    case SystemControl::ENABLE_BLUETOOTH:
    case SystemControl::DISABLE_BLUETOOTH: {
        const auto result = LinuxHasBluetooth();
        if (const auto* error = std::get_if<Error>(&result)) {
            return ErrorAvailability(*error);
        }
        return std::get<bool>(result) ? Availability::AVAILABLE : Availability::UNAVAILABLE;
    }
    case SystemControl::OUTPUT_VOLUME:
    case SystemControl::OUTPUT_MUTE:   {
        auto        result = LinuxAudio();
        const auto* error  = std::get_if<Error>(&result);
        return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
    }
    case SystemControl::BRIGHTNESS: {
        auto result = LinuxBacklight();
        if (const auto* error = std::get_if<Error>(&result)) {
            return ErrorAvailability(*error);
        }
        const auto file = std::get<Backlight>(result).path_ / "brightness";
        return access(file.c_str(), W_OK) == 0
                   ? Availability::AVAILABLE
                   : ErrorAvailability(FileError({errno, std::generic_category()}));
    }
    default: return Availability::UNSUPPORTED;
    }
}

}  // namespace

/**
 * @brief Combines the available battery and external power-supply readings.
 * @param supplies Directory containing Linux power supply entries.
 * @return The battery and power snapshot or the provider error.
 */
Result<PowerStatus> ReadLinuxPowerStatus(const std::filesystem::path& supplies) {
    PowerStatus                         power;
    std::error_code                     error;
    std::filesystem::directory_iterator device(supplies, error), end;
    unsigned                            batteries       = 0;
    bool                                offlineInput    = false;
    bool                                incompleteInput = false;
    for (; !error && device != end; device.increment(error)) {
        const auto path = device->path();
        if (ReadLine(path / "scope") == "Device") {
            // A peripheral's power supplies do not indicate whether the host is plugged in.
            continue;
        }
        const auto type = ReadLine(path / "type");
        if (type == "Battery") {
            if (ReadLine(path / "present") != "0") {
                ++batteries;
                if (auto level = Number<int>(ReadLine(path / "capacity"))) {
                    power.battery_percent_ = ValidPercent(*level);
                }
                power.charging_ = BatteryState(ReadLine(path / "status"));
            }
            continue;
        }

        const auto source = ExternalSource(type);
        if (source == PowerSource::UNKNOWN) {
            continue;
        }
        const auto online = ReadLine(path / "online");
        // The sysfs ABI uses 1 for fixed-voltage input and 2 for programmable input.
        if (online == "1" || online == "2") {
            if (power.external_power_ != true) {
                power.source_ = source;
            } else if (power.source_ != source) {
                power.source_ = PowerSource::UNKNOWN;
            }
            power.external_power_ = true;
        } else if (online == "0") {
            offlineInput = true;
        } else {
            incompleteInput = true;
        }
    }
    if (error) {
        return FileError(error);
    }
    if (!power.external_power_.has_value() && offlineInput && !incompleteInput) {
        power.external_power_ = false;
    }
    power.battery_present_ = batteries != 0;
    if (batteries > 1) {
        power.battery_percent_ = std::nullopt;
        power.charging_        = ChargeState::UNKNOWN;
    }
    if (power.source_ == PowerSource::UNKNOWN && batteries && power.external_power_ == false) {
        power.source_ = PowerSource::BATTERY;
    }
    return power;
}

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .trash_                  = LinuxTrash,
        .power_                  = [] { return ReadLinuxPowerStatus("/sys/class/power_supply"); },
        .clock_                  = PosixClockStatus,
        .bluetooth_              = LinuxBluetooth,
        .audio_                  = LinuxAudio,
        .wifi_                   = LinuxWifi,
        .display_                = LinuxDisplay,
        .control_                = LinuxControl,
        .set_bluetooth_          = LinuxSetBluetooth,
        .set_volume_             = LinuxSetVolume,
        .set_mute_               = LinuxSetMute,
        .set_brightness_         = LinuxSetBrightness,
        .pointer_                = ReadNativePointerPosition,
        .status_source_          = LinuxObservationSource,
        .observe_                = ObserveLinuxStatus,
        .clipboard_              = ReadNativeClipboardStatus,
        .read_clipboard_         = ReadNativeClipboardText,
        .write_clipboard_        = WriteNativeClipboardText,
        .usb_                    = ReadNativeUsbStatus,
        .audio_devices_          = ReadNativeAudioDevices,
        .clipboard_availability_ = LinuxClipboardStatusAvailability,
        .supports_status_ =
            [](StatusTopic topic) {
                if (topic == StatusTopic::INPUT_METHOD) {
                    return HasLinuxInputMethodProvider();
                }
                return topic != StatusTopic::POINTER || HasLinuxPointerSupport();
            },
        .network_interfaces_ = NativeNetworkInterfaceReader(),
        .input_method_       = ReadLinuxInputMethod,
        .has_bluetooth_      = LinuxHasBluetooth};
    return adapter;
}

}  // namespace XOS::Platform::Internal
