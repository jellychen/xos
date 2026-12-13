/**
 * @file driver-platform.cc
 * @brief Validates rollback, deferred binding and last-use ordering on the C driver bridge.
 */

#include "compat/driver/bindings.h"
#include "compat/driver/platform.h"
#include "compat/driver/include/driver/platform_device.h"
#include "compat/driver/include/driver/interrupt.h"
#include "compat/driver/include/driver/io.h"
#include "compat/driver/include/driver/slab.h"
#include "compat/driver/include/driver/dma-mapping.h"
#include "kernel/page-pool.h"

#include <assert.h>
#include <chrono>
#include <cstdio>

namespace {

bool     enabled;
unsigned probes, releases, removals, interrupts;
unsigned reg;
int      model;

irqreturn_t Handle(int irq, void* cookie) {
    assert(enabled && irq == 34 && cookie == &model);
    ++interrupts;
    return IRQ_HANDLED;
}

void Release(void* state) {
    assert(!enabled && *static_cast<int*>(state) == 42);
    ++releases;
}

int Probe(platform_device* pdev) {
    auto* dev = &pdev->dev;
    assert(device_get_match_data(dev) == &model && !platform_get_drvdata(pdev));
    assert(platform_get_irq(pdev, 0) == 34 && platform_get_irq(pdev, 1) == -ENXIO);
    using namespace XOS::MiniOS::Detail;
    assert(CountFreePages() == kPageCount);
    assert(dma_set_mask_and_coherent(dev, DMA_BIT_MASK(16)) == -EIO);
    assert(!dma_set_mask_and_coherent(dev, DMA_BIT_MASK(64)));
    dma_addr_t bus = 0;
    assert(!dma_alloc_coherent(dev, kPageSize + 1, &bus, GFP_KERNEL));
    auto* bytes =
        static_cast<unsigned char*>(dmam_alloc_coherent(dev, kPageSize, &bus, GFP_KERNEL));
    assert(bytes && reinterpret_cast<uintptr_t>(bytes) == bus && bus % kPageSize == 0);
    assert(!bytes[0] && !bytes[kPageSize - 1]);
    bytes[0] = bytes[kPageSize - 1] = 42;
    dma_addr_t second               = 0;
    void*      transient            = dma_alloc_coherent(dev, 128, &second, GFP_KERNEL);
    assert(transient && second != bus && CountFreePages() == kPageCount - 3);
    dma_free_coherent(dev, 129, transient, second);
    assert(CountFreePages() == kPageCount - 3);
    dma_free_coherent(dev, 128, transient, second);
    assert(CountFreePages() == kPageCount - 2);
    unsigned char host[64]{};
    assert(dma_mapping_error(dev, dma_map_single(dev, host, 0, DMA_TO_DEVICE)));
    assert(dma_mapping_error(dev, dma_map_single(dev, host, sizeof(host), DMA_NONE)));
    const auto start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < 1024; ++i) {
        host[0]            = 42;
        const auto mapping = dma_map_single(dev, host, sizeof(host), DMA_BIDIRECTIONAL);
        assert(!dma_mapping_error(dev, mapping));
        auto* memory = reinterpret_cast<unsigned char*>(mapping);
        assert(memory[0] == 42);
        memory[0] = 18;
        dma_unmap_single(dev, mapping, 1, DMA_BIDIRECTIONAL);
        dma_unmap_single(dev, mapping, sizeof(host), DMA_FROM_DEVICE);
        assert(host[0] == 42);
        dma_sync_single_for_cpu(dev, mapping, sizeof(host), DMA_BIDIRECTIONAL);
        assert(host[0] == 18);
        host[1] = 23;
        dma_sync_single_for_device(dev, mapping, sizeof(host), DMA_BIDIRECTIONAL);
        assert(memory[1] == 23);
        memory[0] = 77;
        dma_unmap_single(dev, mapping, sizeof(host), DMA_BIDIRECTIONAL);
        assert(host[0] == 77 && CountFreePages() == kPageCount - 2);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::printf(
        "Streaming DMA ns/round %lld\n",
        static_cast<long long>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() / 1024));
    const auto send = dma_map_single(dev, host, sizeof(host), DMA_TO_DEVICE);
    assert(!dma_mapping_error(dev, send));
    *reinterpret_cast<unsigned char*>(send) = 55;
    dma_unmap_single(dev, send, sizeof(host), DMA_TO_DEVICE);
    assert(host[0] == 77);

    /*
     * Leave the mapping behind to exercise managed release without touching expired stack storage.
     */
    assert(!dma_mapping_error(dev, dma_map_single(dev, host, sizeof(host), DMA_FROM_DEVICE)));
    assert(!devm_kcalloc(dev, SIZE_MAX, 2, GFP_KERNEL));
    auto* state = static_cast<int*>(devm_kzalloc(dev, 512, GFP_KERNEL));
    assert(state && !*state && !devm_kzalloc(dev, 1, GFP_KERNEL));
    *state = 42;
    platform_set_drvdata(pdev, state);
    assert(!devm_add_action_or_reset(dev, Release, state));
    assert(!devm_request_irq(dev, 34, Handle, 0, "test", &model));
    assert(devm_request_irq(dev, 34, Handle, 0, "test", &model) == -EBUSY);
    auto* address = devm_platform_ioremap_resource(pdev, 0);
    assert(address == &reg && IS_ERR(devm_platform_ioremap_resource(pdev, 1)));
    writel(1234, address);
    assert(readl(address) == 1234);
    return ++probes == 1 ? -EPROBE_DEFER : 0;
}

void Remove(platform_device* pdev) {
    assert(!enabled && platform_get_drvdata(pdev));
    ++removals;
}

}  // namespace

namespace XOS::MiniOS::Detail {

bool RouteCompatInterrupt(unsigned irq, bool enable) noexcept {
    assert(irq == 34 && enabled != enable);
    enabled = enable;
    return true;
}

}  // namespace XOS::MiniOS::Detail

int main() {
    using namespace XOS::MiniOS::Detail;
    device_node  of{"test,reg"};
    of_device_id models[] = {
        {"test,reg", &model},
        {}
    };
    platform_driver driver{
        Probe, nullptr, Remove, {"test-driver", models, nullptr}
    };
    resource resources[] = {
        DEFINE_RES_MEM(reinterpret_cast<uintptr_t>(&reg), 4), DEFINE_RES_IRQ(34)};
    platform_device pdev{
        "reg", 0, {&of, nullptr, nullptr, nullptr, nullptr},
          2, resources
    };
    platform_device conflict = pdev;
    conflict.id              = 1;
    assert(!platform_device_register(&pdev));
    assert(platform_device_register(&pdev) == -EEXIST);
    assert(platform_device_register(&conflict) == -EBUSY && !conflict.dev.minios_node);
    assert(!platform_driver_register(&driver));
    assert(platform_driver_register(&driver) == -EEXIST);
    DispatchCompatInterrupt(34);
    assert(!interrupts && releases == 1 && !removals && !enabled);
    RetryCompatDrivers();
    assert(CompatBindingCount(&driver) == 1 && enabled);
    DispatchCompatInterrupt(34);
    assert(interrupts == 1);
    platform_driver_unregister(&driver);
    DispatchCompatInterrupt(34);
    assert(interrupts == 1 && !enabled && removals == 1 && releases == 2);
    assert(!platform_driver_register(&driver));
    platform_device_unregister(&pdev);
    assert(
        !pdev.dev.minios_node && !pdev.dev.driver_data && !enabled && removals == 2 &&
        releases == 3);
    assert(CountFreePages() == kPageCount);
    platform_driver_unregister(&driver);
}
