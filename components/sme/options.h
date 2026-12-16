/**
 * @file options.h
 * @brief Configure a bounded service before opening its first port.
 */

#ifndef XOS_SME_OPTIONS_H
#define XOS_SME_OPTIONS_H

#include "types.h"

#include <string>

namespace XOS::Sme {

/**
 * @brief Configure a bounded service before opening its first port.
 */
struct Options {
    /**
     * @brief Maximum bytes per sample. Event ports reserve no payload storage.
     */
    std::size_t capacity_ = 64 * 1024;

    /**
     * @brief Total slots for writing, queued, retained and borrowed samples, from 1 to kMaxSlots.
     */
    std::uint32_t slots_ = 8;

    /**
     * @brief Maximum outstanding queued messages per recipient, at most slots_.
     */
    std::uint32_t depth_ = 4;

    /**
     * @brief Recent publications replayed to new subscribers across this service, at most depth_.
     */
    std::uint32_t history_ = 0;

    /**
     * @brief Shared limit on simultaneously attached ports.
     */
    std::uint32_t max_ports_ = kMaxPorts;

    /**
     * @brief Per-port limit on outstanding writable loans.
     */
    std::uint32_t max_loans_ = 1;

    /**
     * @brief Per-port limit on outstanding read leases.
     */
    std::uint32_t max_borrows_ = 4;

    /**
     * @brief Local active polling iterations before sleeping. Zero favors idle power.
     */
    std::uint32_t spin_count_ = 4096;

    /**
     * @brief Queue admission policy. A fully pinned pool never overwrites held samples.
     */
    Overflow overflow_ = Overflow::REJECT;

    /**
     * @brief Open policy for this call only.
     */
    OpenMode mode_ = OpenMode::OPEN_OR_CREATE;

    /**
     * @brief Application layout identifier. All participants must agree.
     */
    std::uint64_t schema_ = 0;

    /**
     * @brief Independent namespace within the backing directory.
     */
    std::uint32_t domain_ = 0;

    /**
     * @brief Optional UTF-8 path to an existing private local directory shared by all participants.
     */
    std::string directory_;

    /**
     * @brief Optional node label of up to 63 bytes for discovery.
     */
    std::string node_;

    /**
     * @brief Exact service metadata for compatibility checks, up to 127 bytes.
     */
    std::string attributes_;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_OPTIONS_H
