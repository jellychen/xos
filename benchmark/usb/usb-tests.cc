/**
 * @file usb-tests.cc
 * @brief Verifies USB discovery, native interoperation, and ownership without requiring hardware.
 */

#include <components/usb/usb.h>

#include <components/usb/backend/descriptor.h>
#include <components/usb/backend/endpoint-address.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <type_traits>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace {

using namespace XOS::Usb;

static_assert(std::is_move_constructible_v<DeviceHandle>);
static_assert(!std::is_copy_constructible_v<DeviceHandle>);
static_assert(std::is_copy_constructible_v<Device>);
static_assert(Endpoint{.address_ = 0x81}.IsIn());
static_assert(!Endpoint{.address_ = 0x01}.IsIn());

/**
 * @brief Verify every legal USB data address maps to a unique compact pipe slot.
 * @return True when no valid endpoint aliases another one.
 */
constexpr bool CheckPipeSlots() {
    std::array<bool, Detail::kPipeSlotCount> used{};
    for (int value = 0; value < 256; ++value) {
        const auto endpoint = static_cast<std::uint8_t>(value);
        if (!Detail::IsDataEndpoint(endpoint)) {
            continue;
        }
        const auto slot = Detail::PipeSlot(endpoint);
        if (slot >= used.size() || used[slot]) {
            return false;
        }
        used[slot] = true;
    }
    return !used[0] && !used[16] && used[15] && used[31];
}

static_assert(CheckPipeSlots());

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
    const auto  diagnostic = error.GetDiagnostic();
    Require(diagnostic.find("Read USB bulk endpoint") != std::string::npos, "Lost operation");
    Require(diagnostic.find("-7") != std::string::npos, "Lost native code");
    Require(diagnostic.find("13 bytes") != std::string::npos, "Lost partial byte count");
}

/**
 * @brief Verify descriptor parsing rejects incomplete and impossible USB data.
 */
void CheckDescriptors() {
    constexpr std::array<std::uint8_t, 25> kConfiguration{
        9, 2, 25, 0, 1, 1, 0, 0x80, 50, 9, 4, 2, 0, 1, 0xff, 0, 0, 0, 7, 5, 0x81, 2, 64, 0, 0,
    };
    const auto parsed = Detail::ParseConfiguration(kConfiguration, DeviceInfo{});
    Require(
        parsed && parsed.GetValue().interfaces_.front().endpoints_.front().IsIn(),
        "A valid configuration failed to decode");
    auto bad = kConfiguration;
    bad[18]  = 0;
    Require(
        !Detail::ParseConfiguration(bad, DeviceInfo{}),
        "A zero-length endpoint descriptor was accepted");
    Require(
        !Detail::ParseConfiguration(std::span(kConfiguration).first(10), DeviceInfo{}),
        "A truncated configuration was accepted");
}

/**
 * @brief Exercise both one-call enumeration and filtered discovery.
 */
void CheckNativeBackend() {
    auto listed = ListDevices();
    if (!listed) {
        std::cerr << listed.GetError().GetDiagnostic() << '\n';
        Require(false, "Could not enumerate USB devices");
    }
    auto context = Context::Create();
    Require(static_cast<bool>(context), "Could not create the USB context");
    for (const auto& device : listed.GetValue()) {
        const auto& info  = device.GetInfo();
        const auto  found = context.GetValue().Find(info.vendor_id_, info.product_id_);
        Require(
            found || found.GetError().code_ == ErrorCode::NOT_FOUND,
            "Filtered discovery returned an unexpected error");
    }
    const auto invalid = OpenDevice(0, 0, -1);
    Require(
        !invalid && invalid.GetError().code_ == ErrorCode::INVALID_ARGUMENT,
        "Open tried to discover an invalid interface");
}

/**
 * @brief Verify that snapshots preserve their storage across refreshes and inventory destruction.
 */
void CheckInventory() {
    const auto snapshot = [] {
        auto made = DeviceInventory::Create();
        Require(static_cast<bool>(made), "Could not create device inventory");
        auto& inventory = made.GetValue();
        auto  first     = inventory.GetDevices();
        Require(static_cast<bool>(first), "Could not load initial snapshot");
        auto next = inventory.Refresh();
        Require(static_cast<bool>(next), "Could not refresh device inventory");
        const auto original  = first.GetValue().GetDevices();
        const auto refreshed = next.GetValue().GetDevices();
        if (!original.empty() && !refreshed.empty()) {
            Require(
                original.data() != refreshed.data(),
                "Refreshing overwrote storage still owned by an earlier snapshot");
        }
        return std::move(first).GetValue();
    }();
    for (const auto& device : snapshot) {
        const auto& info  = device.GetInfo();
        const auto  match = snapshot.Find(info.vendor_id_, info.product_id_);
        Require(static_cast<bool>(match), "Retained snapshot lost a device");
    }
}

