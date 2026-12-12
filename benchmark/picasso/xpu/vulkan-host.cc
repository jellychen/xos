/**
 * @file vulkan-host.cc
 * @brief Vulkan host ownership and readback checks with an externally selected ICD.
 */

#include "pixel-tests.h"
#include "../../../components/picasso/xpu/picasso-xpu.h"

#include <cstdio>
#include <vulkan/vulkan.hpp>

namespace {

/**
 * @brief Exercise borrowed device and graphics queue lifetimes.
 * @param physical Host adapter.
 * @param index Graphics family index.
 * @throws std::runtime_error On pixel or driver failure.
 */
void Verify(vk::PhysicalDevice physical, unsigned index) {
    using namespace XOS::Picasso::Xpu;

    /*
     * Retain device ownership beyond all canvases.
     */
    constexpr float                 kPriority = 1;
    const vk::DeviceQueueCreateInfo request{{}, index, 1, &kPriority};
    auto                            device = physical.createDeviceUnique({{}, 1, &request});
    const auto                      queue  = device->getQueue(index, 0);
    HostContext                     host{
        Backend::VULKAN, VkPhysicalDevice(physical), VkDevice(*device), VkQueue(queue), index};
    {
        Canvas canvas(67, 31, host);
        Paint  red;
        red.SetColor(255, 0, 0, 128);
        canvas.Clear(0xff0000ff);
        canvas.DrawRect(2, 3, 5, 7, red);
        canvas.Flush();
        canvas.DrawRect(4, 5, 5, 7, red);
        const auto image = canvas.Readback();
        if (image->Row(3)[2] != 0xff80007f || image->Row(5)[4] != 0xffc0003f ||
            image->Row(30)[66] != 0xff0000ff) {
            throw std::runtime_error("Vulkan host pixel mismatch");
        }
    }
    XOS::Picasso::Benchmark::CheckDevice(host);
    queue.waitIdle();
}

}

/**
 * @brief Run Vulkan tests on the first host graphics queue including software test ICDs.
 * @return Nonzero on failure or unavailable driver.
 */
int main() {
    try {
        const auto instance = vk::createInstanceUnique(vk::InstanceCreateInfo{});
        for (auto adapter : instance->enumeratePhysicalDevices()) {
            const auto families = adapter.getQueueFamilyProperties();
            for (unsigned i = 0; i < families.size(); ++i) {
                if (families[i].queueFlags & vk::QueueFlagBits::eGraphics) {
                    std::printf("Vulkan host: %s\n", adapter.getProperties().deviceName.data());
                    Verify(adapter, i);
                    std::puts("Vulkan host passed");
                    return 0;
                }
            }
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
    }
    return 1;
}
