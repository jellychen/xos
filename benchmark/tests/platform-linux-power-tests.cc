/**
 * @file platform-linux-power-tests.cc
 * @brief Verifies Linux power status and action availability with isolated fixtures.
 */

#include "../../common/files/temporary-directory.h"
#include "../../components/platform/adapter.h"
#include "../../components/platform/backend/impls/linux/power-status.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

using namespace XOS::Platform;
namespace fs = std::filesystem;

/**
 * @brief Checks a required property of the returned snapshot.
 * @param condition Property that must hold.
 * @param failure Diagnostic if the property does not hold.
 */
void Require(bool condition, const char* failure) {
    if (!condition) {
        throw std::runtime_error(failure);
    }
}

/**
 * @brief Writes a temporary attribute using the same text interface as sysfs.
 * @param path Attribute path within the temporary fixture.
 * @param value Attribute value without its final newline.
 */
void Write(const fs::path& path, const char* value) {
    std::ofstream file(path);
    file << value << '\n';
    file.close();
    Require(static_cast<bool>(file), "Could not write the power supply fixture");
}

/**
 * @brief Creates an isolated supply entry with its kernel type and scope.
 * @param path Supply directory within the temporary fixture.
 * @param type Value reported by the sysfs type attribute.
 * @param scope Kernel scope of this supply.
 */
void CreateSupply(const fs::path& path, const char* type, const char* scope) {
    fs::create_directory(path);
    Write(path / "type", type);
    Write(path / "scope", scope);
}

/**
 * @brief Reads the production parser against the isolated power-supply directory.
 * @param root Fixture root replacing the platform's sysfs class path.
 * @return Snapshot containing the reported device information.
 */
PowerStatus ReadPower(const fs::path& root) {
    auto result = Internal::ReadLinuxPowerStatus(root);
    if (const auto* error = std::get_if<Error>(&result)) {
        throw std::runtime_error(error->message_);
    }
    return std::get<PowerStatus>(result);
}

/**
 * @brief Verifies that hardware support, authorization and invalid replies stay distinct.
 * @param root Directory for a disposable busctl helper.
 */
void CheckActionAvailability(const fs::path& root) {
    const auto helper = root / "busctl";
    Require(setenv("PATH", root.c_str(), 1) == 0, "Could not isolate helper lookup");
    const auto backend = CreateBackend();
    const auto check   = [&](const char* script, Availability expected) {
        Write(helper, script);
        fs::permissions(helper, fs::perms::owner_exec, fs::perm_options::add);
        Require(backend->Query(PowerAction::SLEEP) == expected, "Unexpected logind availability");
    };
    check("#!/bin/sh\nprintf 's \"yes\"\\n'", Availability::AVAILABLE);
    check("#!/bin/sh\nprintf 's \"challenge\"\\n'", Availability::AUTHORIZATION_REQUIRED);
    check("#!/bin/sh\nprintf 's \"na\"\\n'", Availability::UNSUPPORTED);
    check("#!/bin/sh\nprintf 's \"no\"\\n'", Availability::UNAVAILABLE);
    check("#!/bin/sh\nprintf 's \"yes\" unexpected\\n'", Availability::UNAVAILABLE);
    Require(
        backend->Query(static_cast<ProcessMatch>(-1)) == Availability::UNSUPPORTED,
        "An unknown process match mode must report unsupported");
}

}  // namespace

/**
 * @brief Exercises system charger, peripheral, and incomplete supply states.
 * @return Zero if all snapshots match the known fixtures, or nonzero on failure.
 */
int main() {
    try {
        const auto directory = XOS::Common::TemporaryDirectory::Create();
        Require(static_cast<bool>(directory), "Could not create the power supply fixture");
        const auto& root    = directory.GetValue().Path();
        const auto  battery = root / "BAT0";
        const auto  mains   = root / "AC";
        const auto  usb     = root / "usb-pd";
        CreateSupply(battery, "Battery", "System");
        Write(battery / "present", "1");
        Write(battery / "capacity", "58");
        Write(battery / "status", "Charging");
        CreateSupply(mains, "Mains", "System");
        Write(mains / "online", "0");
        CreateSupply(usb, "USB_PD", "System");
        Write(usb / "online", "2");

        const auto charging = ReadPower(root);
        Require(
            charging.external_power_ == true && charging.source_ == PowerSource::USB,
            "A programmable USB-PD supply must count as online");
        Require(
            charging.battery_present_ == true && charging.battery_percent_ == 58 &&
                charging.charging_ == ChargeState::CHARGING,
            "Reading the charger must preserve the independent battery fields");

        Write(usb / "scope", "Device");
        Write(usb / "online", "1");
        Write(battery / "status", "Discharging");
        const auto onBattery = ReadPower(root);
        Require(
            onBattery.external_power_ == false && onBattery.source_ == PowerSource::BATTERY,
            "A device-scoped supply must not count as host external power");

        Write(usb / "scope", "System");
        fs::remove(usb / "online");
        const auto partial = ReadPower(root);
        Require(
            !partial.external_power_ && partial.source_ == PowerSource::UNKNOWN,
            "An offline input must not mask a different host supply with no reading");

        Write(mains / "online", "1");
        const auto confirmed = ReadPower(root);
        Require(
            confirmed.external_power_ == true && confirmed.source_ == PowerSource::AC,
            "A known online supply must still confirm external power");
        Write(usb / "online", "1");
        const auto multiple = ReadPower(root);
        Require(
            multiple.external_power_ == true && multiple.source_ == PowerSource::UNKNOWN,
            "Multiple online source types must not select one by enumeration order");
        CheckActionAvailability(root);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
