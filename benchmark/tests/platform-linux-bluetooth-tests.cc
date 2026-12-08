/**
 * @file platform-linux-bluetooth-tests.cc
 * @brief Checks the Linux Bluetooth backend with isolated BlueZ command fixtures.
 */

#include "../../components/platform/adapter.h"
#include "../../common/files/temporary-directory.h"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::Platform;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

/**
 * @brief Stops the fixture with a diagnostic for an unexpected Bluetooth result.
 * @param condition Contract under test.
 * @param message Failure diagnostic.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Writes a private local helper or initial fixture state.
 * @param path Destination inside the test directory.
 * @param contents Complete file contents.
 * @param executable Whether to make the file executable by the test user.
 */
void Write(const fs::path& path, std::string_view contents, bool executable = false) {
    std::ofstream file(path);
    file << contents;
    file.close();
    Require(file.good(), "Could not write the isolated BlueZ fixture");
    if (executable) {
        fs::permissions(path, fs::perms::owner_exec, fs::perm_options::add);
    }
}

/**
 * @brief Verifies presence, power requests and actual delivery by the Linux command backend.
 */
void CheckLinuxBluetooth() {
    const auto backend = CreateBackend();
    const auto temp    = std::get<fs::path>(backend->GetDirectory(Directory::TEMPORARY));
    auto       scratch = XOS::Common::TemporaryDirectory::Create(temp);
    Require(static_cast<bool>(scratch), "Could not allocate a BlueZ fixture directory");
    const auto& directory = scratch.GetValue().Path();
    const auto  state     = directory / "state";
    Require(
        setenv("PATH", directory.c_str(), 1) == 0 &&
            setenv("NXR_BLUETOOTH_TEST_STATE", state.c_str(), 1) == 0,
        "Could not isolate BlueZ command lookup");
    Write(state, "absent\n");
    Write(
        directory / "busctl",
        R"(#!/bin/sh
IFS= read -r state < "$NXR_BLUETOOTH_TEST_STATE" || exit 1
case "$3" in
  --list) [ "$state" = absent ] || printf '/org/bluez/hci0\n' ;;
  get-property) printf 'b %s\n' "$state" ;;
  set-property) printf '%s\n' "$9" > "$NXR_BLUETOOTH_TEST_STATE.next"
    /bin/mv -f "$NXR_BLUETOOTH_TEST_STATE.next" "$NXR_BLUETOOTH_TEST_STATE" ;;
  *) exit 1 ;;
esac
)",
        true);
    Write(
        directory / "gdbus",
        R"(#!/bin/sh
previous=
while IFS= read -r state < "$NXR_BLUETOOTH_TEST_STATE"; do
    if [ "$state" != "$previous" ]; then
        printf 'PropertiesChanged\n'
        previous=$state
    fi
    /bin/sleep 0.02
done
)",
        true);
    Require(
        backend->HasBluetooth() == Result<bool>(false),
        "Empty inventory was not reported as absent");
    Write(state, "false\n");
    Require(backend->HasBluetooth() == Result<bool>(true), "A powered-off adapter was lost");

    std::mutex               mutex;
    std::condition_variable  ready;
    std::vector<StatusEvent> events;
    auto                     watch = std::get<StatusSubscription>(backend->SubscribeBluetoothStatus(
        [&](const StatusEvent& event) {
            std::lock_guard lock(mutex);
            events.push_back(event);
            ready.notify_all();
        },
        {.interval_ = std::chrono::milliseconds::max()}));
    const auto               expect = [&](std::size_t index, BluetoothState expected) {
        std::unique_lock lock(mutex);
        Require(
            ready.wait_for(lock, 3s, [&] { return events.size() > index; }),
            "A BlueZ Bluetooth notification did not arrive");
        const auto& event  = events.at(index);
        const auto  status = BluetoothStatus{expected, "hci0"};
        Require(
            event.source_ == ObservationSource::NATIVE_AND_SAMPLED &&
                event.sequence_ == index + 1 && event.current_ == Result<StatusValue>(status),
            "The native event disagreed with the BlueZ switch state");
    };
    expect(0, BluetoothState::OFF);
    Require(
        std::holds_alternative<std::monostate>(backend->SetBluetoothEnabled(true)),
        "BlueZ rejected the enable request");
    expect(1, BluetoothState::ON);
    Require(
        std::holds_alternative<std::monostate>(backend->SetBluetoothEnabled(false)),
        "BlueZ rejected the disable request");
    expect(2, BluetoothState::OFF);
    Require(watch.CancelAndWait(2s), "The Bluetooth event monitor did not drain");
}

}  // namespace

/**
 * @brief Runs the isolated Linux Bluetooth check.
 * @return Zero when all Bluetooth contracts pass.
 */
int main() {
    try {
        CheckLinuxBluetooth();
        std::cout << "Linux Bluetooth presence, control and native wakeups passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
