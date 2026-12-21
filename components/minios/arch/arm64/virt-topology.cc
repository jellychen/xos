/**
 * @file virt-topology.cc
 * @brief Decodes the CPU and GIC configuration published by QEMU Arm virt.
 */

#include "arch/arm64/virt-topology.h"

#include "arch/arm64/boot-info.h"
#include "arch/device-tree.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Bare-metal QEMU virt places the FDT at the start of RAM and reserves the first MiB.
 */
constexpr uintptr_t kVirtRam       = 0x40000000;
constexpr size_t    kFdtReserve    = 1024 * 1024;
constexpr uintptr_t kBootWindowEnd = 0x80000000;
constexpr uint64_t  kAffinity      = 0xff00ffffffull;

/*
 * Node and bus metadata are read once before any secondary CPU can run.
 */
constinit DeviceTree       g_tree{};
constinit uintptr_t        g_bootTree      = kVirtRam;
constinit size_t           g_bootTreeBytes = kFdtReserve;
constinit bool             g_uefiBoot      = false;
constinit DeviceTree::Node g_cpus{};
constinit DeviceTree::Node g_psci{};
constinit DeviceTree::Node g_gic{};
constinit DeviceTree::Node g_reservedMemory{};
constinit uintptr_t        g_ramEnd{};
constinit unsigned         g_addressCells{};
constinit unsigned         g_sizeCells{};
constinit unsigned         g_cpuAddressCells{};

/*
 * PSCI accepts either a hypervisor call or a secure monitor call.
 */
enum class PsciMethod {
    /**
     * @brief Firmware did not describe PSCI.
     */
    UNAVAILABLE,

    /**
     * @brief Invoke a hypervisor call.
     */
    HVC,

    /**
     * @brief Invoke a secure monitor call.
     */
    SMC,
};

constinit PsciMethod g_method{};

/**
 * @brief Contiguous candidate allocation range and the reserved-memory bus widths.
 */
struct AllocationRange {
    /**
     * @brief First byte of the described range.
     */
    uintptr_t first_;

    /**
     * @brief Exclusive upper address of the range.
     */
    uintptr_t end_;

    /**
     * @brief Device tree cells used to encode an address.
     */
    unsigned address_cells_;

    /**
     * @brief Device tree cells used to encode a length.
     */
    unsigned size_cells_;
};

/**
 * @brief Reads the count of four-byte cells selected by a bus.
 * @param node Bus node.
 * @param name Cell-count property.
 * @param fallback Default when the property is absent.
 * @return Cell count if supported, or zero if outside the supported width.
 */
unsigned CellCount(DeviceTree::Node node, const char* name, unsigned fallback) noexcept {
    size_t      size;
    const auto* data  = g_tree.Property(node, name, size);
    const auto  cells = size == 4 ? DeviceTree::ReadCells(data, 1) : fallback;
    return cells <= 2 ? static_cast<unsigned>(cells) : 0;
}

/**
 * @brief Reads a tuple from a root-bus reg property.
 * @param node Device on the root bus.
 * @param index Zero-based tuple number.
 * @param base Receives the physical start.
 * @param size Receives the physical size.
 * @return True if the tuple is present and its end does not overflow.
 */
bool ReadRegion(DeviceTree::Node node, unsigned index, uintptr_t& base, size_t& size) noexcept {
    size_t       bytes;
    const auto*  data       = g_tree.Property(node, "reg", bytes);
    const size_t tupleBytes = (g_addressCells + g_sizeCells) * 4;
    if (data == nullptr || index >= bytes / tupleBytes) {
        return false;
    }
    data += index * tupleBytes;
    base = DeviceTree::ReadCells(data, g_addressCells);
    size = DeviceTree::ReadCells(data + 4 * g_addressCells, g_sizeCells);
    return size != 0 && base <= UINTPTR_MAX - size;
}

/**
 * @brief Locates the platform nodes that are direct children of the root.
 * @param name Complete node name.
 * @param node Position of the node's properties.
 * @param context Unused visitor argument.
 */
