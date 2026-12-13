/**
 * @file platform.cc
 * @brief Compatibility platform driver adaptation on the native transactional driver bus.
 */

#include "compat/driver/platform.h"

#include "compat/driver/adapter.h"
#include "compat/driver/bindings.h"
#include "compat/driver/node.h"
#include "compat/driver/include/driver/io.h"
#include "compat/driver/include/driver/slab.h"
#include "compat/driver/include/driver/dma-mapping.h"
#include "drivers/dma.h"
#include "kernel/frame-allocator.h"
#include "drivers/driver-bus.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Device-owned records never reside in DMA-visible memory.
 */
struct DmaBuffer {
    /**
     * @brief Device-visible start of this DMA mapping.
     */
    uintptr_t address_;

    /**
     * @brief Mapped extent in bytes.
     */
    size_t size_;

    /**
     * @brief Next mapping owned by the same device.
     */
    DmaBuffer* next_;

    /**
     * @brief Original buffer used for synchronization with a bounce buffer.
     */
    void* original_ = nullptr;

    /**
     * @brief Transfer direction governing copy and synchronization.
     */
    dma_data_direction direction_ = DMA_NONE;

    /**
     * @brief Whether the CPU currently owns the streaming mapping.
     */
    bool cpu_ = false;
};

namespace {

constinit KernelObjectPool<DmaBuffer> g_buffers;

/**
 * @brief Retires the exact record after remove or explicit driver release.
 */
void ReturnBuffer(DmaBuffer*& link) noexcept {
    auto& buffer = *link;
    link         = buffer.next_;
    ReleaseDmaFrame(buffer.address_);
    g_buffers.Destroy(buffer);
}

/**
 * @brief One platform domain. OF and name matching refine the native bus ID.
 */
constexpr unsigned      kPlatform = 1;
constinit DriverBus     g_bus;
constinit CompatAdapter g_drivers[8]{};
constinit CompatNode    g_nodes[8]{};

/**
 * @brief Retrieves managed storage only during the valid probe window.
 * @param dev Device supplied to the driver.
 * @return Probing node, or null outside a probe.
 */
CompatNode* Probing(device* dev) noexcept {
    auto* node = dev ? static_cast<CompatNode*>(dev->minios_node) : nullptr;
    return node && node->Candidate() && node->platform_ && &node->platform_->dev == dev ? node
                                                                                        : nullptr;
}

/**
 * @brief Quiesces a dedicated source before remove or rollback.
 * @param node Current binding.
 */
void Mask(CompatNode& node) noexcept {
    if (node.handler_) {
        RouteCompatInterrupt(node.Resource().irq_, false);
        node.handler_ = nullptr;
        node.cookie_  = nullptr;
    }
}

/**
 * @brief Rolls back all managed state on detach, rejection or deferral.
 * @param device Native node retaining its board identity.
 */
void Release(Device& device) noexcept {
    auto& node = static_cast<CompatNode&>(device);
    Mask(node);
    while (node.count_) {
        const unsigned index = --node.count_;
        node.actions_[index](node.arguments_[index]);
    }
    while (node.dma_) {
        ReturnBuffer(node.dma_);
    }
    node.dma_mask_                   = UINT64_MAX;
    node.used_                       = 0;
    node.platform_->dev.driver_data  = nullptr;
    node.platform_->dev.minios_match = nullptr;
    node.driver_                     = nullptr;
}

/**
 * @brief Resolves OF identity before the platform name fallback.
 * @param device Native node.
 * @return Native binding decision.
 */
ProbeResult Probe(Device& device) noexcept {
    auto&       node   = static_cast<CompatNode&>(device);
    auto*       driver = static_cast<const CompatAdapter*>(device.Candidate())->implementation_;
    auto*       pdev   = node.platform_;
    const auto* of     = pdev->dev.of_node;
    const of_device_id* match = nullptr;
    if (of && of->compatible) {
        for (auto* id = driver->driver.of_match_table; id && *id->compatible; ++id) {
            if (MatchesText(id->compatible, of->compatible)) {
                match = id;
                break;
            }
        }
    }
    if ((!match && !MatchesText(driver->driver.name, pdev->name)) || !node.Manage(Release)) {
        return ProbeResult::REJECT;
    }

    node.driver_           = driver;
    pdev->dev.minios_match = match;
    const int status       = driver->probe(pdev);
    if (!status) {
        return ProbeResult::BOUND;
    }

    return status == -EPROBE_DEFER ? ProbeResult::DEFER : ProbeResult::REJECT;
}

/**
 * @brief Invokes the appropriate kernel generation's remove callback once.
 * @param device Previously bound device.
 */
void Remove(Device& device) noexcept {
    auto& node = static_cast<CompatNode&>(device);
    Mask(node);
    if (node.driver_->remove_new) {
        node.driver_->remove_new(node.platform_);
    } else if (node.driver_->remove) {
        node.driver_->remove(node.platform_);
    }
}

/**
 * @brief Dispatches one dedicated IRQ.
 * @param device Bound native node.
 */
void Interrupt(Device& device) noexcept {
    auto& node = static_cast<CompatNode&>(device);
    if (node.handler_) {
        node.handler_(node.Resource().irq_, node.cookie_);
    }
}

}  // namespace