/**
 * @brief Verify that a moved snapshot has an empty view and retains no borrowed range.
 */
void CheckSnapshotMove() {
    auto inventory = DeviceInventory::Create();
    Require(static_cast<bool>(inventory), "Could not create inventory for move test");
    auto result = inventory.GetValue().GetDevices();
    Require(static_cast<bool>(result), "Could not get snapshot for move test");
    auto&      source = result.GetValue();
    const auto count  = source.Size();
    const auto moved  = std::move(source);
    Require(
        source.GetDevices().empty() && moved.Size() == count,
        "Moving a snapshot did not transfer its owning inventory");
}

#if defined(__EMSCRIPTEN__)

// clang-format off
/**
 * @brief Toggle device visibility in the Node.js WebUSB fixture.
 */
EM_JS(void, SetFixtureVisible, (int visible), {
    globalThis.xosUsbFixtureVisible = Boolean(visible);
});

/**
 * @brief Hide and restore WebUSB in the Node.js fixture.
 */
EM_JS(void, SetWebUsbAvailable, (int available), {
    if (available) {
        navigator.usb = globalThis.xosUsbFixtureApi;
        delete globalThis.xosUsbFixtureApi;
    } else {
        globalThis.xosUsbFixtureApi = navigator.usb;
        delete navigator.usb;
    }
});
// clang-format on

/**
 * @brief Distinguish a browser without WebUSB from one with no authorized devices.
 */
void CheckWebUsbUnavailable() {
    SetWebUsbAvailable(0);
    const auto devices = ListDevices();
    const auto opened  = OpenDevice(0x1209, 1);
    SetWebUsbAvailable(1);
    Require(
        !devices && devices.GetError().code_ == ErrorCode::UNSUPPORTED && !opened &&
            opened.GetError().code_ == ErrorCode::UNSUPPORTED,
        "A browser without WebUSB must report UNSUPPORTED");
}

/**
 * @brief Verify that a cacheless backend sees disconnects and reconnects on its next query.
 */
void CheckInventoryWithoutNotifications() {
    auto created = DeviceInventory::Create();
    Require(static_cast<bool>(created), "Could not create WebUSB inventory");
    auto&      inventory = created.GetValue();
    const auto old       = inventory.GetDevices();
    Require(old && old.GetValue().Size() == 1, "Missing WebUSB fixture");
    SetFixtureVisible(0);
    const auto missing = inventory.Find(0x1209, 1);
    Require(
        !missing && missing.GetError().code_ == ErrorCode::NOT_FOUND,
        "Live inventory lookup found a detached device");
    const auto disconnected = inventory.GetDevices();
    Require(
        disconnected && disconnected.GetValue().Size() == 0, "Inventory kept a detached device");
    Require(static_cast<bool>(old.GetValue().Find(0x1209, 1)), "Earlier snapshot was invalidated");
    SetFixtureVisible(1);
    const auto reconnected = inventory.GetDevices();
    Require(
        reconnected && reconnected.GetValue().Size() == 1, "Inventory missed a reattached device");
    Require(
        static_cast<bool>(inventory.Find(0x1209, 1)), "Live lookup missed the reattached device");
}

/**
 * @brief Transfer through the WebUSB fixture and verify automatic interface release.
 */
