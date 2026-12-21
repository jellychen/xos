/**
 * @file adaptive-pages.cc
 * @brief Demand allocation from RAM following the kernel and its exception stacks.
 */

#include "arch/armv6/adaptive-pages.h"

#include "arch/foreground.h"
#include "kernel/page-pool.h"
#include "kernel/placement.h"

extern "C" char __image_end[];

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The user L2 table replaces one 1 MiB identity section. Its physical range
 * cannot supply supervisor pointers even when the board has more RAM.
 */
constexpr uintptr_t kHoleEnd    = kForegroundBase + (1u << 20);
constexpr uintptr_t kMinimumRam = 192 * 1024;
constexpr uintptr_t kMaximumRam = 256 * 1024 * 1024;

/**
 * @brief Free storage carries its own link, with no per-page startup table.
 */
struct FreePage {
    /**
     * @brief Previous free page or null at the end of the recycled list.
     */
    FreePage* next_;
};

constinit FreePage* g_recycled = nullptr;
constinit uintptr_t g_next     = 0;
constinit uintptr_t g_end      = 0;
constinit size_t    g_capacity = 0;
constinit size_t    g_free     = 0;

}  // namespace

/**
 * @brief Accepts a single zero-based memory tag or uses the minimum boot contract.
 */
void InitializeAdaptivePages() noexcept {
    const auto* tag = reinterpret_cast<const volatile uint32_t*>(0x100);
    g_end           = kMinimumRam;
    if (tag[0] == 4 && tag[1] == 0x54410002 && !tag[3]) {
        const uintptr_t bytes = tag[2];
        if (bytes <= kMaximumRam) {
            g_end = bytes & ~(kPageSize - 1);
        }
    }
    const auto top    = reinterpret_cast<uintptr_t>(__image_end);
    g_next            = (top + kPageSize - 1) & ~(kPageSize - 1);
    const auto lowEnd = g_end < kForegroundBase ? g_end : kForegroundBase;
    const auto low    = lowEnd > g_next ? lowEnd - g_next : 0;
    const auto high   = g_end > kHoleEnd ? g_end - kHoleEnd : 0;
    g_capacity        = (low + high) / kPageSize;
    g_free            = g_capacity;
}

uintptr_t AdaptiveRamEnd() noexcept {
    return g_end;
}

size_t PageCapacity() noexcept {
    return g_capacity;
}

size_t CountFreePages() noexcept {
    return g_free;
}

/**
 * @brief Reuses a released slot before advancing into untouched RAM.
 * @return Cleared page or null on exhaustion.
 */
Page* AllocatePage() noexcept {
    if (!g_free) {
        return nullptr;
    }
    void* storage;
    if (g_recycled) {
        storage    = g_recycled;
        g_recycled = g_recycled->next_;
    } else {
        if (g_next == kForegroundBase) {
            g_next = kHoleEnd;
        }
        storage = reinterpret_cast<void*>(g_next);
        g_next += kPageSize;
    }
    --g_free;
    return new (storage) Page{};
}

/**
 * @brief Returns one page to the intrusive stack under the single-core kernel gate.
 * @param page Exclusive live page previously allocated by this pool.
 */
void ReleasePage(Page& page) noexcept {
    g_recycled = new (&page) FreePage{g_recycled};
    ++g_free;
}

}  // namespace XOS::MiniOS::Detail
