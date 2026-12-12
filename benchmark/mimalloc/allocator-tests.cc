/**
 * @file allocator-tests.cc
 * @brief Checks wrapper contracts and ownership of ordinary C++ container allocations.
 */

#include <common/mimalloc/mimalloc.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#if !defined(__wasi__) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
#include <thread>
#endif

namespace {

namespace Alloc = XOS::Common::Mimalloc;

/**
 * @brief Exercises allocation of elements stricter than the default heap alignment.
 */
struct alignas(128) AlignedValue {};

/**
 * @brief Reports a failed invariant in both release and debug builds.
 * @param condition Whether the invariant holds.
 * @param message Description of the failing operation.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

/**
 * @brief Tests resizing, overflow, alignment, and release of raw storage.
 */
void CheckAllocation() {
    // Allocate and fill real storage so growth can be checked after a move.
    auto* block = static_cast<unsigned char*>(Alloc::Allocate(48));
    Check(block != nullptr && Alloc::IsHeapAddress(block), "Allocate must use mimalloc");
    Check(Alloc::UsableSize(block) >= 48 && Alloc::GoodSize(48) >= 48, "Invalid capacity");
    std::fill_n(block, 48, 0x5a);
    block = static_cast<unsigned char*>(Alloc::Reallocate(block, 8192));
    Check(block != nullptr && block[0] == 0x5a && block[47] == 0x5a, "Reallocate lost data");

    // Failed array reallocation must leave the original pointer usable.
    const auto maxCount = std::numeric_limits<std::size_t>::max();
    Check(Alloc::ReallocateArray(block, maxCount, 2) == nullptr, "ReallocateArray overflow");
    Check(block[0] == 0x5a, "Failed reallocation changed the block");
    Alloc::Deallocate(block);
    Check(Alloc::AllocateZeroed(maxCount, 2) == nullptr, "Calloc overflow was accepted");
    Check(Alloc::AllocateArray(maxCount, 2) == nullptr, "Array overflow was accepted");

    // Use a size that is not a multiple of its requested alignment.
    block = static_cast<unsigned char*>(Alloc::AllocateZeroedAligned(3, 25, 256));
    Check(
        block != nullptr && reinterpret_cast<std::uintptr_t>(block) % 256 == 0,
        "Aligned calloc returned an invalid address");
    Check(std::count(block, block + 75, 0) == 75, "Aligned calloc did not clear the block");
    block[74] = 0x5a;
    Check(Alloc::ReallocateAligned(block, 76, 3) == nullptr, "Invalid alignment was accepted");
    Check(Alloc::AllocateAligned(1, 0) == nullptr, "Zero alignment was accepted");
    block = static_cast<unsigned char*>(Alloc::ReallocateAligned(block, 4097, 512));
    Check(
        block != nullptr && reinterpret_cast<std::uintptr_t>(block) % 512 == 0 && block[74] == 0x5a,
        "Aligned reallocation lost its alignment or contents");
    Alloc::Deallocate(block);

    // Test the explicitly documented behavior for a zero-size request.
    void* const empty = Alloc::Reallocate(nullptr, 0);
    Check(empty != nullptr, "A zero-size reallocation must be freeable");
    Alloc::Deallocate(empty);
    Alloc::Deallocate(nullptr);
}

/**
 * @brief Checks standard allocation and both explicit STL integrations when available.
 */
void CheckContainers() {
#if defined(COMMON_MIMALLOC_OVERRIDES_MALLOC)
    // Check real heap storage for each container in the allocation benchmark.
    const std::vector<int>           values(256, 7);
    const std::string                label(128, 'x');
    const std::map<int, std::string> nodes{
        {7, label}
    };
    Check(Alloc::IsHeapAddress(values.data()), "Default std::vector storage bypassed mimalloc");
    Check(Alloc::IsHeapAddress(label.data()), "Default std::string storage bypassed mimalloc");
    Check(Alloc::IsHeapAddress(&*nodes.begin()), "Default std::map node bypassed mimalloc");

    const std::deque<int>              queue(256, 7);
    const std::list<int>               items{7, 9};
    const std::unordered_map<int, int> index{
        {7, 9}
    };
    Check(Alloc::IsHeapAddress(&queue.front()), "Default std::deque storage bypassed mimalloc");
    Check(Alloc::IsHeapAddress(&items.front()), "Default std::list node bypassed mimalloc");
    Check(
        Alloc::IsHeapAddress(&*index.begin()), "Default std::unordered_map node bypassed mimalloc");
#endif

    // Exercise the STL adapter even when the target standard library has no PMR support.
    const std::vector<AlignedValue, Alloc::Allocator<AlignedValue>> alignedValues(8);
    const std::map<int, int, std::less<int>, Alloc::Allocator<std::pair<const int, int>>> entries{
        {7, 9}
    };
    Check(
        Alloc::IsHeapAddress(alignedValues.data()) &&
            reinterpret_cast<std::uintptr_t>(alignedValues.data()) % alignof(AlignedValue) == 0,
        "Explicit vector allocator returned invalid storage");
    Check(Alloc::IsHeapAddress(&*entries.begin()), "Explicit map allocator bypassed mimalloc");

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    // Overflow must be diagnosed before forwarding the element count to mimalloc.
    bool overflowRejected = false;
    try {
        static_cast<void>(
            Alloc::Allocator<AlignedValue>{}.allocate(std::numeric_limits<std::size_t>::max()));
    } catch (const std::bad_array_new_length&) {
        overflowRejected = true;
    }
    Check(overflowRejected, "Explicit STL allocator did not signal size overflow");
#endif

#if COMMON_MIMALLOC_HAS_PMR
    // PMR passes both size and alignment directly to the wrapper.
    auto* const resource = Alloc::MemoryResource();
    void* const aligned  = resource->allocate(67, 128);
    Check(
        Alloc::IsHeapAddress(aligned) && reinterpret_cast<std::uintptr_t>(aligned) % 128 == 0,
        "PMR returned invalid aligned storage");
    resource->deallocate(aligned, 67, 128);
    const std::pmr::vector<int> pmrValues(256, 7, resource);
    Check(Alloc::IsHeapAddress(pmrValues.data()), "PMR vector storage bypassed mimalloc");
#endif
}

/**
 * @brief Checks standard C allocation and aligned global C++ allocation against the upstream heap.
 */
void CheckStandardAllocations() {
#if defined(COMMON_MIMALLOC_OVERRIDES_MALLOC)
    Check(Alloc::UsesMimallocForMalloc(), "Standard malloc bypassed mimalloc");
    // The C runtime must use a compatible allocator for each step of the block's lifetime.
    void* block = std::calloc(8, 32);
    Check(block != nullptr && Alloc::IsHeapAddress(block), "Standard calloc bypassed mimalloc");
    block = std::realloc(block, 513);
    Check(block != nullptr && Alloc::IsHeapAddress(block), "Standard realloc bypassed mimalloc");
    std::free(block);

    // Over-aligned C++ allocation uses the platform's aligned allocation entry point.
    void* const aligned = ::operator new(256, std::align_val_t{128});
    Check(Alloc::IsHeapAddress(aligned), "Aligned operator new bypassed mimalloc");
    ::operator delete(aligned, std::align_val_t{128});
#else
    Check(!Alloc::UsesMimallocForMalloc(), "Mimalloc unexpectedly replaced standard malloc");
#endif
}

/**
 * @brief Tests allocation on another thread and survival of a block after heap destruction.
 */
void CheckHeap() {
    // The caller retains ownership of this allocation after the heap goes out of scope.
    unsigned char* block = nullptr;
    {
        Alloc::Heap heap;
        const auto  useHeap = [&] {
            block = static_cast<unsigned char*>(heap.AllocateZeroed(32, 4));
            Check(block != nullptr && heap.ContainsAddress(block), "Custom heap ownership failed");
            Check(block[127] == 0, "Custom heap did not clear the block");
            block[127] = 0x5a;
            heap.ReleaseCurrentThread();
        };
#if !defined(__wasi__) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
        std::thread worker(useHeap);
        worker.join();
#else
        useHeap();
#endif
    }
    Check(
        Alloc::IsHeapAddress(block) && block[127] == 0x5a,
        "Heap deletion invalidated a live block");
    Alloc::Deallocate(block);
}

/**
 * @brief Counts synchronous diagnostic output without allocating from the callback.
 * @param text The borrowed diagnostic fragment.
 * @param context Pointer to the fragment counter.
 */
void CountStatistics(const char* text, void* context) noexcept {
    if (*text != '\0') {
        ++*static_cast<int*>(context);
    }
}

}  // namespace

/**
 * @brief Runs the wrapper and default-container checks.
 * @return Zero if every check succeeds.
 */
int main() {
    CheckAllocation();
    CheckStandardAllocations();
    CheckContainers();
    CheckHeap();

    // The callback must run before PrintStatistics returns.
    int fragments = 0;
    Alloc::PrintStatistics(CountStatistics, &fragments);
    Check(Alloc::Version() >= 30702 && fragments > 0, "Mimalloc diagnostics are unavailable");
    Alloc::Collect();
    return 0;
}