void CheckWebUsbTransfers() {
    auto open = [] {
        auto context = Context::Create();
        Require(static_cast<bool>(context), "WebUSB context creation failed");
        auto device = context.GetValue().Find(0x1209, 1);
        Require(static_cast<bool>(device), "WebUSB fixture device was not found");
        const auto& info = device.GetValue().GetInfo();
        Require(
            info.usb_version_ == 0x0200 && info.configuration_count_ == 1,
            "Device lost its hardware metadata");
        const auto configs = device.GetValue().GetConfigurations();
        Require(configs && configs.GetValue().size() == 1, "Configuration discovery failed");
        const auto& config = configs.GetValue().front();
        Require(
            config.max_power_milliamps_ == 100 && config.interfaces_.size() == 1 &&
                config.interfaces_.front().class_code_ == 0xff,
            "Configuration lost its power or interface metadata");
        const auto strings = device.GetValue().ReadStrings();
        Require(static_cast<bool>(strings), "Could not open device for identity strings");
        const auto& identity = strings.GetValue();
        Require(
            identity.manufacturer_ && *identity.manufacturer_ &&
                identity.manufacturer_->GetValue() == "\xe5\x8e\x82\xe5\x95\x86",
            "Manufacturer lost its UTF-8 text");
        Require(
            identity.product_ && *identity.product_ &&
                identity.product_->GetValue() == "\xf0\x9f\x98\x80",
            "A UTF-16 surrogate pair did not decode to UTF-8");
        Require(
            identity.serial_ && !*identity.serial_ &&
                identity.serial_->GetError().code_ == ErrorCode::STALL,
            "String lookup did not preserve the individual descriptor error");
        const auto endpoints = device.GetValue().GetEndpoints();
        Require(endpoints && endpoints.GetValue().size() == 2, "Endpoint discovery failed");
        const auto& input = endpoints.GetValue().front();
        Require(
            input.IsIn() && input.interface_number_ == 2 && input.address_ == 0x81 &&
                input.type_ == TransferType::BULK && input.max_packet_size_ == 64,
            "Endpoint descriptor had incorrect metadata");
        return OpenDevice(0x1209, 1, 2);
    }();
    Require(static_cast<bool>(open), "Opening the WebUSB fixture failed");
    auto handle = std::move(open).GetValue();

    // The context and enumeration reference have both gone out of scope.
    Require(static_cast<bool>(handle.ClaimInterface(2)), "Could not claim interface 2");
    Require(static_cast<bool>(handle.ClaimInterface(2)), "Claim was not idempotent");
    const auto busy = handle.SetConfiguration(1);
    Require(!busy && busy.GetError().code_ == ErrorCode::BUSY, "Configuration changed while busy");

    std::array<std::uint8_t, 16> input{};
    const auto read = handle.Read(Endpoint{.address_ = 0x81, .type_ = TransferType::BULK}, input);
    Require(
        read && read.GetValue() == 3 && input[0] == 10 && input[2] == 30,
        "Bulk IN did not return the fixture's short packet");
    const auto wrongDirection = handle.ReadBulk(0x01, input);
    Require(
        !wrongDirection && wrongDirection.GetError().code_ == ErrorCode::INVALID_ARGUMENT,
        "A data transfer accepted an endpoint with the wrong direction");

    const std::array<std::uint8_t, 2> output{4, 5};
    const auto                        write =
        handle.Write(Endpoint{.address_ = 0x01, .type_ = TransferType::BULK}, output);
    Require(
        write && write.GetValue() == output.size(), "Bulk OUT did not consume the fixture bytes");

    const auto controlRead = handle.ControlIn({.request_ = 8}, std::span(input).first(1));
    Require(
        controlRead && controlRead.GetValue() == 1 && input[0] == 1,
        "Control IN did not set the request direction");
    const auto controlWrite = handle.ControlOut({.request_type_ = 0xc0, .request_ = 1});
    Require(controlWrite && controlWrite.GetValue() == 0, "Control OUT did not set the direction");

    std::array<std::uint8_t, 15> slow{};
    const auto                   timed = handle.ReadBulk(0x81, slow, std::chrono::milliseconds(1));
    Require(
        !timed && timed.GetError().code_ == ErrorCode::TIMED_OUT && slow.front() == 0,
        "Timeout wrote to the caller's buffer");
    const auto pending = handle.ReadBulk(0x81, input);
    Require(
        !pending && pending.GetError().code_ == ErrorCode::BUSY,
        "A second transfer was submitted while a timed-out browser request was pending");

    handle.Close();
    Require(!handle.IsOpen(), "Close retained the WebUSB connection");
    const auto closed = handle.ReadBulk(0x81, input);
    Require(
        !closed && closed.GetError().code_ == ErrorCode::DISCONNECTED,
        "Reading a closed handle did not report a disconnection");
}

#endif

}  // namespace

/**
 * @brief Exercise the linked USB backend or its portable unsupported behavior.
 * @return Zero when all implemented checks pass.
 */
int main() {
    CheckDiagnostic();
    CheckDescriptors();
    if (Context::HasBackend()) {
        CheckNativeBackend();
        CheckInventory();
        CheckSnapshotMove();
#if defined(__EMSCRIPTEN__)
        CheckWebUsbUnavailable();
        CheckInventoryWithoutNotifications();
        CheckWebUsbTransfers();
#endif
    } else {
        Require(
            IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED,
            "Stub should report unsupported host access");
        const auto unsupported = [](const auto& result) {
            return !result && result.GetError().code_ == ErrorCode::UNSUPPORTED;
        };
        Require(
            unsupported(ListDevices()) && unsupported(Context::Create()) &&
                unsupported(Context::CreateForSystemDevice()) &&
                unsupported(DeviceInventory::Create()) && unsupported(OpenDevice(0x1209, 1)) &&
                unsupported(OpenDevice(0x1209, 1, 0)) && unsupported(OpenSystemDevice(0)),
            "USB entry points must report UNSUPPORTED when there is no backend");
    }
    return 0;
}
