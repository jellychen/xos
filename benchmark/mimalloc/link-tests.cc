/**
 * @file link-tests.cc
 * @brief Verifies that linking alone replaces allocation without calling the module API.
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#if defined(__APPLE__)
#include <malloc/malloc.h>
#elif defined(_WIN32)
#include <windows.h>
#else
/**
 * @brief Probes ownership without pulling an object from a static archive.
 * @param address Live allocation to check when the symbol is already linked.
 * @return True when mimalloc owns the allocation.
 */
extern "C" bool mi_any_heap_contains(const void* address) __attribute__((weak));
#endif

namespace {

/**
 * @brief Forces a standard allocation before main.
 */
void* const kStartupBlock = std::malloc(73);

/**
 * @brief Verifies ownership without forcing the linker to include the allocator.
 * @param block A live standard allocation.
 * @return True if the link activated the platform allocation override.
 */
bool CheckOverride(const void* block) {
    if (block == nullptr) {
        return false;
    }
#if defined(__APPLE__)
    // The allocation must belong to the zone registered by mimalloc.
    auto* const zone = malloc_zone_from_ptr(block);
    const char* name = zone == nullptr ? nullptr : malloc_get_zone_name(zone);
    return name != nullptr && std::strcmp(name, "mimalloc") == 0;
#elif defined(_WIN32)
    // The DLL must already be loaded by the executable's import table.
    const auto dll = GetModuleHandleW(L"mimalloc.dll");

    // Match the upstream C calling convention, including on 32-bit Windows.
    using ContainsAddress = bool(__cdecl*)(const void*);
    const auto contains =
        dll == nullptr
            ? nullptr
            : reinterpret_cast<ContainsAddress>(GetProcAddress(dll, "mi_any_heap_contains"));
    return contains != nullptr && contains(block);
#else
    /*
     * A weak reference stays unresolved if the linker discarded the archive. Directly checking
     * the block also works for static ELF executables and Wasm modules without a dynamic loader.
     */
    return mi_any_heap_contains != nullptr && mi_any_heap_contains(block);
#endif
}

}  // namespace

/**
 * @brief Checks a startup C allocation, global operator new and the default STL allocator.
 * @return Zero when all three standard allocation paths use mimalloc.
 */
int main() {
    /*
     * Keep all allocations live while probing their actual addresses.
     */
    void* const            cppBlock = ::operator new(221);
    const std::vector<int> values(256, 7);
    const bool             overridden =
        CheckOverride(kStartupBlock) && CheckOverride(cppBlock) && CheckOverride(values.data());
    ::operator delete(cppBlock);
    std::free(kStartupBlock);

    if (!overridden) {
        std::fputs("Linking mimalloc alone did not replace standard allocation\n", stderr);
        return 1;
    }
    return 0;
}
