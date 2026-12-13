/**
 * @file net-queues.cc
 * @brief Drive two independent production RX/TX ring pairs from simulated DMA endpoints.
 */

#include "drivers/packet-queue.h"
#include "drivers/driver-bus.h"
#include "drivers/virtio-mmio.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace XOS::MiniOS::Detail {

std::atomic<int> frames;
thread_local int budget;

uintptr_t ClaimDmaFrame(uint64_t) noexcept {
    if (!budget) {
        return 0;
    }
    --budget;
    auto* page = std::aligned_alloc(kUserPage, kUserPage);
    assert(page);
    ++frames;
    return reinterpret_cast<uintptr_t>(page);
}

void ReleaseDmaFrame(uintptr_t address) noexcept {
    --frames;
    std::free(reinterpret_cast<void*>(address));
}

/*
 * Emulate transport feature negotiation and the control descriptor completion.
 * The production probe still programs all ring addresses through the MMIO window.
 */
bool reject;

bool BeginVirtio(
    Device&   device,
    uint32_t  required,
    uint32_t  forbidden,
    uint32_t* optional) noexcept {
    auto features = Mmio32(device.Resource().base_ + 0x10);
    *optional &= features;
    return (required & features) == required && !(forbidden & features);
}

void AcknowledgeVirtio(Device&) noexcept {
}

void StartVirtio(Device& device) noexcept {
    auto base = device.Resource().base_;
    if (Mmio32(base + 0x30) == 1) {
        return;
    }
    assert(Mmio32(base + 0x30) == 8 && Mmio32(base + 0x38) == 2);
    auto address = [base](unsigned offset) {
        return Mmio32(base + offset) | (uint64_t{Mmio32(base + offset + 4)} << 32);
    };
    auto* descriptor = reinterpret_cast<Ethernet::Descriptor*>(address(0x80));
    auto* available  = reinterpret_cast<uint16_t*>(address(0x90));
    auto* used       = reinterpret_cast<uint32_t*>(address(0xa0));
    assert(available[1] == 1 && !available[2]);
    assert(descriptor[0].flags_ == 1 && descriptor[0].next_ == 1 && descriptor[0].count_ == 4);
    const uint8_t expected[] = {4, 0, 2, 0};
    assert(!std::memcmp(reinterpret_cast<void*>(descriptor[0].address_), expected, 4));
    assert(descriptor[1].flags_ == 2 && descriptor[1].count_ == 1);
    *reinterpret_cast<uint8_t*>(descriptor[1].address_) = reject;
    used[2]                                             = 1;
    used[0]                                             = 1u << 16;
}

namespace {

using namespace Ethernet;

void CheckProbe() {
    DriverBus bus;
    Device    device;
    uint32_t  registers[128]{};
    registers[0x34 / 4]  = kSlots;
    registers[0x108 / 4] = 4;
    assert(bus.Add(device, {1, 9, reinterpret_cast<uintptr_t>(registers), sizeof(registers)}));
    for (int trial = 0; trial < 5; ++trial) {
        registers[0x10 / 4] = (1u << 5) | (1u << 22) | (trial ? (1u << 17) : 0);
        reject              = trial == 1;
        budget              = trial == 2 ? 15 : 16;
        assert(bus.Register(kVirtioNet));
        if (reject || trial == 2) {
            assert(!device.Owner() && !frames && !GetEthernetAddress());
        } else {
            unsigned pairs = trial ? 2 : 1;
            assert(device.Owner() == &kVirtioNet && frames == int(pairs * 8));
            unsigned ticket;
            for (unsigned i = 0; i < pairs * kSlots; ++i) {
                auto* buffer = ReserveEthernet(ticket);
                assert(buffer && ticket / kSlots == i % pairs);
                std::memset(buffer + 16, i, 64);
                assert(CommitEthernet(ticket, 16, 64));
                assert(registers[0x50 / 4] == (i % pairs) * 2 + 1);
            }
            assert(!ReserveEthernet(ticket));
        }
        assert(bus.Unregister(kVirtioNet) && !frames && !GetEthernetAddress());
    }
    assert(bus.Remove(device));
}

struct Endpoint {
    /**
     * @brief Simulated device register bank indexed by word.
     */
    uint32_t registers[128]{};

    /**
     * @brief Packet queue under test.
     */
    PacketQueue queue{};

