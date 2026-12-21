/**
 * @file descriptor-selection.h
 * @brief Shared native and compatibility descriptor-set readiness reduction.
 */

#ifndef MINIOS_PROCESS_DESCRIPTOR_SELECTION_H
#define MINIOS_PROCESS_DESCRIPTOR_SELECTION_H

#include "abi/poll.h"
#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Keeps requested bits private until every requested descriptor has been validated.
 */
struct DescriptorSelection {
    /**
     * @brief Number of independent descriptor sets accepted by pselect.
     */
    static constexpr unsigned kSets = 3;

    /**
     * @brief Number of ABI words required for a complete descriptor set.
     */
    static constexpr unsigned kWords = Abi::kSelectSetSize / Abi::kSelectWordBits;

    /**
     * @brief Read, write and exceptional sets, reduced in place one word at a time.
     */
    uint64_t bits_[kSets][kWords];

    /**
     * @brief Evaluates only the union of requested descriptors, counting ready bits separately.
     * @tparam Probe Callable returning poll events for a descriptor and its combined interest.
     * @param count Validated exclusive upper bound.
     * @param probe Backend readiness function with no user-visible side effects.
     * @return Total ready bits or a negative bad-descriptor error.
     */
    template <typename Probe>
    [[nodiscard]] int Scan(unsigned count, Probe probe) noexcept {
        using namespace Abi;
        int ready = 0;
        for (unsigned index = 0; index * kSelectWordBits < count; ++index) {
            auto&          read      = bits_[0][index];
            auto&          write     = bits_[1][index];
            auto&          except    = bits_[2][index];
            const unsigned available = count - index * kSelectWordBits;
            const uint64_t valid =
                available < kSelectWordBits ? (uint64_t{1} << available) - 1 : UINT64_MAX;
            read &= valid;
            write &= valid;
            except &= valid;
            for (uint64_t pending = read | write | except; pending; pending &= pending - 1) {
                const unsigned offset   = __builtin_ctzll(pending);
                const uint64_t bit      = uint64_t{1} << offset;
                const uint16_t interest = (read & bit ? kPollRead : 0) |
                                          (write & bit ? kPollWrite : 0) |
                                          (except & bit ? kPollPriority : 0);
                const auto     status   = probe(index * kSelectWordBits + offset, interest);
                if (status & kPollInvalid) {
                    return -kBadDescriptor;
                }
                if (!(status & (kPollRead | kPollHangup | kPollError))) {
                    read &= ~bit;
                }
                if (!(status & (kPollWrite | kPollError))) {
                    write &= ~bit;
                }
                if (!(status & kPollPriority)) {
                    except &= ~bit;
                }
                ready += !!(read & bit) + !!(write & bit) + !!(except & bit);
            }
        }
        return ready;
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
