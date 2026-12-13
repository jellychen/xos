/**
 * @file pci-rng.cc
 * @brief Polled transitional VirtIO PCI entropy device with streaming DMA.
 */

#include "arch/pc-common/pci.h"
#include "compat/driver/include/driver/platform_device.h"
#include "compat/driver/include/driver/dma-mapping.h"
#include "compat/driver/include/driver/io.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The legacy transport aligns the used ring to the following 4 KiB page.
 */
alignas(4096) constinit uint16_t g_queue[4096]{};
constinit platform_device* g_active = nullptr;
constinit uint16_t         g_port   = 0;
constinit unsigned         g_depth  = 0;
constinit uint16_t         g_next   = 0;
constinit uint8_t          g_sample[64]{};

void Write16(unsigned offset, uint16_t value) noexcept {
    asm volatile("outw %0, %1"
                 :
                 : "a"(value), "d"(static_cast<uint16_t>(g_port + offset))
                 : "memory");
}

void Write32(unsigned offset, uint32_t value) noexcept {
    asm volatile("outl %0, %1"
                 :
                 : "a"(value), "d"(static_cast<uint16_t>(g_port + offset))
                 : "memory");
}

void Stop() noexcept {
    outb(0, g_port + 18);
    for (auto status = inb(g_port + 18); status && status != 0xff; status = inb(g_port + 18)) {
        asm volatile("pause");
    }
    g_active = nullptr;
}

int Probe(platform_device* pdev) {
    if (g_active || dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(32))) {
        return -EIO;
    }
    g_port = pdev->resource[0].start;
    Stop();
    outb(3, g_port + 18);
    Write32(4, 0);
    Write16(14, 0);
    uint16_t count;
    asm volatile("inw %1, %0" : "=a"(count) : "d"(static_cast<uint16_t>(g_port + 12)));
    if (!count || count > 128 || (count & (count - 1))) {
        Stop();
        return -EIO;
    }
    g_depth = count;
    g_next  = 0;
    __builtin_memset(g_queue, 0, sizeof(g_queue));
    g_queue[g_depth * 8] = 1;
    Write32(8, reinterpret_cast<uintptr_t>(g_queue) >> 12);
    outb(7, g_port + 18);
    g_active = pdev;
    return 0;
}

int Remove(platform_device*) {
    Stop();
    return 0;
}

}  // namespace

constinit platform_driver g_pciEntropyDriver{
    Probe,
    Remove,
    nullptr,
    {"pci-rng", nullptr, nullptr}
};

bool ReadPciEntropy(uint8_t (&bytes)[64]) noexcept {
    if (!g_active) {
        return false;
    }

    auto*      dev     = &g_active->dev;
    const auto address = dma_map_single(dev, g_sample, sizeof(g_sample), DMA_FROM_DEVICE);
    if (dma_mapping_error(dev, address)) {
        return false;
    }
    __builtin_memcpy(g_queue, &address, sizeof(address));
    g_queue[4]               = sizeof(g_sample);
    g_queue[6]               = 2;
    auto*          available = g_queue + g_depth * 8;
    const unsigned slot      = g_next % g_depth;
    available[2 + slot]      = 0;
    __atomic_store_n(available + 1, ++g_next, __ATOMIC_RELEASE);
    Write16(16, 0);
    auto*    used  = g_queue + 2048;
    unsigned tries = 0;
    while (__atomic_load_n(used + 1, __ATOMIC_ACQUIRE) != g_next && tries < 1000000) {
        asm volatile("pause");
        ++tries;
    }
    const auto* entry = used + 2 + slot * 4;
    const bool  success =
        tries < 1000000 && !entry[0] && !entry[1] && entry[2] == sizeof(g_sample) && !entry[3];
    if (!success) {
        Stop();
    }
    dma_unmap_single(dev, address, sizeof(g_sample), DMA_FROM_DEVICE);
    if (success) {
        __builtin_memcpy(bytes, g_sample, sizeof(bytes));
    }
    return success;
}

}  // namespace XOS::MiniOS::Detail