void ReadRootChild(const char* name, DeviceTree::Node node, void* context) noexcept {
    static_cast<void>(context);
    if (name[0] == 'c' && name[1] == 'p' && name[2] == 'u' && name[3] == 's' && name[4] == 0) {
        g_cpus = node;
    } else if (
        g_tree.HasString(node, "compatible", "arm,psci-0.2") ||
        g_tree.HasString(node, "compatible", "arm,psci-1.0")) {
        g_psci = node;
    } else if (g_tree.HasString(node, "compatible", "arm,gic-v3")) {
        g_gic = node;
    } else if (MatchesText(name, "reserved-memory")) {
        g_reservedMemory = node;
    } else if (
        g_tree.HasString(node, "device_type", "memory") &&
        !g_tree.HasString(node, "status", "disabled")) {
        uintptr_t base;
        size_t    size;
        if (ReadRegion(node, 0, base, size) && base == kVirtRam) {
            g_ramEnd = base + size;
        }
    }
}

/**
 * @brief Caps the candidate range at a firmware reservation when they overlap.
 * @param range Candidate physical interval.
 * @param base First reserved byte.
 * @param size Number of reserved bytes.
 */
void BoundByReservation(AllocationRange& range, uint64_t base, uint64_t size) noexcept {
    if (size != 0 && base < range.end_) {
        if (base >= range.first_) {
            range.end_ = base;
        } else if (size > range.first_ - base) {
            range.end_ = range.first_;
        }
    }
}

/**
 * @brief Reads fixed reservations from a reserved-memory child node.
 * @param name Node name, unused.
 * @param node Reserved-memory node.
 * @param context Allocation range and inherited cell widths.
 */
void VisitReservedMemory(const char* name, DeviceTree::Node node, void* context) noexcept {
    static_cast<void>(name);
    if (g_tree.HasString(node, "status", "disabled")) {
        return;
    }

    auto&          range = *static_cast<AllocationRange*>(context);
    size_t         bytes;
    const uint8_t* data   = g_tree.Property(node, "reg", bytes);
    const size_t   stride = 4 * (range.address_cells_ + range.size_cells_);
    if (data == nullptr) {
        return;
    }
    if (bytes % stride != 0) {
        range.end_ = range.first_;
        return;
    }
    for (size_t offset = 0; offset < bytes; offset += stride) {
        const uint64_t base = DeviceTree::ReadCells(data + offset, range.address_cells_);
        const uint64_t size =
            DeviceTree::ReadCells(data + offset + 4 * range.address_cells_, range.size_cells_);
        BoundByReservation(range, base, size);
    }
}

/**
 * @brief Extracts the affinity of an enabled CPU node.
 * @param name Node name, unused because reg is authoritative.
 * @param node Position of the CPU properties.
 * @param context Pointer to the caller's affinity callback.
 */
void VisitCpu(const char* name, DeviceTree::Node node, void* context) noexcept {
    static_cast<void>(name);
    size_t statusSize;
    if (!g_tree.HasString(node, "device_type", "cpu") ||
        (g_tree.Property(node, "status", statusSize) != nullptr &&
         !g_tree.HasString(node, "status", "okay") && !g_tree.HasString(node, "status", "ok"))) {
        return;
    }
    size_t      size;
    const auto* reg = g_tree.Property(node, "reg", size);
    if (size == 4 * g_cpuAddressCells) {
        const auto visit = *static_cast<void (**)(uint64_t) noexcept>(context);
        visit(DeviceTree::ReadCells(reg, g_cpuAddressCells) & kAffinity);
    }
}

}  // namespace

/**
 * @brief Extracts the RAM, CPU bus, PSCI and GIC descriptions from the FDT.
 * @return True with valid firmware and a recognized RAM bank.
 */
bool ReadVirtTopology() noexcept {
    if (!g_tree.Initialize(g_bootTree, g_bootTreeBytes)) {
        return false;
    }
    g_addressCells = CellCount(g_tree.Root(), "#address-cells", 2);
    g_sizeCells    = CellCount(g_tree.Root(), "#size-cells", 1);
    if (g_addressCells == 0 || g_sizeCells == 0) {
        return false;
    }
    g_tree.VisitChildren(g_tree.Root(), ReadRootChild, nullptr);
    g_cpuAddressCells = CellCount(g_cpus, "#address-cells", 2);
    if (g_tree.HasString(g_psci, "method", "hvc")) {
        g_method = PsciMethod::HVC;
    } else if (g_tree.HasString(g_psci, "method", "smc")) {
        g_method = PsciMethod::SMC;
    }
    return g_ramEnd != 0 && g_cpus != nullptr && g_cpuAddressCells != 0;
}

