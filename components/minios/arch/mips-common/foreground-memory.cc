/**
 * @file foreground-memory.cc
 * @brief Paired MIPS32 TLB mappings for isolated foreground user memory.
 */

#include "arch/foreground.h"

namespace XOS::MiniOS::Detail {
namespace {

// One indexed TLB entry maps two 4 KiB pages. Kernel aliases reside in direct-mapped kseg0.
constinit uintptr_t g_backing[kForegroundPageCount]{};
constinit uint32_t  g_entryLo[kForegroundPageCount]{};
constinit unsigned  g_tlbCount        = 0;
constinit unsigned  g_dataLine        = 0;
constinit unsigned  g_instructionLine = 0;

/**
 * @brief Writes one indexed pair in ASID zero, with no variable page size.
 * @param index Hardware TLB slot.
 * @param address Pair-aligned virtual base.
 * @param even Encoded low half for the even page.
 * @param odd Encoded low half for the odd page.
 */
void SetPair(unsigned index, uintptr_t address, uint32_t even, uint32_t odd) noexcept {
    asm volatile("mtc0 %0, $0; mtc0 %1, $10; mtc0 %2, $2; mtc0 %3, $3; ehb; tlbwi; ehb"
                 :
                 : "r"(index), "r"(address), "r"(even), "r"(odd)
                 : "memory");
}

}  // namespace

/**
 * @brief Reserves sufficient indexed TLB slots for the guarded foreground window.
 * @return True when the CPU has sufficient 4 KiB page pairs.
 */
bool InitializeForeground() noexcept {
    if (g_tlbCount != 0) {
        return true;
    }

    uint32_t configuration;
    asm volatile("mfc0 %0, $16, 1" : "=r"(configuration));
    const unsigned count = ((configuration >> 25) & 0x3f) + 1;
    if (count < kForegroundPageCount / 2) {
        return false;
    }
    g_tlbCount        = count;
    g_dataLine        = (configuration >> 10) & 7;
    g_instructionLine = (configuration >> 19) & 7;

    asm volatile("mtc0 $zero, $5; mtc0 $zero, $6; ehb" ::: "memory");
    for (unsigned index = 0; index < count; ++index) {
        SetPair(index, 0x7f000000u + index * 8192, 0, 0);
    }
    return true;
}

/**
 * @brief Installs a valid user mapping, optionally permitting stores with the Dirty bit.
 * @param page Index of the foreground page.
 * @param backing Kernel kseg0 address, or zero.
 * @param writable True for a writable page.
 * @param executable Unused on the Malta 24Kf, whose TLB cannot independently disable execution.
 */
void SetForegroundPage(unsigned page, uintptr_t backing, bool writable, bool executable) noexcept {
    static_cast<void>(executable);
    g_backing[page] = backing;
    // Uncached user aliases, with TLB V set and D set only on writable mappings.
    g_entryLo[page] = backing == 0 ? 0 : ((backing & 0x1fffffffu) >> 6) | 0x12 | (writable ? 4 : 0);
    const unsigned even = page & ~1u;
    SetPair(
        page / 2,
        kForegroundBase + even * kForegroundPageBytes,
        g_entryLo[even],
        g_entryLo[even + 1]);
}

/**
 * @brief Publishes kernel writes to uncached user aliases before entering the image.
 */
void SynchronizeForegroundCode() noexcept {
    for (uintptr_t backing : g_backing) {
        if (backing == 0) {
            continue;
        }
        if (g_dataLine != 0) {
            for (size_t offset = 0; offset < kForegroundPageBytes; offset += 2u << g_dataLine) {
                asm volatile("cache 0x15, 0(%0)" : : "r"(backing + offset) : "memory");
            }
        }
        if (g_instructionLine != 0) {
            for (size_t offset = 0; offset < kForegroundPageBytes;
                 offset += 2u << g_instructionLine) {
                asm volatile("cache 0x10, 0(%0)" : : "r"(backing + offset) : "memory");
            }
        }
    }
    asm volatile("sync; ehb" ::: "memory");
}

}  // namespace XOS::MiniOS::Detail
