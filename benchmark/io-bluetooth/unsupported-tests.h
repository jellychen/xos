/**
 * @file unsupported-tests.h
 * @brief Verifies the complete default client contract without a native Bluetooth backend.
 */

#ifndef XOS_BENCHMARK_IO_BLUETOOTH_UNSUPPORTED_TESTS_H
#define XOS_BENCHMARK_IO_BLUETOOTH_UNSUPPORTED_TESTS_H

#include "components/io-bluetooth/bluetooth.h"

#include <cstdio>
#include <cstdlib>

namespace {

/**
 * @brief Checks a failed operation without requiring exceptions or a test framework.
 * @tparam T Successful payload type.
 * @param result Completed client operation.
 * @param operation Name used to diagnose failures.
 */
template <typename T>
void CheckUnsupported(const XOS::Bluetooth::Result<T>& result, const char* operation) {
    if (result || result.GetError() != XOS::Bluetooth::Error::UNSUPPORTED ||
        result.Message().empty()) {
        std::fprintf(stderr, "%s did not return UNSUPPORTED\n", operation);
        std::abort();
    }
}

/**
 * @brief Checks that a missing transport never creates pending work.
 * @tparam T Bluetooth operation result.
 * @param future Future returned by the client.
 * @param operation Name used to diagnose failures.
 */
template <typename T>
void CheckUnsupported(XOS::Bluetooth::Future<T>&& future, const char* operation) {
    if (!future.valid() ||
        future.wait_for(std::chrono::milliseconds(0)) != XOS::Bluetooth::FutureStatus::ready) {
        std::fprintf(stderr, "%s did not finish immediately\n", operation);
        std::abort();
    }
    CheckUnsupported(future.get(), operation);
    if (future.valid()) {
        std::fprintf(stderr, "%s did not consume its result\n", operation);
        std::abort();
    }
}

/**
 * @brief Exercises all public operations on the default unsupported client.
 */
[[maybe_unused]] void CheckUnsupportedClient() {
    using namespace XOS::Bluetooth;
    static_assert(noexcept(IsCurrentSystemSupported()));
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        std::fprintf(stderr, "unexpected native Bluetooth capability\n");
        std::abort();
    }

    /*
     * Nonempty identifiers make these calls valid on a working transport.
     * An empty scan result also checks that missing support takes precedence.
     */
    Client client;
    Device device;
    device.id_ = "device";
    CheckUnsupported(client.GetStatus(), "GetStatus");
    CheckUnsupported(client.GetStatusAsync(), "GetStatusAsync");
    CheckUnsupported(client.Scan(), "Scan");
    CheckUnsupported(client.ScanAsync(), "ScanAsync");
    CheckUnsupported(client.ScanForService("180F"), "ScanForService");
    CheckUnsupported(client.ScanForServiceAsync("180F"), "ScanForServiceAsync");
    CheckUnsupported(client.Connect(device), "Connect");
    CheckUnsupported(client.ConnectAsync(device), "ConnectAsync");
    CheckUnsupported(client.Connect({}), "Connect empty device");
    CheckUnsupported(client.ConnectToService("180F"), "ConnectToService");
    CheckUnsupported(client.ConnectToServiceAsync("180F"), "ConnectToServiceAsync");
    CheckUnsupported(client.GetServices(), "GetServices");
    CheckUnsupported(client.GetServicesAsync(), "GetServicesAsync");
    CheckUnsupported(client.Read("2A19"), "Read");
    CheckUnsupported(client.ReadAsync("2A19"), "ReadAsync");
    CheckUnsupported(client.Read("180F", "2A19"), "Read explicit service");
    CheckUnsupported(client.ReadAsync("180F", "2A19"), "ReadAsync explicit service");
    CheckUnsupported(client.Write("2A19", {1}), "Write");
    CheckUnsupported(client.WriteAsync("2A19", {1}), "WriteAsync");
    CheckUnsupported(client.Write("180F", "2A19", Bytes{1}), "Write explicit service");
    CheckUnsupported(client.WriteAsync("180F", "2A19", Bytes{1}), "WriteAsync explicit service");
    CheckUnsupported(client.Subscribe("2A19"), "Subscribe");
    CheckUnsupported(client.SubscribeAsync("2A19"), "SubscribeAsync");
    CheckUnsupported(client.Subscribe("180F", "2A19"), "Subscribe explicit service");
    CheckUnsupported(client.SubscribeAsync("180F", "2A19"), "SubscribeAsync explicit service");
    CheckUnsupported(client.WaitForNotification(), "WaitForNotification");
    CheckUnsupported(client.WaitForNotificationAsync(), "WaitForNotificationAsync");
    CheckUnsupported(client.Unsubscribe("2A19"), "Unsubscribe");
    CheckUnsupported(client.UnsubscribeAsync("2A19"), "UnsubscribeAsync");
    CheckUnsupported(client.Unsubscribe("180F", "2A19"), "Unsubscribe explicit service");
    CheckUnsupported(client.UnsubscribeAsync("180F", "2A19"), "UnsubscribeAsync explicit service");
    CheckUnsupported(client.Disconnect(), "Disconnect");
    CheckUnsupported(client.DisconnectAsync(), "DisconnectAsync");
}

}  // namespace

#endif  // XOS_BENCHMARK_IO_BLUETOOTH_UNSUPPORTED_TESTS_H
