/**
 * @file enum-benchmark.cc
 * @brief Measures full USB enumeration and first-match request latency on the host.
 */

#include <components/usb/usb.h>

#include <chrono>
#include <iomanip>
#include <iostream>

namespace {

/**
 * @brief Time repeated discovery calls within one process.
 * @tparam Run Callable returning the number of matches or an error.
 * @param name Discovery operation label.
 * @param iterations Number of calls to time.
 * @param run Discovery operation.
 * @return True when all iterations completed successfully.
 */
template <class Run>
bool Measure(const char* name, int iterations, const Run& run) {
    std::size_t total = 0;
    const auto  start = std::chrono::steady_clock::now();
    for (int iteration = 0; iteration < iterations; ++iteration) {
        const auto count = run();
        if (!count) {
            std::cerr << count.GetError().GetDiagnostic() << '\n';
            return false;
        }
        total += count.GetValue();
    }
    const auto elapsed =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start);
    std::cout << name << "  " << std::fixed << std::setprecision(2) << elapsed.count() / iterations
              << " us/call  " << static_cast<double>(total) / iterations << " devices/call\n";
    return true;
}

}  // namespace

/**
 * @brief Measure discovery using the USB devices visible to this process.
 * @return Zero when discovery remains successful throughout the benchmark.
 */
int main() {
    using namespace XOS::Usb;
    const auto context = Context::Create();
    if (!context) {
        std::cerr << context.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    const auto& usb       = context.GetValue();
    const auto  inventory = usb.ListDevices();
    if (!inventory) {
        std::cerr << inventory.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    if (!Measure("ListDevices", 500, [&]() -> Result<std::size_t> {
            const auto devices = usb.ListDevices();
            return devices ? Result<std::size_t>::Success(devices.GetValue().size())
                           : Result<std::size_t>::Failure(devices.GetError());
        })) {
        return 1;
    }
    auto tracked = DeviceInventory::Create();
    if (!tracked) {
        std::cerr << tracked.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    auto&      watcher  = tracked.GetValue();
    const auto snapshot = watcher.GetDevices();
    if (!snapshot) {
        std::cerr << snapshot.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    if (!Measure("Inventory::GetDevices", 5000, [&]() -> Result<std::size_t> {
            const auto devices = watcher.GetDevices();
            return devices ? Result<std::size_t>::Success(devices.GetValue().Size())
                           : Result<std::size_t>::Failure(devices.GetError());
        })) {
        return 1;
    }
    if (inventory.GetValue().empty()) {
        return 0;
    }
    const auto& identity = inventory.GetValue().front().GetInfo();
    if (!Measure("Find", 500, [&]() -> Result<std::size_t> {
            auto found = usb.Find(identity.vendor_id_, identity.product_id_);
            return found ? Result<std::size_t>::Success(1U)
                         : Result<std::size_t>::Failure(found.GetError());
        })) {
        return 1;
    }
    if (!Measure("Inventory::Find", 5000, [&]() -> Result<std::size_t> {
            auto found = watcher.Find(identity.vendor_id_, identity.product_id_);
            return found ? Result<std::size_t>::Success(1U)
                         : Result<std::size_t>::Failure(found.GetError());
        })) {
        return 1;
    }
    return Measure(
               "Snapshot::Find",
               100000,
               [&]() -> Result<std::size_t> {
                   auto found = snapshot.GetValue().Find(identity.vendor_id_, identity.product_id_);
                   return found ? Result<std::size_t>::Success(1U)
                                : Result<std::size_t>::Failure(found.GetError());
               })
               ? 0
               : 1;
}