/**
 * @brief Looks up an active registration by name.
 */
platform_driver* FindCompatDriver(const char* name) noexcept {
    for (auto& item : g_drivers) {
        if (item.implementation_ && MatchesText(item.name_, name)) {
            return item.implementation_;
        }
    }
    return nullptr;
}

/**
 * @brief Counts devices successfully attached to one implementation.
 */
unsigned CompatBindingCount(const platform_driver* driver) noexcept {
    unsigned count = 0;
    for (auto& node : g_nodes) {
        count += node.Owner() && node.driver_ == driver;
    }
    return count;
}

/**
 * @brief Replays probes that explicitly requested deferred binding.
 */
void RetryCompatDrivers() noexcept {
    g_bus.RetryDeferred();
}

void DispatchCompatInterrupt(unsigned irq) noexcept {
    for (auto& node : g_nodes) {
        if (node.handler_ && node.Resource().irq_ == irq) {
            node.Dispatch();
            return;
        }
    }
}

/**
 * @brief Registers a static descriptor with unique driver name.
 */
extern "C" int platform_driver_register(platform_driver* driver) {
    if (!driver || !driver->probe || !driver->driver.name || !*driver->driver.name) {
        return -EINVAL;
    }
    if (FindCompatDriver(driver->driver.name)) {
        return -EEXIST;
    }
    for (auto& item : g_drivers) {
        if (!item.implementation_) {
            static_cast<Driver&>(item) = {driver->driver.name, kPlatform, Probe, Remove, Interrupt};
            item.implementation_       = driver;
            if (g_bus.Register(item)) {
                return 0;
            }
            item = {};
            return -EBUSY;
        }
    }
    return -ENOSPC;
}

/**
 * @brief Removes a descriptor while preserving devices for later rebinding.
 */
extern "C" void platform_driver_unregister(platform_driver* driver) {
    for (auto& item : g_drivers) {
        if (driver && item.implementation_ == driver && g_bus.Unregister(item)) {
            item = {};
            return;
        }
    }
}

/**
 * @brief Registers one range and an optional dedicated interrupt on a trusted board.
 */
extern "C" int platform_device_register(platform_device* pdev) {
    if (!pdev || !pdev->name || !*pdev->name || !pdev->resource || !pdev->num_resources ||
        pdev->num_resources > 2) {
        return -EINVAL;
    }
    if (pdev->dev.minios_node) {
        return -EEXIST;
    }
    DeviceResource native{kPlatform, UINT32_MAX, 0, 0};
    for (unsigned i = 0; i < pdev->num_resources; ++i) {
        const auto& entry = pdev->resource[i];
        const auto  type  = entry.flags & IORESOURCE_TYPE_BITS;
        if (type == IORESOURCE_IRQ) {
            if (native.irq_ != UINT32_MAX || entry.start != entry.end || entry.end > INT32_MAX) {
                return -EINVAL;
            }

            native.irq_ = entry.start;
        } else if (type == IORESOURCE_MEM || type == IORESOURCE_IO) {
            if (native.size_ || !entry.start || entry.end < entry.start ||
                (type == IORESOURCE_IO && entry.end > UINT16_MAX)) {
                return -EINVAL;
            }

            native.base_ = entry.start;
            native.size_ = resource_size(&entry);
        } else {
            return -EOPNOTSUPP;
        }
    }
    if (!native.size_) {
        return -EINVAL;
    }
    CompatNode* slot = nullptr;
    for (auto& node : g_nodes) {
        if (!node.platform_) {
            slot = &node;
        } else if (
            node.platform_->id == pdev->id && MatchesText(node.platform_->name, pdev->name)) {
            return -EEXIST;
        }
    }
    if (!slot) {
        return -ENOSPC;
    }

    slot->platform_       = pdev;
    pdev->dev.minios_node = slot;
    if (!g_bus.Add(*slot, native)) {
        slot->platform_       = nullptr;
        pdev->dev.minios_node = nullptr;
        return -EBUSY;
    }

    return 0;
}