    /**
     * @brief Device-visible descriptor storage.
     */
    Descriptor* descriptors;

    /**
     * @brief Producer ring for posted buffers.
     */
    uint16_t* available;

    /**
     * @brief Completion ring written by the simulated device.
     */
    uint32_t* used;

    /**
     * @brief Next posted entry to consume.
     */
    uint16_t cursor = 0;

    template <class T>
    T* Address(unsigned offset) {
        return reinterpret_cast<T*>(
            registers[offset / 4] | (uint64_t{registers[offset / 4 + 1]} << 32));
    }

    bool Init(unsigned number) {
        registers[0x34 / 4] = kSlots;
        if (!queue.Initialize(reinterpret_cast<uintptr_t>(registers), number)) {
            return false;
        }
        descriptors = Address<Descriptor>(0x80);
        available   = Address<uint16_t>(0x90);
        used        = Address<uint32_t>(0xa0);
        return true;
    }

    uint8_t* Complete(bool input) {
        assert(available[1] != cursor);
        unsigned slot = cursor % kSlots;
        unsigned id   = available[2 + slot];
        assert(id < kSlots && descriptors[id].flags_ == (input ? 2 : 0));
        assert(descriptors[id].count_ == (input ? kBufferSize : kHeader + 64));
        used[1 + 2 * slot] = id;
        used[2 + 2 * slot] = input ? kHeader + 64 : 0;
        ++cursor;
        used[0] = static_cast<uint32_t>(cursor) << 16;
        return reinterpret_cast<uint8_t*>(descriptors[id].address_);
    }
};

thread_local unsigned expected;
thread_local unsigned tag;
std::atomic<unsigned> ready;

void Verify(const uint8_t* data, size_t size) noexcept {
    assert(size == 64);
    for (unsigned i = 0; i < size; ++i) {
        assert(data[i] == uint8_t(expected + i + tag));
    }
    ++expected;
}

constexpr unsigned kPackets = 131072;

void Run(unsigned pair) {
    Endpoint rx{}, tx{};
    budget = 8;
    assert(rx.Init(2 * pair) && tx.Init(2 * pair + 1));
    tag = 97 * pair;
    ++ready;
    while (ready.load() < 2) {
        std::this_thread::yield();
    }
    for (unsigned base = 0; base < kPackets; base += kSlots) {
        for (unsigned j = 0; j < kSlots; ++j) {
            unsigned id = tx.queue.Reserve();
            assert(id < kSlots);
            auto* storage = tx.queue.Storage(id);
            for (unsigned i = 0; i < 64; ++i) {
                storage[kHeader + i] = base + j + i + tag;
            }
            assert(tx.queue.Commit(id, kHeader, 64));
        }
        assert(tx.queue.Reserve() == kSlots);
        for (unsigned j = 0; j < kSlots; ++j) {
            auto* out = tx.Complete(false);
            auto* in  = rx.Complete(true);
            std::memcpy(in, out, kHeader + 64);
        }
        assert(rx.queue.Receive(Verify, 3) == 3);
        assert(rx.queue.Receive(Verify, 0) == kSlots - 3);
    }
    assert(expected == kPackets);
    assert(rx.registers[0x50 / 4] == 2 * pair && tx.registers[0x50 / 4] == 2 * pair + 1);
    unsigned id = tx.queue.Reserve();
    assert(id < kSlots && !tx.queue.Commit(id, 0, 0) && tx.queue.Reserve() == id);
    rx.queue.Release();
    tx.queue.Release();
}
}  // namespace

}  // namespace XOS::MiniOS::Detail

int main() {
    using namespace XOS::MiniOS::Detail;
    CheckProbe();
    for (int pages = 0; pages < 4; ++pages) {
        Endpoint endpoint{};
        budget = pages;
        assert(!endpoint.Init(2));
        endpoint.queue.Release();
        assert(!frames);
    }
    for (int i = 0; i < 5; ++i) {
        ready             = 0;
        auto        start = std::chrono::steady_clock::now();
        std::thread a(Run, 0), b(Run, 1);
        a.join();
        b.join();
        assert(!frames);
        auto elapsed = std::chrono::steady_clock::now() - start;
        std::printf(
            "Dual queue ns/batch %lld\n",
            static_cast<long long>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()));
    }
}
