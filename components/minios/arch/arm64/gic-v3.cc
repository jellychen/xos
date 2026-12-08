/**
 * @file gic-v3.cc
 * @brief Programs GICv3 redistributors and routes interrupts by hardware CPU affinity.
 */

#include "arch/arm64/gic-v3.h"

#include "arch/arm64/clock.h"
#include "arch/arm64/smp.h"
#include "arch/arm64/virt-topology.h"
#include "drivers/mmio.h"

namespace XOS::MiniOS::Detail {
namespace {

// Redistributor control, identification, sleep state and local interrupt frame.
constexpr uintptr_t kRedistributorType  = 0x0008;
constexpr uintptr_t kRedistributorWake  = 0x0014;
constexpr size_t    kLocalInterrupts    = 0x10000;
constexpr size_t    kRedistributorBytes = 0x20000;

// Register offsets shared by the distributor and the per-CPU local interrupt bank.
constexpr uintptr_t kGroup          = 0x0080;
constexpr uintptr_t kEnable         = 0x0100;
constexpr uintptr_t kDisable        = 0x0180;
constexpr uintptr_t kPriority       = 0x0400;
constexpr uintptr_t kRoute          = 0x6000;
constexpr uint32_t  kAffinityRoute  = 1u << 4;
constexpr uint32_t  kGroupOne       = 1u << 1;
constexpr uint32_t  kWritesPending  = 1u << 31;
constexpr unsigned  kFirstSharedIrq = 32;

// Resolved once, before worker CPUs or per-device IRQ initialization.
constinit uintptr_t g_distributor{};

/**
 * @brief Packs MPIDR's four affinity levels in redistributor tag format.
 * @param affinity Architecture-defined hardware affinity.
 * @return Concatenated Aff3, Aff2, Aff1 and Aff0 bytes.
 */
uint32_t RedistributorAffinity(uint64_t affinity) noexcept {
    return static_cast<uint32_t>((affinity >> 8) & 0xff000000) | (affinity & 0xffffff);
}

/**
 * @brief Associates each redistributor frame with the CPU listed in the FDT.
 * @param base Start of one physical redistributor region.
 * @param size Byte count in the region.
 */
void FindRedistributors(uintptr_t base, size_t size) noexcept {
    const size_t stride = VirtRedistributorStride();
    for (size_t offset = 0; offset <= size && size - offset >= kRedistributorBytes;) {
        const uintptr_t address = base + offset;
        const uint64_t  type =
            *reinterpret_cast<volatile const uint64_t*>(address + kRedistributorType);
        for (unsigned cpu = 0; cpu < CpuCount(); ++cpu) {
            if (RedistributorAffinity(CpuAffinity(cpu)) == type >> 32) {
                SetCpuInterruptTarget(cpu, address);
                break;
            }
        }
        if ((type & (1u << 4)) != 0) {
            break;
        }
        // With virtual LPIs the architectural frame includes two extra 64 KiB pages.
        const size_t step = stride != 0 ? stride : kRedistributorBytes << ((type >> 1) & 1);
        if (step < kRedistributorBytes || step > size - offset) {
            break;
        }
        offset += step;
    }
}

/**
 * @brief Waits until the distributor has applied interrupt-enable changes.
 * @return True after the write-pending bit clears.
 */
bool WaitDistributor() noexcept {
    const uint64_t deadline = CounterNow() + CounterInterval(1);
    while ((Mmio32(g_distributor) & kWritesPending) != 0) {
        if (CounterNow() >= deadline) {
            return false;
        }
        asm volatile("yield");
    }
    return true;
}

}  // namespace

/**
 * @brief Programs Group 1 affinity routing and locates all redistributor frames.
 * @return True when boot CPU interrupts can be enabled.
 */
bool InitializeGicV3() noexcept {
    g_distributor = VirtGicDistributor();
    if (g_distributor == 0) {
        return false;
    }
    VisitVirtRedistributors(FindRedistributors);
    Mmio32(g_distributor) = 0;
    if (!WaitDistributor()) {
        return false;
    }
    const unsigned blocks = (Mmio32(g_distributor + 4) & 31) + 1;
    for (unsigned block = 1; block < blocks; ++block) {
        Mmio32(g_distributor + kDisable + 4 * block) = 0xffffffff;
        Mmio32(g_distributor + kGroup + 4 * block)   = 0xffffffff;
    }
    if (!WaitDistributor()) {
        return false;
    }
    Mmio32(g_distributor) = kAffinityRoute;
    if (!WaitDistributor()) {
        return false;
    }
    Mmio32(g_distributor) = kAffinityRoute | kGroupOne;
    return WaitDistributor() && InitializeGicV3Cpu();
}

/**
 * @brief Wakes the redistributor and unmasks Group 1 at this CPU's system interface.
 * @return False if the CPU has no interrupt interface or if it failed to wake.
 */
bool InitializeGicV3Cpu() noexcept {
    const uintptr_t redistributor = CpuInterruptTarget(CpuIndex());
    if (redistributor == 0) {
        return false;
    }
    Mmio32(redistributor + kRedistributorWake) =
        Mmio32(redistributor + kRedistributorWake) & ~(1u << 1);
    const uint64_t deadline = CounterNow() + CounterInterval(1);
    while ((Mmio32(redistributor + kRedistributorWake) & (1u << 2)) != 0) {
        if (CounterNow() >= deadline) {
            return false;
        }
        asm volatile("yield");
    }
    Mmio32(redistributor + kLocalInterrupts + kGroup) = 0xffffffff;

    uint64_t scratch;
    asm volatile(
        "mrs %0, ICC_SRE_EL1; orr %0, %0, #7; msr ICC_SRE_EL1, %0; isb\n"
        "msr ICC_PMR_EL1, %1; msr ICC_BPR1_EL1, xzr; msr ICC_CTLR_EL1, xzr\n"
        "msr ICC_IGRPEN1_EL1, %2; isb"
        : "=&r"(scratch)
        : "r"(0xffull), "r"(1ull)
        : "memory");
    return true;
}

/**
 * @brief Enables an IRQ in the owner register bank and routes SPIs to CPU 0.
 * @param interrupt GIC interrupt ID.
 */
void EnableGicV3Interrupt(unsigned interrupt) noexcept {
    uintptr_t registers = g_distributor;
    if (interrupt < kFirstSharedIrq) {
        registers = CpuInterruptTarget(CpuIndex()) + kLocalInterrupts;
    } else {
        *reinterpret_cast<volatile uint64_t*>(g_distributor + kRoute + 8 * interrupt) =
            CpuAffinity(0);
    }
    *reinterpret_cast<volatile uint8_t*>(registers + kPriority + interrupt) = 0xa0;
    Mmio32(registers + kEnable + 4 * (interrupt / 32)) = 1u << (interrupt % 32);
}

/**
 * @brief Encodes a unicast SGI with the destination's full cluster and target-list affinity.
 * @param interrupt Software-generated interrupt ID.
 * @param cpu Destination logical CPU.
 */
void SendGicV3Sgi(unsigned interrupt, unsigned cpu) noexcept {
    const uint64_t affinity = CpuAffinity(cpu);
    const uint64_t aff0     = affinity & 0xff;
    const uint64_t aff1     = (affinity >> 8) & 0xff;
    const uint64_t aff2     = (affinity >> 16) & 0xff;
    const uint64_t aff3     = (affinity >> 32) & 0xff;
    const uint64_t target   = (aff3 << 48) | ((aff0 >> 4) << 44) | (aff2 << 32) |
                            (static_cast<uint64_t>(interrupt) << 24) | (aff1 << 16) |
                            (1ull << (aff0 & 15));
    asm volatile("dsb ishst; msr ICC_SGI1R_EL1, %0; isb" : : "r"(target) : "memory");
}

/**
 * @brief Acknowledges the active Group 1 interrupt.
 * @return Interrupt ID or a spurious interrupt ID.
 */
unsigned BeginGicV3Interrupt() noexcept {
    uint64_t token;
    asm volatile("mrs %0, ICC_IAR1_EL1" : "=r"(token) : : "memory");
    return static_cast<unsigned>(token);
}

/**
 * @brief Completes an interrupt after the source is deasserted.
 * @param token Interrupt ID returned by the controller.
 */
void EndGicV3Interrupt(unsigned token) noexcept {
    if (token < 1020) {
        asm volatile("dsb sy; msr ICC_EOIR1_EL1, %0; isb"
                     :
                     : "r"(static_cast<uint64_t>(token))
                     : "memory");
    }
}

}  // namespace XOS::MiniOS::Detail
