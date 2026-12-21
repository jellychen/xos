/**
 * @file allocations.cc
 * @brief Counts C++ heap requests across all worker threads in an isolated occlusion process.
 */

#include "terrain.h"
#include "../../../components/turbo-shape/occlusion/occlusion.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace {

/**
 * @brief Process-wide new and new[] calls, including over-aligned hierarchy storage.
 */
std::atomic<std::size_t> requests{0};

/**
 * @brief Injects a single failed arena growth on the calling thread.
 */
thread_local bool failGrowth = false;

/**
 * @brief Samples the counter after a synchronous call has joined its workers.
 * @return Total allocation count since process start.
 */
[[nodiscard]] std::size_t Requests() noexcept {
    return requests.load(std::memory_order_relaxed);
}

}

/**
 * @brief Records an ordinary allocation, including zero-size requests.
 * @param size Requested bytes.
 * @return Independently releasable storage.
 * @throws std::bad_alloc If the allocator fails.
 */
void* operator new(std::size_t size) {
    requests.fetch_add(1, std::memory_order_relaxed);
    if (auto* data = std::malloc(size ? size : 1)) {
        return data;
    }
    throw std::bad_alloc();
}

/**
 * @brief Records an array through the ordinary allocation counter.
 * @param size Requested bytes.
 * @return Array storage.
 * @throws std::bad_alloc If the allocator fails.
 */
void* operator new[](std::size_t size) {
    return ::operator new(size);
}

/**
 * @brief Records an over-aligned object allocation.
 * @param size Requested bytes.
 * @param alignment Required alignment in bytes.
 * @return Aligned storage compatible with the platform release operation.
 * @throws std::bad_alloc If allocation or size rounding fails.
 */
void* operator new(std::size_t size, std::align_val_t alignment) {
    /*
     * Standard aligned allocation requires an integral multiple of the alignment.
     */
    requests.fetch_add(1, std::memory_order_relaxed);
    if (failGrowth) {
        failGrowth = false;
        throw std::bad_alloc();
    }
    const auto boundary = static_cast<std::size_t>(alignment);
    const auto rounded  = size ? (size + boundary - 1) & ~(boundary - 1) : boundary;
    if (rounded < size) {
        throw std::bad_alloc();
    }
#ifdef _WIN32
    auto* data = _aligned_malloc(rounded, boundary);
#else
    auto* data = std::aligned_alloc(boundary, rounded);
#endif
    if (!data) {
        throw std::bad_alloc();
    }
    return data;
}

/**
 * @brief Records a cache-aligned array through the same counter.
 * @param size Requested bytes.
 * @param alignment Required element alignment.
 * @return Aligned array storage.
 * @throws std::bad_alloc If the allocator fails.
 */
void* operator new[](std::size_t size, std::align_val_t alignment) {
    return ::operator new(size, alignment);
}

/**
 * @brief Returns ordinary storage to the C allocator.
 * @param data Allocation address or null.
 */
void operator delete(void* data) noexcept {
    std::free(data);
}

/**
 * @brief Releases ordinary array storage.
 * @param data Allocation address or null.
 */
void operator delete[](void* data) noexcept {
    ::operator delete(data);
}

/**
 * @brief Releases an ordinary object whose size is known to the compiler.
 * @param data Allocation address or null.
 * @param size Original allocation size.
 */
void operator delete(void* data, std::size_t size) noexcept {
    static_cast<void>(size);
    ::operator delete(data);
}

/**
 * @brief Releases a sized ordinary array.
 * @param data Allocation address or null.
 * @param size Original allocation size.
 */
void operator delete[](void* data, std::size_t size) noexcept {
    ::operator delete(data, size);
}

/**
 * @brief Returns an aligned object to the matching platform allocator.
 * @param data Aligned allocation address or null.
 * @param alignment Original alignment.
 */
void operator delete(void* data, std::align_val_t alignment) noexcept {
    static_cast<void>(alignment);
#ifdef _WIN32
    _aligned_free(data);
#else
    std::free(data);
#endif
}

/**
 * @brief Releases an aligned array.
 * @param data Aligned allocation address or null.
 * @param alignment Original alignment.
 */
void operator delete[](void* data, std::align_val_t alignment) noexcept {
    ::operator delete(data, alignment);
}

/**
 * @brief Releases an aligned object with known size.
 * @param data Aligned allocation address or null.
 * @param size Original allocation size.
 * @param alignment Original alignment.
 */
void operator delete(void* data, std::size_t size, std::align_val_t alignment) noexcept {
    static_cast<void>(size);
    ::operator delete(data, alignment);
}

/**
 * @brief Releases an aligned array with known size.
 * @param data Aligned allocation address or null.
 * @param size Original allocation size.
 * @param alignment Original alignment.
 */
void operator delete[](void* data, std::size_t size, std::align_val_t alignment) noexcept {
    ::operator delete(data, size, alignment);
}

/**
 * @brief Separates first-time storage and pool startup from steady-state workloads.
 * @return Nonzero on an unexpected serial allocation, incorrect hit or storage growth.
 * @throws std::bad_alloc When a fixture or hierarchy cannot be allocated.
 */
