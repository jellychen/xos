/**
 * @file user-memory.cc
 * @brief 32-bit x86 supervisor identity map and separately mapped user pages.
 */

#include "arch/pc-common/user-memory.h"
#include "arch/foreground-smp.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Both layouts retain the same low supervisor window and the same user virtual addresses.
 */
alignas(4096) constinit uint32_t g_directory[1024]{};
alignas(4096) constinit uint32_t g_userTable[1024]{};
alignas(32) constinit uint64_t g_paeRoot[4]{};
alignas(4096) constinit uint64_t g_paeDirectory[512]{};
alignas(4096) constinit uint64_t g_paeTable[512]{};
constinit bool     g_hasNx    = false;
constexpr uint64_t kNoExecute = uint64_t{1} << 63;

/**
 * @brief Queries the extended CPU feature leaf before enabling execute protection.
 * @return True when the CPU provides PAE and NX.
 */
bool HasExecuteProtection() noexcept {
    uint32_t eax = 1;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
    asm volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if ((edx & (1u << 6)) == 0) {
        return false;
    }
    eax = 0x80000000;
    asm volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (eax < 0x80000001) {
        return false;
    }
    eax = 0x80000001;
    asm volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (edx & (1u << 20)) != 0;
}

/**
 * @brief Enables NX and prepares the PAE version of the bootstrap address space.
 * @return Low physical address for CR3.
 */
uintptr_t PreparePae() noexcept {
    constexpr uint32_t efer = 0xc0000080;
    uint32_t           low;
    uint32_t           high;
    asm volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(efer));
    low |= 1 << 11;
    asm volatile("wrmsr" : : "a"(low), "d"(high), "c"(efer) : "memory");

    g_paeRoot[0]                          = reinterpret_cast<uintptr_t>(g_paeDirectory) | 1;
    g_paeDirectory[4]                     = 0xfec0009b;
    g_paeDirectory[5]                     = 0xfee0009b;
    g_paeDirectory[0]                     = 0x83;
    g_paeDirectory[kForegroundBase >> 21] = reinterpret_cast<uintptr_t>(g_paeTable) | 7;
    return reinterpret_cast<uintptr_t>(g_paeRoot);
}

}  // namespace

/**
 * @brief Enables paging, using PAE with NX when supported by the processor.
 * @return True after installing the page directory.
 */
bool InitializePcUserMemory() noexcept {
    /*
     * The non-PAE 4 MiB entry starts 2 MiB below the local APIC.
     */
    g_directory[2]                     = 0xfec0009b;
    g_directory[0]                     = 0x83;
    g_directory[kForegroundBase >> 22] = reinterpret_cast<uintptr_t>(g_userTable) | 7;
    g_hasNx                            = HasExecuteProtection();
    uintptr_t control;
    asm volatile("mov %%cr4, %0" : "=r"(control));
    control |= (1 << 4) | (g_hasNx ? 1 << 5 : 0);
    asm volatile("mov %0, %%cr4" : : "r"(control) : "memory");
    const uintptr_t directory = g_hasNx ? PreparePae() : reinterpret_cast<uintptr_t>(g_directory);
    asm volatile("mov %0, %%cr3" : : "r"(directory) : "memory");
    asm volatile("mov %%cr0, %0" : "=r"(control));
    control |= (uintptr_t{1} << 31) | (uintptr_t{1} << 16);
    asm volatile("mov %0, %%cr0" : : "r"(control) : "memory");
    return true;
}

/**
 * @brief Updates one page, applying execute protection when PAE with NX is active.
 * @param page Index within the user window.
 * @param backing Page-aligned physical address, or zero.
 * @param writable True for a writable page.
 * @param executable True for an executable page.
 */
void SetForegroundPage(unsigned page, uintptr_t backing, bool writable, bool executable) noexcept {
    const uint32_t entry = backing == 0 ? 0 : backing | 5 | (writable ? 2 : 0);
    if (g_hasNx) {
        /*
         * A sibling can walk this table during stack creation. Publish NX and
         * the physical frame together, even with a 32-bit kernel.
         */
        const uint64_t descriptor = entry | (entry != 0 && !executable ? kNoExecute : 0);
        __atomic_store_n(&g_paeTable[page], descriptor, __ATOMIC_RELEASE);
    } else {
        g_userTable[page] = entry;
    }
    InvalidateForegroundSlices();
    const uintptr_t address = kForegroundBase + page * kForegroundPageBytes;
    asm volatile("invlpg (%0)" : : "r"(address) : "memory");
}

}  // namespace XOS::MiniOS::Detail
