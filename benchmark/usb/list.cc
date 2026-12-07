/**
 * @file list.cc
 * @brief Prints the vendor, product, and connection identifiers of visible USB devices.
 */

#include <components/usb/usb.h>

#include <iomanip>
#include <iostream>

/**
 * @brief List visible USB devices without opening their interfaces.
 * @return Zero on success or one on a discovery error.
 */
int main() {
    auto context = XOS::Usb::Context::Create();
    if (!context) {
        std::cerr << context.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    auto devices = context.GetValue().ListDevices();
    if (!devices) {
        std::cerr << devices.GetError().GetDiagnostic() << '\n';
        return 1;
    }
    for (const auto& device : devices.GetValue()) {
        const auto& info = device.GetInfo();
        std::cout << std::hex << std::setfill('0') << std::setw(4) << info.vendor_id_ << ':'
                  << std::setw(4) << info.product_id_ << std::dec << std::setfill(' ')
                  << "  bus " << static_cast<int>(info.bus_)
                  << "  address " << static_cast<int>(info.address_) << '\n';
    }
    if (devices.GetValue().empty()) {
        std::cout << "No USB devices are visible.\n";
    }
    return 0;
}
