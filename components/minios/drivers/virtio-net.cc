/**
 * @file virtio-net.cc
 * @brief Bounded modern VirtIO-MMIO Ethernet TX and RX split queues.
 */

#include "drivers/packet-queue.h"
#include "drivers/virtio-mmio.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Ethernet;

/*
 * Only allocate the second pair's eight DMA pages on devices advertising multiple pairs.
 */
constexpr unsigned    kPairs = 2;
constinit uintptr_t   g_nic  = 0;
constinit uint8_t     g_address[6]{};
constinit PacketQueue g_rx[kPairs]{};
constinit PacketQueue g_tx[kPairs]{};
constinit unsigned    g_pairs  = 0;
constinit unsigned    g_reader = 0;
constinit unsigned    g_writer = 0;

/**
 * @brief Two chained descriptors issue VIRTIO_NET_CTRL_MQ_VQ_PAIRS_SET at probe.
 */
struct Control {
    /**
     * @brief Control queue descriptors for command and reply buffers.
     */
    alignas(16) Descriptor descriptors[2];

    /**
     * @brief Available ring announcing control requests.
     */
    alignas(2) uint16_t available[4];

    /**
     * @brief Used ring updated on command completion.
     */
    alignas(4) volatile uint32_t used[5];

    /**
     * @brief Control class, operation and queue configuration bytes.
     */
    uint8_t command[4];

    /**
     * @brief Device acknowledgement of the control command.
     */
    volatile uint8_t status;
};

constinit Control g_control{};

/**
 * @brief Publish control queue memory before handing ownership to the transport.
 */
void ControlBarrier() noexcept {
#if defined(__aarch64__)
    asm volatile("dmb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

bool ConfigurePairs(uintptr_t base, unsigned maximum) noexcept {
    auto&          control = g_control;
    const unsigned index   = 2 * maximum;
    Mmio32(base + 0x30)    = index;
    if (Mmio32(base + 0x34) < 2) {
        return false;
    }
    __builtin_memset(&control, 0, sizeof(control));
    control.command[0]     = 4;
    control.command[2]     = kPairs;
    control.status         = 0xff;
    control.descriptors[0] = {reinterpret_cast<uintptr_t>(control.command), 4, 1, 1};
    control.descriptors[1] = {reinterpret_cast<uintptr_t>(&control.status), 1, 2, 0};
    control.available[1]   = 1;
    Mmio32(base + 0x38)    = 2;
    auto set               = [base](unsigned offset, const volatile void* data) {
        const auto address        = reinterpret_cast<uintptr_t>(data);
        Mmio32(base + offset)     = static_cast<uint32_t>(address);
        Mmio32(base + offset + 4) = address >> 32;
    };
    set(0x80, control.descriptors);
    set(0x90, control.available);
    set(0xa0, control.used);
    ControlBarrier();
    Mmio32(base + 0x44) = 1;
    return true;
}

void ReleaseNetwork(Device&) noexcept {
    g_nic = g_pairs = g_reader = g_writer = 0;
    for (unsigned pair = 0; pair < kPairs; ++pair) {
        g_tx[pair].Release();
        g_rx[pair].Release();
    }
}

ProbeResult ProbeNetwork(Device& device) noexcept {
    const uintptr_t    base  = device.Resource().base_;
    constexpr uint32_t mac   = 1u << 5;
    constexpr uint32_t multi = (1u << 17) | (1u << 22);

    /*
     * Never accept MQ unless the control queue feature is also available.
     */
    if (g_nic || !device.Manage(ReleaseNetwork)) {
        return ProbeResult::REJECT;
    }
    Mmio32(base + 0x14) = 0;
    uint32_t optional   = (Mmio32(base + 0x10) & multi) == multi ? multi : 0;
    if (!BeginVirtio(device, mac, 0, &optional)) {
        return ProbeResult::REJECT;
    }

    const unsigned maximum =
        optional == multi ? *reinterpret_cast<volatile uint16_t*>(base + 0x108) : 1;
    if (!maximum || maximum > 0x8000) {
        return ProbeResult::REJECT;
    }
    g_pairs = maximum >= kPairs ? kPairs : 1;
    for (unsigned pair = 0; pair < g_pairs; ++pair) {
        if (!g_rx[pair].Initialize(base, 2 * pair) || !g_tx[pair].Initialize(base, 2 * pair + 1)) {
            return ProbeResult::REJECT;
        }
    }
    if (g_pairs > 1 && !ConfigurePairs(base, maximum)) {
        return ProbeResult::REJECT;
    }
    for (unsigned index = 0; index < sizeof(g_address); ++index) {
        g_address[index] = *reinterpret_cast<volatile uint8_t*>(base + 0x100 + index);
    }
    StartVirtio(device);
    if (g_pairs > 1) {
        Mmio32(base + 0x50) = 2 * maximum;
        unsigned attempts   = 1000000;
        while (!(g_control.used[0] >> 16) && --attempts) {
#if defined(__aarch64__)
            asm volatile("yield");
#endif
        }
        ControlBarrier();
        if (!attempts || g_control.status || g_control.used[1] || g_control.used[2] != 1) {
            return ProbeResult::REJECT;
        }
    }
    g_nic = base;
    for (unsigned pair = 0; pair < g_pairs; ++pair) {
        g_rx[pair].Notify();
    }
    return ProbeResult::BOUND;
}

}  // namespace

/**
 * @brief Device ID 1 identifies an Ethernet adapter.
 */
constinit const Driver kVirtioNet{"virtio-net", 1, ProbeNetwork, nullptr, AcknowledgeVirtio};

/**
 * @brief Returns the ready network interface address, or null.
 */
const uint8_t* GetEthernetAddress() noexcept {
    return g_nic != 0 ? g_address : nullptr;
}

/**
 * @brief Receives completed frames in the current foreground context.
 * @param receive Consumer invoked for each complete Ethernet frame.
 */
void ReceiveEthernet(void (*receive)(const uint8_t*, size_t) noexcept, unsigned budget) noexcept {
    /*
     * Polling and packet submission are serialized by the network service.
     */
    for (unsigned i = 0; i < g_pairs; ++i) {
        const unsigned pair = g_reader;
        g_reader            = (pair + 1) % g_pairs;
        const auto done     = g_rx[pair].Receive(receive, budget);
        if (budget && !(budget -= done)) {
            break;
        }
    }
}

bool TransmitEthernet(const uint8_t* bytes, size_t length) noexcept {
    if (!length || length > kFrameLimit) {
        return false;
    }
    unsigned index;
    auto*    storage = ReserveEthernet(index);
    if (!storage) {
        return false;
    }
    __builtin_memcpy(storage + kHeader, bytes, length);
    return CommitEthernet(index, kHeader, length);
}

uint8_t* ReserveEthernet(unsigned& index) noexcept {
    for (unsigned i = 0; i < g_pairs; ++i) {
        const auto pair = g_writer;
        g_writer        = (pair + 1) % g_pairs;
        const auto slot = g_tx[pair].Reserve();
        if (slot < kSlots) {
            index = pair * kSlots + slot;
            return g_tx[pair].Storage(slot);
        }
    }
    return nullptr;
}

bool CommitEthernet(unsigned index, size_t start, size_t length) noexcept {
    const unsigned pair = index / kSlots;
    return pair < g_pairs && g_tx[pair].Commit(index % kSlots, start, length);
}

}  // namespace XOS::MiniOS::Detail
