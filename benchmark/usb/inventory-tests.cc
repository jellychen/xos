/**
 * @file inventory-tests.cc
 * @brief Exercises snapshot invalidation, error recovery, and notifications without USB hardware.
 */

#include <components/usb/device-inventory.h>
#include <components/usb/backend/discovery-watch.h>
#include <components/usb/backend/discovery.h>

#include <cstdlib>
#include <iostream>

namespace XOS::Usb {
namespace {

/**
 * @brief Fixture topology, scan counters, and one-shot failure switches.
 */
unsigned int  scan_count_      = 0;
std::uint16_t generation_      = 1;
bool          fail_scan_       = false;
bool          complete_scan_   = true;
bool          watch_available_ = true;
bool          filtered_scan_   = false;

/**
 * @brief A USB identity that can be retained without opening any native device.
 */
struct FixtureDevice final : Detail::DeviceState {
    /**
     * @brief Report that fixture I/O is unavailable.
     * @return An unsupported error.
     */
    Result<std::unique_ptr<Detail::Connection>> Open() const override {
        return Result<std::unique_ptr<Detail::Connection>>::Failure(
            {ErrorCode::UNSUPPORTED, "Open fixture device"});
    }

    /**
     * @brief Report that the fixture has no configuration descriptors.
     * @param index Unused descriptor index.
     * @return An unsupported error.
     */
    Result<std::vector<std::uint8_t>> ConfigurationBytes(
        [[maybe_unused]] std::uint8_t index) const override {
        return Result<std::vector<std::uint8_t>>::Failure(
            {ErrorCode::UNSUPPORTED, "Read fixture descriptor"});
    }
};

/**
 * @brief Observes changes after the fixture generation at registration.
 */
class FixtureWatch final : public Detail::DiscoveryWatch {
public:

    /**
     * @brief Compare the current topology with the registration generation.
     * @return True while the fixture has no pending topology notification.
     */
    bool IsUnchanged() const noexcept override {
        return generation_ == registered_generation_;
    }

private:

    /**
     * @brief Generation observed when this watch registered.
     */
    std::uint16_t registered_generation_ = generation_;
};

/**
 * @brief Exit with a diagnostic on an unexpected fixture result.
 * @param passed Whether the assertion held.
 * @param message Description of the assertion.
 */
void Require(bool passed, const char* message) {
    if (!passed) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Exercise retained snapshots, hotplug refresh, partial scans, errors, and unavailable
 * watches.
 */
void CheckInventoryChanges() {
    auto made = DeviceInventory::Create();
    Require(static_cast<bool>(made), "Could not create fixture inventory");
    auto&      inventory = made.GetValue();
    const auto first     = inventory.GetDevices();
    const auto stable    = inventory.GetDevices();
    Require(
        first && stable && scan_count_ == 1 &&
            first.GetValue().GetDevices().data() == stable.GetValue().GetDevices().data(),
        "Stable topology did not reuse the same snapshot");

    ++generation_;
    const auto changed = inventory.GetDevices();
    Require(
        changed && scan_count_ == 2 && changed.GetValue().Find(0x1209, 2) &&
            first.GetValue().Find(0x1209, 1) && !changed.GetValue().Find(0x1209, 1),
        "Topology notification did not publish a new immutable snapshot");

    ++generation_;
    fail_scan_        = true;
    const auto failed = inventory.GetDevices();
    Require(
        !failed && failed.GetError().code_ == ErrorCode::IO && scan_count_ == 3,
        "Failed refresh served the old device snapshot");
    fail_scan_     = false;
    auto recovered = inventory.Find(0x1209, 3);
    Require(recovered && scan_count_ == 4, "Inventory did not retry a failed refresh");

    complete_scan_     = false;
    const auto partial = inventory.Refresh();
    Require(partial && scan_count_ == 5, "Could not force a fresh partial snapshot");
    complete_scan_      = true;
    const auto complete = inventory.GetDevices();
    Require(complete && scan_count_ == 6, "Partial inventory was incorrectly retained");

    watch_available_ = false;
    ++generation_;
    const auto unmonitored = inventory.GetDevices();
    Require(unmonitored && scan_count_ == 7, "Unavailable watch prevented a fresh scan");
    ++generation_;
    auto direct = inventory.Find(0x1209, 5);
    Require(
        direct && scan_count_ == 8 && filtered_scan_,
        "Unavailable watch should find devices with a direct filtered scan");
}

}  // namespace

namespace Detail {

/**
 * @brief Provide a fixture discovery backend in place of the static library's OS backend.
 * @return True.
 */
bool HasNativeBackend() noexcept {
    return true;
}

/**
 * @brief Return a device identified by the current generation.
 * @param output Caller-owned result storage.
 * @param filter Optional VID/PID filter.
 * @param complete Optional result indicating that this scan read all devices.
 * @return Snapshot of the fixture device or the configured transient error.
 */
Result<void> Scan(DiscoveryOutput output, const DeviceFilter* filter, bool* complete) {
    ++scan_count_;
    filtered_scan_ = filter != nullptr;
    if (fail_scan_) {
        return Result<void>::Failure({ErrorCode::IO, "Scan fixture USB devices"});
    }
    if (complete) {
        *complete = complete_scan_;
    }
    if (!filter || filter->Matches(0x1209, generation_)) {
        output.Add(DeviceState::Make(
            {.vendor_id_ = 0x1209, .product_id_ = generation_}, std::make_shared<FixtureDevice>()));
    }
    return Result<void>::Success();
}

/**
 * @brief Observe the fixture generation when notifications are available.
 * @return A fixture watcher or null.
 */
std::unique_ptr<DiscoveryWatch> WatchDiscovery() {
    if (!watch_available_) {
        return {};
    }
    return std::make_unique<FixtureWatch>();
}

}  // namespace Detail
}  // namespace XOS::Usb

/**
 * @brief Run the deterministic inventory invalidation checks.
 * @return Zero on success.
 */
int main() {
    XOS::Usb::CheckInventoryChanges();
    return 0;
}
