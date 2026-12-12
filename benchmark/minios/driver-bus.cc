/**
 * @file driver-bus.cc
 * @brief Host checks for probe rollback, IRQ visibility and device ownership.
 */

#include "drivers/driver-bus.h"

#include <cassert>

namespace {

using namespace XOS::MiniOS::Detail;

/**
 * @brief Dependency state, callback trace and driver-private IRQ counter.
 */
bool     g_ready = false;
unsigned g_trace = 0;
unsigned g_irqs  = 0;

/**
 * @brief Runs last on rollback and removal.
 * @param device Device with its original private pointer.
 */
void ReleaseFirst(Device& device) noexcept {
    assert(!device.Owner() && !device.Dispatch() && device.Data() == &g_irqs);
    g_trace = g_trace * 10 + 1;
}

/**
 * @brief Runs before the earlier allocation is returned.
 * @param device Unpublished device.
 */
void ReleaseSecond(Device& device) noexcept {
    assert(!device.Dispatch());
    g_trace = g_trace * 10 + 2;
}

/**
 * @brief Verifies cleanup state on a new probe.
 * @param device Candidate, not yet externally visible.
 * @return Whether the supplier is ready.
 */
ProbeResult Probe(Device& device) noexcept {
    assert(!device.Owner() && !device.Data() && !device.Dispatch());
    device.SetData(&g_irqs);
    assert(device.Manage(ReleaseFirst) && device.Manage(ReleaseSecond));
    return g_ready ? ProbeResult::BOUND : ProbeResult::DEFER;
}

/**
 * @brief Simulates setup failure after filling the entire inline action stack.
 * @param device Unbound instance.
 * @return Rejection so the next driver can try.
 */
ProbeResult Reject(Device& device) noexcept {
    device.SetData(&g_irqs);
    assert(device.Manage(ReleaseFirst) && device.Manage(ReleaseSecond));
    assert(device.Manage(ReleaseSecond) && !device.Manage(ReleaseFirst));
    return ProbeResult::REJECT;
}

/**
 * @brief Records successful detach before any action runs.
 * @param device Unpublished device with valid private data.
 */
void Remove(Device& device) noexcept {
    assert(!device.Dispatch() && device.Data() == &g_irqs);
    g_trace = g_trace * 10 + 3;
}

/**
 * @brief Exercises a routed interrupt.
 * @param device Bound device with published state.
 */
void Interrupt(Device& device) noexcept {
    ++*static_cast<unsigned*>(device.Data());
}

}  // namespace

/**
 * @brief Checks both registration orders and repeated reuse of one device node.
 * @return Zero after all lifecycle assertions pass.
 */
int main() {
    DriverBus            bus;
    DriverBus            other;
    Device               first;
    Device               second;
    const Driver         rejected{"reject", 7, Reject};
    const Driver         driver{"probe", 7, Probe, Remove, Interrupt};
    const Driver         fallback{"fallback", 7, Probe};
    const DeviceResource resource{7, 9, 0x1000, 32};
    assert(bus.Add(first, resource) && !other.Add(first, resource));
    assert(!bus.Add(second, {8, 9, 0x2000, 1}));
    assert(!bus.Add(second, {8, 10, 0x101f, 2}));
    assert(!bus.Add(second, {8, 10, UINTPTR_MAX, 2}));
    assert(!bus.Add(second, {8, 10, 0, 0}));
    assert(bus.Register(rejected) && !bus.Register(rejected));
    assert(g_trace == 221 && !first.Data() && !first.Dispatch());
    g_trace = 0;
    assert(bus.Register(driver) && first.Deferred() && g_trace == 21);
    assert(bus.Register(fallback) && !first.Owner() && !first.Dispatch());
    assert(bus.Unregister(rejected));
    g_ready = true;
    assert(bus.RetryDeferred() == 1 && bus.RetryDeferred() == 0);
    assert(first.Owner() == &driver && first.Dispatch() && g_irqs == 1);
    assert(!first.Manage(ReleaseFirst));
    assert(!bus.Resume() && bus.Suspend() && !bus.Suspend() && bus.Suspended());
    assert(!first.Dispatch() && !first.Owner() && !first.Data() && !bus.Remove(first));
    assert(!bus.Unregister(driver) && !bus.Add(second, {7, 10, 0x1020, 1}));
    g_ready = false;
    assert(!bus.Resume() && bus.Suspended() && !first.Dispatch() && !first.Data());
    g_ready = true;
    assert(bus.Resume() && !bus.Suspended() && first.Dispatch() && g_irqs == 2);
    g_trace = 0;
    assert(bus.Unregister(driver) && g_trace == 321 && !bus.Unregister(driver));
    assert(first.Owner() == &fallback && !first.Dispatch());
    assert(bus.Add(second, {7, 10, 0x1020, 1}) && second.Owner() == &fallback);
    assert(bus.First() == &first && first.Next() == &second && !second.Next());
    assert(!other.Remove(first) && bus.Remove(first) && !first.Data() && !bus.Remove(first));
    assert(bus.First() == &second && bus.Remove(second) && !bus.First());
    assert(other.Add(first, {1, UINT32_MAX, UINTPTR_MAX, 1}));
    assert(other.Add(second, {1, UINT32_MAX, 0, 1}));
    assert(other.Remove(second) && other.Remove(first));
    return 0;
}
