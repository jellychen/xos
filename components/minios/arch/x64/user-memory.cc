/**
 * @file user-memory.cc
 * @brief x86-64 user page table and execute protection.
 */

#include "arch/pc-common/user-memory.h"
#include "arch/foreground-smp.h"

extern "C" uint64_t MiniOSPcPageRoot[];
extern "C" uint64_t MiniOSPcPageDirectoryPointer[];
extern "C" uint64_t MiniOSPcPageDirectory[];

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Only the user aperture replaces one huge page in the existing supervisor identity map.
 */
alignas(4096) constinit uint64_t g_userTable[512]{};
constexpr uint64_t kNoExecute = uint64_t{1} << 63;

}  // namespace

/**
 * @brief Enables NX and creates a user page table beneath the live boot page directories.
 * @return True when NX is available and the user table is installed.
 */
bool InitializePcUserMemory() noexcept {
    uint32_t eax = 0x80000001;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
    asm volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if ((edx & (1u << 20)) == 0) {
        return false;
    }

    constexpr uint32_t efer = 0xc0000080;
    asm volatile("rdmsr" : "=a"(eax), "=d"(edx) : "c"(efer));
    eax |= 1 << 11;
    asm volatile("wrmsr" : : "a"(eax), "d"(edx), "c"(efer) : "memory");
    uintptr_t control;
    asm volatile("mov %%cr0, %0" : "=r"(control));
    control |= 1 << 16;
    asm volatile("mov %0, %%cr0" : : "r"(control) : "memory");

    /*
     * Supervisor-only uncached xAPIC window at 10 MiB.
     */
    MiniOSPcPageDirectory[4] = 0xfec0009b;
    MiniOSPcPageDirectory[5] = 0xfee0009b;
    MiniOSPcPageRoot[0] |= 4;
    MiniOSPcPageDirectoryPointer[0] |= 4;
    MiniOSPcPageDirectory[kForegroundBase >> 21] = reinterpret_cast<uintptr_t>(g_userTable) | 7;
    asm volatile("mov %0, %%cr3" : : "r"(MiniOSPcPageRoot) : "memory");
    return true;
}

/**
 * @brief Updates one x86-64 user page with independent write and execute protection.
 * @param page Index within the user window.
 * @param physical Page-aligned physical address, or zero.
 * @param writable True for a writable page.
 * @param executable True for an executable page.
 */
void SetForegroundPage(unsigned page, uintptr_t physical, bool writable, bool executable) noexcept {
    g_userTable[page] =
        physical == 0 ? 0 : physical | 5 | (writable ? 2 : 0) | (executable ? 0 : kNoExecute);
    InvalidateForegroundSlices();
    const uintptr_t address = kForegroundBase + page * kForegroundPageBytes;
    asm volatile("invlpg (%0)" : : "r"(address) : "memory");
}

}  // namespace XOS::MiniOS::Detail
