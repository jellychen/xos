/**
 * @file allocation-tests.cc
 * @brief Check ordinary C++ heap traffic in uncached XPU path tessellation.
 */

#include "triangle-fixture.h"
#include "../../../components/picasso/xpu/core/feather.h"

#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

/**
 * @brief Count allocations and requested bytes on the test thread only.
 */
thread_local std::size_t calls = 0, bytes = 0;

}

/**
 * @brief Count ordinary scalar allocations only in this standalone executable.
 * @param size Requested byte count before allocator rounding.
 * @return Owned storage released by the matching delete expression.
 * @throws std::bad_alloc If the process allocator fails.
 */
void* operator new(std::size_t size) {
    ++calls;
    bytes += size;
    if (auto* memory = std::malloc(size ? size : 1)) {
        return memory;
    }
    throw std::bad_alloc();
}

/**
 * @brief Include byte arrays used by the sweep pages in the same counters.
 * @param size Requested bytes including any array bookkeeping.
 * @return Owned storage for the array.
 * @throws std::bad_alloc If the process allocator fails.
 */
void* operator new[](std::size_t size) {
    return ::operator new(size);
}

/**
 * @brief Release ordinary scalar storage.
 * @param pointer Previously allocated storage or null.
 */
void operator delete(void* pointer) noexcept {
    std::free(pointer);
}

/**
 * @brief Release ordinary array storage.
 * @param pointer Previously allocated storage or null.
 */
void operator delete[](void* pointer) noexcept {
    std::free(pointer);
}

/**
 * @brief Release scalar storage when the compiler provides its size.
 * @param pointer Previously allocated storage or null.
 * @param size Allocation size supplied by the compiler.
 */
void operator delete(void* pointer, [[maybe_unused]] std::size_t size) noexcept {
    std::free(pointer);
}

/**
 * @brief Release array storage when the compiler provides its size.
 * @param pointer Previously allocated storage or null.
 * @param size Allocation size supplied by the compiler.
 */
void operator delete[](void* pointer, [[maybe_unused]] std::size_t size) noexcept {
    std::free(pointer);
}

namespace {

using namespace XOS::Picasso;

/**
 * @brief Rebuild every mesh, retaining only scratch capacity and the output buffer.
 * @param paths Prepared, immutable inputs for all passes.
 * @param smooth Whether to generate offset boundaries and collapse events.
 * @return True for nonempty, repeatable output with no ordinary heap requests after warmup.
 * @throws std::bad_alloc If input or output storage cannot grow.
 */
bool Measure(std::span<const Path> paths, bool smooth) {
    std::vector<Xpu::Detail::Instance> triangles;
    const Xpu::Detail::TriangleStream  stream{triangles, 1, 1, 0xffffffff, 0, 0, 0};
    std::size_t                        expected = 0;
    for (unsigned pass = 0; pass < 3; ++pass) {
        /*
         * Count allocations only while producing triangles. Reporting and fixture
         * generation must not be charged to the sweep.
         */
        calls = bytes        = 0;
        std::size_t vertices = 0;
        for (const auto& path : paths) {
            triangles.clear();
            vertices += Xpu::Detail::AppendTriangles(stream, path, FillRule::WINDING, 0.1, smooth);
        }
        const auto requests = calls;
        std::printf(
            "aa=%d pass=%u paths=%zu allocations=%zu bytes=%zu vertices=%zu\n",
            smooth,
            pass,
            paths.size(),
            requests,
            bytes,
            vertices);
        if (!vertices || (pass && (vertices != expected || requests))) {
            return false;
        }
        expected = vertices;
    }
    return true;
}

}

/**
 * @brief Exercise both sweep modes without linking a reference renderer.
 * @return Nonzero on allocation or vertex count regression.
 */
int main() {
    std::vector<Path> paths;
    for (unsigned seed = 0; seed < 256; ++seed) {
        paths.push_back(Benchmark::TriangleFixture(seed));
    }
    const bool solid  = Measure(paths, false);
    const bool smooth = Measure(paths, true);
    return !(solid && smooth);
}