/**
 * @brief Completes hardware removal before returning borrowed storage.
 */
extern "C" void platform_device_unregister(platform_device* pdev) {
    auto* node = pdev ? static_cast<CompatNode*>(pdev->dev.minios_node) : nullptr;
    if (node && node->platform_ == pdev && g_bus.Remove(*node)) {
        pdev->dev.minios_node = nullptr;
        node->platform_       = nullptr;
    }
}

/**
 * @brief Finds an indexed range or IRQ of the requested type.
 */
extern "C" resource* platform_get_resource(platform_device* pdev, unsigned type, unsigned index) {
    if (pdev && pdev->resource) {
        for (unsigned i = 0; i < pdev->num_resources; ++i) {
            auto* entry = &pdev->resource[i];
            if ((entry->flags & IORESOURCE_TYPE_BITS) == type && !index--) {
                return entry;
            }
        }
    }
    return nullptr;
}

/**
 * @brief Returns the selected dedicated interrupt number.
 */
extern "C" int platform_get_irq(platform_device* pdev, unsigned index) {
    auto* irq = platform_get_resource(pdev, IORESOURCE_IRQ, index);
    return irq && irq->start <= INT32_MAX ? static_cast<int>(irq->start) : -ENXIO;
}

/**
 * @brief Returns an existing board mapping only for the exact registered resource.
 */
extern "C" void* devm_ioremap_resource(device* dev, resource* res) {
    auto* node = Probing(dev);
    if (!node || !res || platform_get_resource(node->platform_, IORESOURCE_MEM, 0) != res ||
        node->Resource().base_ != res->start || node->Resource().size_ != resource_size(res)) {
        return ERR_PTR(-EINVAL);
    }

    return reinterpret_cast<void*>(res->start);
}

/**
 * @brief Retrieves a board-mapped memory window by index.
 */
extern "C" void* devm_platform_ioremap_resource(platform_device* pdev, unsigned index) {
    return pdev ? devm_ioremap_resource(
                      &pdev->dev, platform_get_resource(pdev, IORESOURCE_MEM, index))
                : ERR_PTR(-EINVAL);
}

extern "C" int dma_set_mask_and_coherent(device* dev, u64 mask) {
    auto* node = Probing(dev);
    if (!node || node->dma_) {
        return node ? -EBUSY : -EINVAL;
    }
    if (!SupportsDmaMask(mask)) {
        return -EIO;
    }

    node->dma_mask_ = mask;
    return 0;
}

extern "C" void* dma_alloc_coherent(device* dev, size_t size, dma_addr_t* bus, gfp_t flags) {
    auto* node = dev ? static_cast<CompatNode*>(dev->minios_node) : nullptr;
    if (!node || (!node->Candidate() && !node->Owner()) || !node->platform_ ||
        &node->platform_->dev != dev || !bus || !size || size > kPageSize || flags != GFP_KERNEL) {
        return nullptr;
    }

    auto* buffer = g_buffers.Create();
    if (!buffer) {
        return nullptr;
    }

    const uintptr_t address = ClaimDmaFrame(node->dma_mask_);
    if (!address) {
        g_buffers.Destroy(*buffer);
        return nullptr;
    }
    *buffer    = {address, size, node->dma_};
    node->dma_ = buffer;
    *bus       = address;
    return reinterpret_cast<void*>(address);
}

extern "C" void* dmam_alloc_coherent(device* dev, size_t size, dma_addr_t* bus, gfp_t flags) {
    return Probing(dev) ? dma_alloc_coherent(dev, size, bus, flags) : nullptr;
}

extern "C" void dma_free_coherent(device* dev, size_t size, void* data, dma_addr_t bus) {
    auto* node = dev ? static_cast<CompatNode*>(dev->minios_node) : nullptr;
    if (!node || !node->platform_ || &node->platform_->dev != dev ||
        reinterpret_cast<uintptr_t>(data) != bus) {
        return;
    }
    for (auto** link = &node->dma_; *link; link = &(*link)->next_) {
        if (!(*link)->original_ && (*link)->address_ == bus && (*link)->size_ == size) {
            ReturnBuffer(*link);
            return;
        }
    }
}

/**
 * @brief Allocates zeroed storage with binding lifetime.
 */
extern "C" void* devm_kzalloc(device* dev, size_t size, gfp_t flags) {
    auto* node = Probing(dev);
    if (!node || flags != GFP_KERNEL || !size || size > sizeof(node->arena_) - node->used_) {
        return nullptr;
    }
    void* data = node->arena_ + node->used_;
    node->used_ += (size + 15) & ~size_t{15};
    __builtin_memset(data, 0, size);
    return data;
}

