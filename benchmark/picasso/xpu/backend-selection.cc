/**
 * @file backend-selection.cc
 * @brief Verify one-shot GPU selection independently of installed graphics drivers.
 */

#include "../../../components/picasso/xpu/backend/metal/metal-device.h"
#include "../../../components/picasso/xpu/backend/vulkan/vulkan-device.h"

#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Picasso::Xpu;

/**
 * @brief Number of driver opens attempted by the current construction.
 */
unsigned attempts = 0;

/**
 * @brief Check the selected factory, its original diagnostic and the number of attempts.
 * @param requested Explicit backend or the platform default.
 * @param message Expected driver message, empty for an unavailable backend.
 * @return True when no other factory handled the request.
 */
bool CheckSelection(Backend requested, std::string_view message) {
    attempts = 0;
    try {
        auto device = Detail::OpenDevice(17, 23, HostContext{requested});
        return false;
    } catch (const UnsupportedOperation&) {
        return message.empty() && attempts == 0;
    } catch (const std::runtime_error& error) {
        return attempts == 1 && message == error.what();
    }
}

}

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Simulate a failure in the first compiled GPU driver.
 * @param width Requested target width in pixels.
 * @param height Requested target height in pixels.
 * @param host Original selection passed by the caller.
 * @return No device is created.
 * @throws std::runtime_error Always, with the original driver diagnostic.
 */
std::unique_ptr<Device> MakeMetalDevice(int width, int height, const HostContext& host) {
    ++attempts;
    if (width != 17 || height != 23 ||
        (host.backend_ != Backend::METAL && host.backend_ != Backend::AUTOMATIC)) {
        throw std::runtime_error("Unexpected Metal selection");
    }
    throw std::runtime_error("Metal initialization failed");
}

/**
 * @brief Detect an unwanted second attempt after the first driver's failure.
 * @param width Requested target width in pixels.
 * @param height Requested target height in pixels.
 * @param host Original selection passed by the caller.
 * @return No device is created.
 * @throws std::runtime_error Always, with a distinct diagnostic.
 */
std::unique_ptr<Device> MakeVulkanDevice(int width, int height, const HostContext& host) {
    ++attempts;
    if (width != 17 || height != 23 || host.backend_ != Backend::VULKAN) {
        throw std::runtime_error("Unexpected Vulkan selection");
    }
    throw std::runtime_error("Vulkan initialization failed");
}

}

/**
 * @brief Exercise explicit, automatic and unavailable backend selection.
 * @return Zero for one attempt per supported API and none for disabled APIs.
 */
int main() {
    if (!CheckSelection(Backend::AUTOMATIC, "Metal initialization failed") ||
        !CheckSelection(Backend::METAL, "Metal initialization failed") ||
        !CheckSelection(Backend::VULKAN, "Vulkan initialization failed") ||
        !CheckSelection(Backend::GLES, {}) || !CheckSelection(Backend::D3D12, {})) {
        return 1;
    }
    std::puts("backend_selection=5 retries=0");
    return 0;
}
