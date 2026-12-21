/**
 * @file topology.cc
 * @brief Discovers the virt board's hart IDs and CLINT timebase before user dispatch.
 */

#include "arch/riscv64/virt.h"

#include "arch/device-tree.h"
#include "arch/foreground-smp.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The boot ROM passes the FDT in RAM. Keep only the decoded values after startup.
 */
constexpr size_t   kTreeLimit  = 2 * 1024 * 1024;
constinit uint32_t g_frequency = 10000000;
constinit unsigned g_harts     = kForegroundCpus;

/**
 * @brief Accumulates enabled direct children of /cpus in any firmware order.
 */
struct Topology {
    /**
     * @brief Borrowed reader valid only during the boot hart's tree walk.
     */
    const DeviceTree& tree_;

    /**
     * @brief Bit n marks an enabled hart with physical identifier n.
     */
    unsigned enabled_;
};

/**
 * @brief Records one enabled CPU described by a one- or two-cell hart identifier.
 * @param node Direct child of /cpus.
 * @param context Boot hart's temporary topology.
 */
void ReadHart(const char*, DeviceTree::Node node, void* context) noexcept {
    auto&       data = *static_cast<Topology*>(context);
    const auto& tree = data.tree_;
    size_t      size;
    if (!tree.HasString(node, "device_type", "cpu") ||
        (tree.Property(node, "status", size) && !tree.HasString(node, "status", "okay") &&
         !tree.HasString(node, "status", "ok"))) {
        return;
    }

    const auto* reg = tree.Property(node, "reg", size);
    if (reg && (size == 4 || size == 8)) {
        const auto hart = DeviceTree::ReadCells(reg, size / 4);
        if (hart < kForegroundCpus) {
            data.enabled_ |= 1u << hart;
        }
    }
}

/**
 * @brief Reads the shared timer frequency and enumerates the CPU container.
 * @param name Root child name.
 * @param node First property of the root child.
 * @param context Temporary topology, borrowed for the traversal.
 */
void ReadCpus(const char* name, DeviceTree::Node node, void* context) noexcept {
    if (!MatchesText(name, "cpus")) {
        return;
    }
    const auto& tree = static_cast<Topology*>(context)->tree_;
    size_t      size;
    const auto* rate = tree.Property(node, "timebase-frequency", size);
    if (rate && size == 4) {
        const auto frequency = DeviceTree::ReadCells(rate, 1);
        if (frequency >= 1000) {
            g_frequency = static_cast<uint32_t>(frequency);
        }
    }
    tree.VisitChildren(node, ReadHart, context);
}

}  // namespace

/**
 * @brief Bounds the startup wait to the contiguous physical harts supported by virt.
 * @param address Firmware tree in RAM, or zero to fall back to the bounded online scan.
 */
extern "C" void MiniOSRiscvDiscover(uintptr_t address) noexcept {
    DeviceTree tree{};
    if (!address || !tree.Initialize(address, kTreeLimit)) {
        return;
    }
    Topology data{tree, 0};
    tree.VisitChildren(tree.Root(), ReadCpus, &data);
    if (data.enabled_ & 1u) {
        g_harts = 1;
        while (g_harts < kForegroundCpus && (data.enabled_ & (1u << g_harts))) {
            ++g_harts;
        }
    }
}

/**
 * @brief Returns the upper bound for the online check after tree discovery.
 * @return Number of contiguous hart identifiers starting at zero.
 */
unsigned Virt::HartCount() noexcept {
    return g_harts;
}

/**
 * @brief Provides the same tick rate to the scheduler and the user clock.
 * @return Frequency of the board counter in Hz.
 */
uint32_t Virt::Frequency() noexcept {
    return g_frequency;
}

}  // namespace XOS::MiniOS::Detail