int main() {
    using namespace XOS::TS;
    using namespace XOS::TS::Test;

    /*
     * Prepare every caller-owned buffer before counting model storage.
     */
    Terrain                   terrain(500, 200);
    const auto                points = Targets(4096);
    std::vector<std::uint8_t> flags(4096);
    const OcclusionView       view(glm::mat4(1), kEye);
    Occlusion                 tree;
    const auto                build = [&](bool parallel) {
        tree.Build(
            terrain.vertices_.data(),
            terrain.vertices_.size() / 3,
            terrain.indices_.data(),
            terrain.indices_.size() / 3,
            parallel);
    };
    const auto start = Requests();
    build(false);
    const auto first = Requests();
    const auto bytes = tree.StorageBytes();
    terrain.Shuffle();

    /*
     * Switch from input order to Morton without growing the object. The permutation
     * must fit entirely inside storage originally acquired for the ordered hierarchy.
     */
    const auto before = Requests();
    for (int i = 0; i < 8; ++i) {
        build(false);
    }
    const auto rebuilt = Requests();
    for (int i = 0; i < 16; ++i) {
        OcclusionHit hit;
        tree.Visibility(view, points, flags, false);
        if (!tree.IsVisible(view, {0, 0, 1}) || !tree.Intersect(view, kEye, {0, 0, -1}, hit)) {
            return 1;
        }
    }
    const auto queried = Requests();

    /*
     * Warm the shared queue first. Pool implementation details can vary by C++ runtime.
     */
    build(true);
    tree.Visibility(view, points, flags);
    const auto warm = Requests();
    for (int i = 0; i < 8; ++i) {
        build(true);
    }
    const auto workers = Requests();
    for (int i = 0; i < 8; ++i) {
        build(true);
    }
    const auto steady = Requests();
    for (int i = 0; i < 16; ++i) {
        tree.Visibility(view, points, flags);
    }
    const auto batches = Requests();

    /*
     * Fixed-topology deformations must not grow either retained array.
     */
    for (int i = 0; i < 16; ++i) {
        if (!tree.RefitVertices(terrain.vertices_.data(), terrain.vertices_.size() / 3)) {
            return 3;
        }
    }
    const auto updated = Requests();
    /*
     * The deferred permutation, range summaries and individual node expansions
     * must fit inside the same two buffers, including repeated resubmission.
     */
    for (int i = 0; i < 8; ++i) {
        tree.Build(
            terrain.vertices_.data(),
            terrain.vertices_.size() / 3,
            terrain.indices_.data(),
            terrain.indices_.size() / 3,
            false,
            OcclusionOrder::AUTO,
            OcclusionBuildMode::LAZY);
        tree.Visibility(view, points, flags, false);
        if (!tree.BuiltNodeCount() || tree.BuiltNodeCount() >= tree.TotalNodeCount()) {
            return 4;
        }
    }
    const auto deferred = Requests();
    /*
     * Repartition one large block for a smaller mesh and restore it. The next
     * failed growth must leave a fully queryable tree and the same retained bytes.
     */
    const float         triangle[] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const std::uint32_t indices[]  = {0, 1, 2};
    tree.Build(triangle, 3, indices, 1, false);
    build(false);
    const auto repartitioned = Requests();
    Occlusion  small;
    small.Build(triangle, 3, indices, 1, false);
    const auto oldCapacity = small.StorageBytes();
    failGrowth             = true;
    try {
        small.Build(
            terrain.vertices_.data(),
            terrain.vertices_.size() / 3,
            terrain.indices_.data(),
            terrain.indices_.size() / 3,
            false);
        return 5;
    } catch (const std::bad_alloc&) {
        OcclusionHit hit;
        if (failGrowth || small.StorageBytes() != oldCapacity || small.TriangleCount() != 1 ||
            !small.Intersect(view, {0.25f, 0.25f, 1}, {0, 0, -1}, hit) || hit.distance_ != 1) {
            return 6;
        }
    }
    const auto beforeGrowth = Requests();
    small.Build(
        terrain.vertices_.data(),
        terrain.vertices_.size() / 3,
        terrain.indices_.data(),
        terrain.indices_.size() / 3,
        false);
    const auto growth = Requests() - beforeGrowth;
    std::printf(
        "fresh=%zu serial_rebuild_8=%zu serial_queries_16=%zu warmup=%zu "
        "parallel_rebuild_first_8=%zu parallel_rebuild_next_8=%zu parallel_batches_16=%zu "
        "vertex_refits_16=%zu lazy_serial_batches_8=%zu repartition=%zu growth=%zu\n",
        first - start,
        rebuilt - before,
        queried - rebuilt,
        warm - queried,
        workers - warm,
        steady - workers,
        batches - steady,
        updated - batches,
        deferred - updated,
        repartitioned - deferred,
        growth);
    return first - start == 1 && growth == 1 && repartitioned == deferred && queried == before &&
                   deferred == updated && tree.StorageBytes() == bytes
               ? 0
               : 2;
}
