/**
 * @file io-ring.h
 * @brief Mapped I/O queue lifecycle and asynchronous poll completion.
 */
#ifndef MINIOS_PROCESS_IO_RING_H
#define MINIOS_PROCESS_IO_RING_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct Process;
struct Thread;
struct OpenDescription;

/**
 * @brief Creates a ring and publishes its ABI layout.
 */
[[nodiscard]] int CreateRing(Process& process, uint64_t count, uintptr_t output) noexcept;
/**
 * @brief Maps a shared ring region into the caller.
 */
[[nodiscard]] int64_t MapRing(Process& process, const uint64_t* args) noexcept;
/**
 * @brief Submits operations or resumes a completion wait.
 */
[[nodiscard]] int EnterRing(Thread& thread, const uint64_t* args, bool retry) noexcept;
/**
 * @brief Returns poll readiness for the ring descriptor.
 */
[[nodiscard]] uint16_t RingEvents(OpenDescription& file) noexcept;
/**
 * @brief Samples outstanding transfers and polls at scheduler and device boundaries.
 */
void RefreshRingPolls() noexcept;
/**
 * @brief Returns remote user contexts before a deferred operation writes user memory.
 */
void PrepareRingTransfer(Process& process) noexcept;
/**
 * @brief Cancels pending requests before replacing the submitting address space.
 */
void ForgetRingOwner(Process& process) noexcept;
/**
 * @brief Cancels outstanding polls before a target's final release.
 */
void ForgetRingSource(OpenDescription& file) noexcept;

}  // namespace XOS::MiniOS::Detail
#endif
