/**
 * @file input-devices.cc
 * @brief Classifies Linux evdev devices using kernel-provided input capabilities.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"

#include <linux/input-event-codes.h>

#include <charconv>
#include <fstream>
#include <limits>
#include <sstream>

namespace XOS::Platform::Internal {
namespace {

namespace fs = std::filesystem;

/**
 * @brief Reads a kernel sysfs attribute as one record.
 * @param path Sysfs attribute path.
 * @return Reported value or an empty string when the attribute is absent.
 */
std::string ReadAttribute(const fs::path& path) {
    std::ifstream file(path);
    std::string   value;
    std::getline(file, value);
    return value;
}

/**
 * @brief Tests a bit in a native-word bitmap printed most significant word first by input sysfs.
 * @param bitmap Attribute text from the kernel.
 * @param code Input event code or property number.
 * @return Whether the kernel exposed the requested bit.
 */
bool HasBit(const std::string& bitmap, unsigned code) {
    constexpr unsigned         width = std::numeric_limits<unsigned long>::digits;
    std::istringstream         words(bitmap);
    std::vector<unsigned long> values;
    for (std::string word; words >> word;) {
        unsigned long value  = 0;
        const auto    parsed = std::from_chars(word.data(), word.data() + word.size(), value, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != word.data() + word.size()) {
            return false;
        }
        values.push_back(value);
    }
    const auto index = code / width;
    return index < values.size() && (values[values.size() - 1 - index] & (1ul << (code % width)));
}

}  // namespace

/**
 * @brief Enumerates event devices from sysfs without opening their event streams.
 * @return Visible input devices or an error when the device filesystem is inaccessible.
 */
Result<InputDevicesStatus> ReadNativeInputDevices() {
    std::error_code error;
    if (!fs::is_directory("/sys/class", error)) {
        return error ? FileError(error)
                     : Unavailable("The Linux device class filesystem is unavailable");
    }
    InputDevicesStatus snapshot{
        .supported_kinds_ = {
                             InputDeviceKind::KEYBOARD,
                             InputDeviceKind::MOUSE,
                             InputDeviceKind::TOUCHPAD,
                             InputDeviceKind::GAMEPAD}
    };
    fs::directory_iterator entry("/sys/class/input", error);
    if (error == std::errc::no_such_file_or_directory) {
        return snapshot;
    }
    for (; !error && entry != fs::directory_iterator{}; entry.increment(error)) {
        if (!entry->path().filename().native().starts_with("event")) {
            continue;
        }
        const auto device     = entry->path() / "device";
        const auto caps       = device / "capabilities";
        const auto keys       = ReadAttribute(caps / "key");
        const auto relative   = ReadAttribute(caps / "rel");
        const auto absolute   = ReadAttribute(caps / "abs");
        const auto properties = ReadAttribute(device / "properties");
        const auto name       = ReadAttribute(device / "name");
        const auto id         = entry->path().filename().string();
        const auto add        = [&](InputDeviceKind kind) {
            snapshot.devices_.push_back({id, name, kind});
        };
        if (HasBit(keys, KEY_A) && HasBit(keys, KEY_ENTER) && HasBit(keys, KEY_SPACE)) {
            add(InputDeviceKind::KEYBOARD);
        }
        if (HasBit(keys, BTN_MOUSE) && HasBit(relative, REL_X) && HasBit(relative, REL_Y)) {
            add(InputDeviceKind::MOUSE);
        }
        if (HasBit(keys, BTN_TOOL_FINGER) && !HasBit(properties, INPUT_PROP_DIRECT) &&
            (HasBit(absolute, ABS_X) || HasBit(absolute, ABS_MT_POSITION_X))) {
            add(InputDeviceKind::TOUCHPAD);
        }
        if (HasBit(keys, BTN_GAMEPAD) || HasBit(keys, BTN_JOYSTICK) ||
            (HasBit(keys, BTN_DPAD_UP) &&
             (HasBit(absolute, ABS_X) || HasBit(absolute, ABS_HAT0X)))) {
            add(InputDeviceKind::GAMEPAD);
        }
    }
    return error ? Result<InputDevicesStatus>(FileError(error))
                 : Result<InputDevicesStatus>(std::move(snapshot));
}

}  // namespace XOS::Platform::Internal