/**
 * @brief Enumerates firmware CPU nodes through the shared device-tree reader.
 * @param visit Callback for each enabled CPU's hardware affinity.
 */
void VisitVirtCpus(void (*visit)(uint64_t affinity) noexcept) noexcept {
    g_tree.VisitChildren(g_cpus, VisitCpu, &visit);
}

/**
 * @brief Masks MPIDR down to Aff3, Aff2, Aff1 and Aff0.
 * @return Current hardware affinity.
 */
uint64_t HardwareCpuAffinity() noexcept {
    uint64_t mpidr;
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    return mpidr & kAffinity;
}

/**
 * @brief Returns the RAM bound used for boot allocations.
 * @return Exclusive physical end of the contiguous RAM bank.
 */
uintptr_t VirtRamEnd() noexcept {
    return g_ramEnd;
}

/**
 * @brief Reads all root memory tuples without treating gaps as usable RAM.
 * @param visit Callback receiving each enabled RAM range.
 */
void VisitVirtRam(void (*visit)(uintptr_t, uintptr_t) noexcept) noexcept {
    g_tree.VisitChildren(
        g_tree.Root(),
        [](const char*, DeviceTree::Node node, void* context) noexcept {
            if (!g_tree.HasString(node, "device_type", "memory") ||
                g_tree.HasString(node, "status", "disabled")) {
                return;
            }
            auto      notify = *static_cast<decltype(visit)*>(context);
            uintptr_t base;
            size_t    bytes;
            for (unsigned i = 0; ReadRegion(node, i, base, bytes); ++i) {
                if (base >= kVirtRam) {
                    notify(base, base + bytes);
                }
            }
        },
        &visit);
}

/**
 * @brief Finds contiguous mapped memory below any preserved firmware regions.
 * @param first First candidate byte within a firmware RAM range.
 * @param limit Exclusive end within that range.
 * @return Exclusive physical bound.
 */
uintptr_t VirtAllocationEnd(uintptr_t first, uintptr_t limit) noexcept {
    AllocationRange range{
        first, g_uefiBoot && g_bootTree < limit ? g_bootTree : limit, g_addressCells, g_sizeCells};
    if (first >= range.end_) {
        return first;
    }

    /*
     * The firmware reader validated the structure offset. The packed reservation list
     * precedes it, contains 64-bit address/size pairs, and ends with an all-zero pair.
     */
    const auto*  tree      = reinterpret_cast<const uint8_t*>(g_bootTree);
    const size_t offset    = DeviceTree::ReadCells(tree + 16, 1);
    const size_t structure = DeviceTree::ReadCells(tree + 8, 1);
    if (offset < 40 || offset % 8 != 0 || offset > structure) {
        return first;
    }
    for (size_t cursor = offset; structure - cursor >= 16; cursor += 16) {
        const uint64_t base = DeviceTree::ReadCells(tree + cursor, 2);
        const uint64_t size = DeviceTree::ReadCells(tree + cursor + 8, 2);
        if (base == 0 && size == 0) {
            if (g_reservedMemory != nullptr) {
                range.address_cells_ =
                    CellCount(g_reservedMemory, "#address-cells", g_addressCells);
                range.size_cells_ = CellCount(g_reservedMemory, "#size-cells", g_sizeCells);
                if (range.address_cells_ == 0 || range.size_cells_ == 0) {
                    return first;
                }
                g_tree.VisitChildren(g_reservedMemory, VisitReservedMemory, &range);
            }
            return range.end_;
        }
        BoundByReservation(range, base, size);
    }
    return first;
}

/**
 * @brief Checks whether the device tree supplies a supported PSCI conduit.
 * @return True for HVC or SMC.
 */
bool HasVirtPsci() noexcept {
    return g_method != PsciMethod::UNAVAILABLE;
}