/**
 * @brief Allocates a managed array with checked multiplication.
 */
extern "C" void* devm_kcalloc(device* dev, size_t count, size_t size, gfp_t flags) {
    size_t bytes;
    return __builtin_mul_overflow(count, size, &bytes) ? nullptr : devm_kzalloc(dev, bytes, flags);
}

/**
 * @brief Pushes a callback or immediately rolls it back when the stack is full.
 */
extern "C" int devm_add_action_or_reset(device* dev, void (*action)(void*), void* data) {
    auto* node = Probing(dev);
    if (!action) {
        return -EINVAL;
    }
    if (!node || node->count_ == sizeof(node->actions_) / sizeof(node->actions_[0])) {
        action(data);
        return node ? -ENOMEM : -EINVAL;
    }
    node->actions_[node->count_]     = action;
    node->arguments_[node->count_++] = data;
    return 0;
}

/**
 * @brief Enables a dedicated board line, rejecting shared and threaded IRQ flags.
 */
extern "C" int devm_request_irq(
    device*       dev,
    unsigned      irq,
    irq_handler_t handler,
    unsigned long flags,
    const char*,
    void* data) {
    auto* node = Probing(dev);
    if (!node || !handler || irq == UINT32_MAX || irq != node->Resource().irq_) {
        return -EINVAL;
    }
    if (node->handler_) {
        return -EBUSY;
    }
    if (flags || !RouteCompatInterrupt(irq, true)) {
        return -EOPNOTSUPP;
    }

    node->handler_ = handler;
    node->cookie_  = data;
    return 0;
}

}  // namespace XOS::MiniOS::Detail

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Locate only exact, live streaming mappings owned by this device.
 */
DmaBuffer**
Stream(device* dev, dma_addr_t bus, size_t size, dma_data_direction direction) noexcept {
    auto* node = dev ? static_cast<CompatNode*>(dev->minios_node) : nullptr;
    if (!node || !node->platform_ || &node->platform_->dev != dev) {
        return nullptr;
    }
    for (auto** link = &node->dma_; *link; link = &(*link)->next_) {
        auto& buffer = **link;
        if (buffer.address_ == bus && buffer.original_ && buffer.size_ == size &&
            buffer.direction_ == direction) {
            return link;
        }
    }
    return nullptr;
}

void SyncCpu(DmaBuffer& buffer) noexcept {
    if (!buffer.cpu_) {
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (buffer.direction_ != DMA_TO_DEVICE) {
            __builtin_memcpy(
                buffer.original_, reinterpret_cast<void*>(buffer.address_), buffer.size_);
        }
        buffer.cpu_ = true;
    }
}

}  // namespace

extern "C" dma_addr_t
dma_map_single(device* dev, void* data, size_t size, dma_data_direction direction) {
    if (!data || static_cast<unsigned>(direction) >= DMA_NONE) {
        return DMA_MAPPING_ERROR;
    }
    dma_addr_t bus = 0;
    if (!dma_alloc_coherent(dev, size, &bus, GFP_KERNEL)) {
        return DMA_MAPPING_ERROR;
    }

    auto& buffer      = *static_cast<CompatNode*>(dev->minios_node)->dma_;
    buffer.original_  = data;
    buffer.direction_ = direction;
    buffer.cpu_       = true;
    dma_sync_single_for_device(dev, bus, size, direction);
    return bus;
}

extern "C" int dma_mapping_error(device*, dma_addr_t bus) {
    return bus == DMA_MAPPING_ERROR;
}

extern "C" void
dma_sync_single_for_cpu(device* dev, dma_addr_t bus, size_t size, dma_data_direction direction) {
    if (auto** link = Stream(dev, bus, size, direction)) {
        SyncCpu(**link);
    }
}

extern "C" void
dma_sync_single_for_device(device* dev, dma_addr_t bus, size_t size, dma_data_direction direction) {
    auto** link = Stream(dev, bus, size, direction);
    if (link && (*link)->cpu_) {
        if (direction != DMA_FROM_DEVICE) {
            __builtin_memcpy(reinterpret_cast<void*>((*link)->address_), (*link)->original_, size);
        }
        __atomic_thread_fence(__ATOMIC_RELEASE);
        (*link)->cpu_ = false;
    }
}

extern "C" void
dma_unmap_single(device* dev, dma_addr_t bus, size_t size, dma_data_direction direction) {
    if (auto** link = Stream(dev, bus, size, direction)) {
        SyncCpu(**link);
        ReturnBuffer(*link);
    }
}

}  // namespace XOS::MiniOS::Detail
