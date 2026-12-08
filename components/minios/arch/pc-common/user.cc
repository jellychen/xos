/**
 * @file user.cc
 * @brief PC task-state descriptor and foreground entry initialization.
 */

#include "arch/pc-common/user-memory.h"

extern "C" unsigned char MiniOSPcTssDescriptor[];

namespace XOS::MiniOS::Detail {
namespace {

// TSS holds only the ring-0 stack and an I/O bitmap offset outside the descriptor limit.
alignas(16) constinit unsigned char g_tss[104]{};
alignas(16) constinit unsigned char g_trapStack[8192]{};
constinit bool g_initialized = false;

}  // namespace

/**
 * @brief Installs the ring-3 trap stack and paging protection exactly once.
 * @return True when user entry is available.
 */
bool InitializeForeground() noexcept {
    if (g_initialized) {
        return true;
    }
    if (!InitializePcUserMemory()) {
        return false;
    }

    const auto top = reinterpret_cast<uintptr_t>(g_trapStack + sizeof(g_trapStack));
    for (unsigned byte = 0; byte < sizeof(top); ++byte) {
        g_tss[4 + byte] = static_cast<unsigned char>(top >> (8 * byte));
    }
#if defined(__i386__)
    g_tss[8] = 0x10;
#endif
    g_tss[102] = sizeof(g_tss);

    const auto base       = reinterpret_cast<uintptr_t>(g_tss);
    auto*      descriptor = MiniOSPcTssDescriptor;
    descriptor[0]         = sizeof(g_tss) - 1;
    descriptor[2]         = static_cast<unsigned char>(base);
    descriptor[3]         = static_cast<unsigned char>(base >> 8);
    descriptor[4]         = static_cast<unsigned char>(base >> 16);
    descriptor[5]         = 0x89;
    descriptor[7]         = static_cast<unsigned char>(base >> 24);
#if defined(__x86_64__)
    for (unsigned byte = 0; byte < 4; ++byte) {
        descriptor[8 + byte] = static_cast<unsigned char>(base >> (32 + 8 * byte));
    }
#endif
    asm volatile("ltr %w0" : : "r"(uint16_t{0x30}) : "memory");
    g_initialized = true;
    return true;
}

/**
 * @brief Completes loading on the PC's coherent instruction and data caches.
 */
void SynchronizeForegroundCode() noexcept {
}

}  // namespace XOS::MiniOS::Detail