void RequestSystemPower(bool restart) noexcept {
    if (!HasVirtPsci()) {
        return;
    }

    constexpr uint32_t kSystemOff         = 0x84000008;
    constexpr uint32_t kSystemReset       = 0x84000009;
    register uint64_t  function asm("x0") = restart ? kSystemReset : kSystemOff;
    if (g_method == PsciMethod::HVC) {
        asm volatile("dsb sy; hvc #0" : "+r"(function) : : "x1", "x2", "x3", "memory");
    } else {
        asm volatile("dsb sy; smc #0" : "+r"(function) : : "x1", "x2", "x3", "memory");
    }
}

/**
 * @brief Invokes PSCI CPU_ON using the selected conduit.
 * @param affinity Target processor address.
 * @param entry Secondary boot code address.
 * @param context Pointer to the target's boot record.
 * @return Firmware status.
 */
int StartVirtCpu(uint64_t affinity, uintptr_t entry, uintptr_t context) noexcept {
    register uint64_t function asm("x0") = 0xc4000003;
    register uint64_t target asm("x1")   = affinity;
    register uint64_t address asm("x2")  = entry;
    register uint64_t cookie asm("x3")   = context;
    if (g_method == PsciMethod::HVC) {
        asm volatile("hvc #0"
                     : "+r"(function), "+r"(target), "+r"(address), "+r"(cookie)
                     :
                     : "memory");
    } else {
        asm volatile("smc #0"
                     : "+r"(function), "+r"(target), "+r"(address), "+r"(cookie)
                     :
                     : "memory");
    }
    return static_cast<int>(function);
}

/**
 * @brief Checks the discovered GIC binding.
 * @return True when a GICv3 controller is present.
 */
bool HasVirtGicV3() noexcept {
    return g_gic != nullptr;
}

/**
 * @brief Reads the physical distributor base.
 * @return GICD address, or zero on malformed firmware.
 */
uintptr_t VirtGicDistributor() noexcept {
    uintptr_t base;
    size_t    size;
    return ReadRegion(g_gic, 0, base, size) ? base : 0;
}

/**
 * @brief Walks the redistributor regions before any optional legacy CPU interfaces.
 * @param visit Callback for each region's validated base and size.
 */
void VisitVirtRedistributors(void (*visit)(uintptr_t base, size_t size) noexcept) noexcept {
    size_t      length;
    const auto* property = g_tree.Property(g_gic, "#redistributor-regions", length);
    const auto  regions  = length == 4 ? DeviceTree::ReadCells(property, 1) : 1;
    for (unsigned index = 0; index < regions; ++index) {
        uintptr_t base;
        size_t    size;
        if (!ReadRegion(g_gic, index + 1, base, size)) {
            break;
        }
        visit(base, size);
    }
}

/**
 * @brief Reads the firmware's optional nonstandard redistributor spacing.
 * @return Stride in bytes, or zero when absent.
 */
size_t VirtRedistributorStride() noexcept {
    size_t      length;
    const auto* property = g_tree.Property(g_gic, "redistributor-stride", length);
    return length == 8 ? DeviceTree::ReadCells(property, 2) : 0;
}

/**
 * @brief Reports that firmware supplied the copied device tree.
 * @return True for a tagged EFI boot.
 */
bool IsUefiBoot() noexcept {
    return g_uefiBoot;
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Records the copied device tree when the Arm64 entry received the EFI boot tag.
 * @param tree Physical address of the FDT.
 * @param tag Register value identifying the boot protocol.
 * @param bytes Number of readable bytes at tree.
 */
extern "C" void MiniOSArm64BootInfo(uintptr_t tree, uint64_t tag, size_t bytes) noexcept {
    using namespace XOS::MiniOS::Detail;
    if (tag != MINIOS_UEFI_BOOT_TAG || tree < kVirtRam || tree >= kBootWindowEnd || tree % 8 != 0 ||
        bytes < 40 || bytes > kFdtReserve || bytes > kBootWindowEnd - tree) {
        return;
    }
    g_bootTree      = tree;
    g_bootTreeBytes = bytes;
    g_uefiBoot      = true;
}
