/**
 * @file object-pool.cc
 * @brief Exercises freestanding object storage against a deliberately tiny frame provider.
 */

#include "kernel/object-pool.h"

#include <array>
#include <cassert>
#include <cstring>

namespace {

using namespace XOS::MiniOS::Detail;

constexpr size_t kPage   = 4096;
constexpr size_t kFrames = 4;
alignas(kPage) unsigned char g_storage[kFrames][kPage];
bool     g_active[kFrames]{};
unsigned g_destroyed = 0;

/**
 * @brief Supplies dirty frames so recycled slots cannot rely on fresh zeroed memory.
 */
uintptr_t Claim() noexcept {
    for (size_t i = 0; i < kFrames; ++i) {
        if (!g_active[i]) {
            g_active[i] = true;
            std::memset(g_storage[i], 0xa5, kPage);
            return reinterpret_cast<uintptr_t>(g_storage[i]);
        }
    }
    return 0;
}

/**
 * @brief Validates frame ownership and poisons all former objects and list links.
 */
void Release(uintptr_t address) noexcept {
    const size_t index = (address - reinterpret_cast<uintptr_t>(g_storage)) / kPage;
    assert(index < kFrames && g_active[index]);
    assert(reinterpret_cast<uintptr_t>(g_storage[index]) == address);
    g_active[index] = false;
    std::memset(g_storage[index], 0xcc, kPage);
}

/**
 * @brief Over-aligned payload with observable destruction.
 */
struct alignas(128) Item {
    /**
     * @brief Marker used to detect unintended writes across pool slots.
     */
    unsigned value_;

    ~Item() noexcept {
        ++g_destroyed;
    }
};

/**
 * @brief Check empty, full, recycled and interleaved partial frames.
 */
void CheckObjects() {
    ObjectPool<Item, kPage, Claim, Release> pool;
    constexpr unsigned                      kCount = kFrames * (kPage / sizeof(Item) - 1);
    Item*                                   entries[kCount];
    for (unsigned round = 0; round < 5; ++round) {
        for (unsigned i = 0; i < kCount; ++i) {
            auto* item = pool.Create();
            assert(item && !(reinterpret_cast<uintptr_t>(item) % alignof(Item)));
            assert(!item->value_);
            item->value_ = i + 1;
            entries[i]   = item;
        }
        assert(!pool.Create());
        for (unsigned i = 0; i < kCount; i += 2) {
            pool.Destroy(*entries[i]);
        }
        for (unsigned i = 0; i < kCount; i += 2) {
            auto* next = pool.Create();
            assert(next && !next->value_);
            next->value_ = i + 1;
            entries[i]   = next;
        }
        assert(!pool.Create());
        for (unsigned j = 0; j < kCount; ++j) {
            const unsigned i = j * 47 % kCount;
            assert(entries[i]->value_ == i + 1);
            pool.Destroy(*entries[i]);
        }
        assert(g_destroyed == (round + 1) * (kCount + kCount / 2));
        for (bool used : g_active) {
            assert(!used);
        }
    }
}

/**
 * @brief A single-object slab returns directly from full to empty.
 */
void CheckWholeFrames() {
    using Large = std::array<unsigned char, kPage - 64>;

    ObjectPool<Large, kPage, Claim, Release> pool;
    Large*                                   entries[kFrames];
    for (auto& entry : entries) {
        entry = pool.Create();
        assert(entry && !(*entry)[0]);
    }
    assert(!pool.Create());
    pool.Destroy(*entries[1]);
    entries[1] = pool.Create();
    assert(entries[1] && !pool.Create());
    for (auto* entry : entries) {
        pool.Destroy(*entry);
    }
    for (bool used : g_active) {
        assert(!used);
    }
}

}  // namespace

int main() {
    CheckObjects();
    CheckWholeFrames();
}
