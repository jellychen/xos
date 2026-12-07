/**
 * @file usb-tests.cc
 * @brief Verifies USB discovery, native interoperation, and ownership without requiring hardware.
 */

#include <components/usb/usb.h>

#if defined(XOS_USB_HAS_LIBUSB)
#include <components/usb/native.h>
#endif

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <type_traits>
#include <utility>

namespace {

using namespace XOS::Usb;

static_assert(std::is_move_constructible_v<DeviceHandle>);
static_assert(!std::is_copy_constructible_v<DeviceHandle>);
static_assert(std::is_copy_constructible_v<Device>);
static_assert(Endpoint{.address_ = 0x81}.IsIn());
static_assert(!Endpoint{.address_ = 0x01}.IsIn());

/**
 * @brief Check a runtime assertion in all build modes.
 * @param passed Whether the test condition held.
 * @param message Description of the failed condition.
 */
void Require(bool passed, const char* message) {
    if (!passed) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Verify a portable diagnostic preserves its operation and progress.
 */
void CheckDiagnostic() {
    const Error error{ErrorCode::TIMED_OUT, "Read USB bulk endpoint", -7, 13};
    const auto diagnostic = error.GetDiagnostic();
    Require(diagnostic.find("Read USB bulk endpoint") != std::string::npos, "Lost operation");
    Require(diagnostic.find("-7") != std::string::npos, "Lost native code");
    Require(diagnostic.find("13 bytes") != std::string::npos, "Lost partial byte count");
}

#if defined(XOS_USB_HAS_LIBUSB)

/**
 * @brief Validate enumeration, raw handle ownership, and normal missing-device errors.
 */
void CheckNativeBackend() {
    Require(Context::HasBackend(), "Linked backend is missing");
    const auto* version = libusb_get_version();
    Require(version && version->major == 1, "Could not call upstream libusb");

    auto create = Context::Create();
    if (!create) {
        std::cerr << create.GetError().GetDiagnostic() << '\n';
        Require(false, "Could not initialize libusb");
    }
    auto& source = create.GetValue();
    Require(source.GetNativeHandle() != nullptr, "Context has no native handle");

    auto listed = source.ListDevices();
    if (!listed) {
        std::cerr << listed.GetError().GetDiagnostic() << '\n';
        Require(false, "Could not enumerate USB devices");
    }
    auto context = std::move(source);
    Require(source.GetNativeHandle() == nullptr, "Moved-from context still owns a handle");
    const auto closed = source.ListDevices();
    Require(!closed && closed.GetError().code_ == ErrorCode::DISCONNECTED,
            "Moved-from context used the libusb default context");

    const auto badWait = context.HandleEvents(std::chrono::milliseconds(-1));
    Require(!badWait && badWait.GetError().code_ == ErrorCode::INVALID_ARGUMENT,
            "Negative wait was passed to the native backend");
    Require(static_cast<bool>(context.HandleEvents()), "Could not poll libusb events");

    // An unassigned VID/PID pair is checked only when the snapshot has no such device.
    bool foundZero = false;
    for (const auto& device : listed.GetValue()) {
        const auto& info = device.GetInfo();
        Require(device.GetNativeHandle() != nullptr, "Device lost the enumerated native reference");
        foundZero = foundZero || (info.vendor_id_ == 0 && info.product_id_ == 0);
        if (info.configuration_count_ == 0) {
            continue;
        }
        const auto endpoints = device.GetEndpoints();
        if (endpoints) {
            for (const auto& endpoint : endpoints.GetValue()) {
                Require((endpoint.address_ & 0x70) == 0, "Endpoint lost its USB address");
            }
        }
    }
    if (!foundZero) {
        const auto missing = OpenDevice(0, 0);
        Require(!missing && missing.GetError().code_ == ErrorCode::NOT_FOUND,
                "Missing devices should produce a typed NOT_FOUND result");
    }
}

#endif

}  // namespace

/**
 * @brief Exercise the linked USB backend or its portable unsupported behavior.
 * @return Zero when all implemented checks pass.
 */
int main() {
    CheckDiagnostic();
#if defined(XOS_USB_HAS_LIBUSB)
    CheckNativeBackend();
#else
    Require(!Context::HasBackend(), "Backend availability should be false");
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED,
            "Standalone stub should declare unsupported host access");
    const auto unsupported = OpenDevice(0x1234, 0x5678);
    Require(!unsupported && unsupported.GetError().code_ == ErrorCode::UNSUPPORTED,
            "A missing backend must report UNSUPPORTED");
#endif
    return 0;
}
