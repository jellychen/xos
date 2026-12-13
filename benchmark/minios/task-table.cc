/**
 * @file task-table.cc
 * @brief Injects failures at both allocation steps of scheduler table growth.
 */

#include "process/task-table.h"

#include <array>
#include <cassert>
#include <cstdio>

namespace XOS::MiniOS::Detail {

namespace {

struct Slot {
    /**
     * @brief Sentinel used to verify slot stability during growth.
     */
    unsigned value_;
};

constexpr unsigned kInline = 2;
constexpr unsigned kLimit  = 600;
alignas(kUserPage) unsigned char frames[kLimit + 4][kUserPage];
bool     live[kLimit + 4];
unsigned available;
unsigned used;

}  // namespace

uintptr_t ClaimPhysicalPage() noexcept {
    if (!available) {
        return 0;
    }
    for (unsigned i = 0; i < kLimit + 4; ++i) {
        if (!live[i]) {
            live[i] = true;
            --available;
            ++used;
            return reinterpret_cast<uintptr_t>(frames[i]);
        }
    }
    return 0;
}

uintptr_t ClaimPhysicalRun(size_t count) noexcept {
    if (!count || count > available) {
        return 0;
    }
    size_t span = 0;
    for (size_t i = 0; i < kLimit + 4; ++i) {
        span = live[i] ? 0 : span + 1;
        if (span == count) {
            for (size_t j = 0; j < count; ++j) {
                live[i - j] = true;
            }
            available -= count;
            used += count;
            return reinterpret_cast<uintptr_t>(frames[i + 1 - count]);
        }
    }
    return 0;
}

void ReleasePhysicalPage(uintptr_t page) noexcept {
    const size_t index = (page - reinterpret_cast<uintptr_t>(frames)) / kUserPage;
    assert(index < kLimit + 4 && live[index] && page % kUserPage == 0);
    live[index] = false;
    ++available;
    --used;
}

void ReleasePhysicalRun(uintptr_t base, size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        ReleasePhysicalPage(base + i * kUserPage);
    }
}

}  // namespace XOS::MiniOS::Detail

int main() {
    using namespace XOS::MiniOS::Detail;
    TaskTable<Slot, kInline, kLimit> table{};
    Slot*                            addresses[kLimit];
    for (unsigned round = 0; round < 3; ++round) {
        for (unsigned i = table.Size(); i < kLimit; ++i) {
            if (i >= kInline) {
                /*
                 * Retry each expansion with no memory, then with only an index page.
                 */
                const unsigned before = used;
                available             = 0;
                assert(!table.Grow() && table.Size() == i && used == before);
                if ((i - kInline) % (kUserPage / (2 * sizeof(Slot*))) == 0) {
                    available = 1;
                    assert(!table.Grow() && table.Size() == i && used == before);
                }
                available = 2;
            }
            addresses[i] = table.Grow();
            assert(addresses[i] && !addresses[i]->value_ && !table.Timer(i));
            addresses[i]->value_ = i + 1;
            table.Timer(i)       = addresses[i];
        }
        assert(!table.Grow() && table.Size() == kLimit);
        unsigned index = 0;
        for (auto& slot : table) {
            assert(&slot == addresses[index] && table.Timer(index) == &slot);
            assert(slot.value_ == index + 1);
            ++index;
        }
        assert(index == kLimit);
        table.Trim([](const Slot& slot) { return slot.value_ > 17; });
        assert(table.Size() == 17 && table.Timer(16) == addresses[16]);
        table.Trim([](const Slot&) { return true; });
        assert(table.Size() == kInline && !used);
    }
    using LargeSlot = std::array<unsigned char, 6 * kUserPage>;
    TaskTable<LargeSlot, 1, 3> large{};
    assert(large.Grow());
    for (unsigned round = 0; round < 3; ++round) {
        available = 6;
        assert(!large.Grow() && !used && available == 6);
        available   = 13;
        auto* first = large.Grow();
        assert(first && used == 7);
        (*first)[0] = 1;
        assert(large.Grow() && used == 13 && !available);
        large.Trim([](const LargeSlot& slot) { return !slot[0]; });
        assert(used == 7 && available == 6 && &large[1] == first);
        large.Trim([](const LargeSlot&) { return true; });
        assert(!used && available == 13);
    }
    std::puts("Task table: stable slots, rollback, one- and six-page recovery: PASS");
}
