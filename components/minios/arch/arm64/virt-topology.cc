/**
 * @file virt-topology.cc
 * @brief Decodes the CPU and GIC configuration published by QEMU Arm virt.
 */

#include "arch/arm64/virt-topology.h"

#include "arch/arm64/boot-info.h"
#include "arch/arm64/device-tree.h"

namespace XOS::MiniOS::Detail {
namespace {

// Bare-metal QEMU virt places the FDT at the start of RAM and reserves the first MiB.
constexpr uintptr_t kVirtRam      = 0x40000000;
constexpr size_t    kFdtReserve   = 1024 * 1024;
constexpr uintptr_t kMappedRamEnd = 0x80000000;
constexpr uint64_t  kAffinity     = 0xff00ffffffull;

// Node and bus metadata are read once before any secondary CPU can run.
constinit DeviceTree       g_tree{};
constinit uintptr_t        g_bootTree      = kVirtRam;
constinit size_t           g_bootTreeBytes = kFdtReserve;
constinit bool             g_uefiBoot      = false;
constinit DeviceTree::Node g_cpus{};
constinit DeviceTree::Node g_psci{};
constinit DeviceTree::Node g_gic{};
constinit uintptr_t        g_ramEnd{};
constinit unsigned         g_addressCells{};
constinit unsigned         g_sizeCells{};
constinit unsigned         g_cpuAddressCells{};

// PSCI accepts either a hypervisor call or a secure monitor call.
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
    } else if (g_tree.HasString(node, "device_type", "memory")) {
        uintptr_t base;
        size_t    size;
        if (ReadRegion(node, 0, base, size) && base == kVirtRam) {
            g_ramEnd = base + size;
        }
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
 * @brief Checks whether the device tree supplies a supported PSCI conduit.
 * @return True for HVC or SMC.
 */
bool HasVirtPsci() noexcept {
    return g_method != PsciMethod::UNAVAILABLE;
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
    if (tag != MINIOS_UEFI_BOOT_TAG || tree < kVirtRam || tree >= kMappedRamEnd || tree % 8 != 0 ||
        bytes < 40 || bytes > kFdtReserve || bytes > kMappedRamEnd - tree) {
        return;
    }
    g_bootTree      = tree;
    g_bootTreeBytes = bytes;
    g_uefiBoot      = true;
}
