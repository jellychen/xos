/**
 * @file poll.cc
 * @brief Supplies socket readiness for POSIX targets without epoll or kqueue.
 */

#include "readiness.h"

#include <algorithm>
#include <cerrno>
#include <vector>

#if __has_include(<poll.h>)
#include <poll.h>
#else
#include <sys/poll.h>
#endif

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Uses poll with a rotating cursor to serve continuously ready sockets fairly.
 */
class PollQueue final : public Readiness {
public:

    /**
     * @brief Register or change the requested events for a socket.
     * @param id Socket generation.
     * @param fd Native socket descriptor.
     * @param previous Prior interest flags.
     * @param next Requested interest flags.
     * @return Empty on success.
     */
    std::error_code Update(std::uintptr_t id, int fd, unsigned previous, unsigned next) override {
        const short events =
            static_cast<short>(((next & 1U) ? POLLIN : 0) | ((next & 2U) ? POLLOUT : 0));
        if (previous == 0) {
            const auto free = std::find(ids_.begin(), ids_.end(), 0);
            if (free != ids_.end()) {
                entries_[static_cast<std::size_t>(free - ids_.begin())] = {fd, events, 0};
                *free                                                   = id;
            } else {
                ids_.push_back(id);
                try {
                    entries_.push_back({fd, events, 0});
                } catch (...) {
                    ids_.pop_back();
                    throw;
                }
            }
        } else {
            const auto index =
                static_cast<std::size_t>(std::find(ids_.begin(), ids_.end(), id) - ids_.begin());
            if (next == 0) {
                ids_[index]     = 0;
                entries_[index] = {-1, 0, 0};
            } else {
                entries_[index].events = events;
            }
        }
        return {};
    }

    /**
     * @brief Wait for one ready socket in round-robin order.
     * @param timeoutMs Maximum wait in milliseconds.
     * @param id Ready socket generation.
     * @param mask Ready directions.
     * @return Empty on success or interruption, or the native error.
     */
    std::error_code Wait(int timeoutMs, std::uintptr_t& id, unsigned& mask) override {
        const int count = poll(entries_.data(), static_cast<nfds_t>(entries_.size()), timeoutMs);
        if (count < 0 && errno != EINTR) {
            return {errno, std::generic_category()};
        }
        if (count > 0) {
            for (std::size_t index = 0; index < ids_.size(); ++index) {
                const auto slot   = cursor_++ % ids_.size();
                const auto events = entries_[slot].revents;
                if (events != 0) {
                    id   = ids_[slot];
                    mask = ((events & POLLIN) ? 1U : 0U) | ((events & POLLOUT) ? 2U : 0U);
                    if (events & (POLLERR | POLLHUP | POLLNVAL)) {
                        mask = 3;
                    }
                    break;
                }
            }
        }
        return {};
    }

private:

    /**
     * @brief Poll descriptors indexed like ids_.
     */
    std::vector<pollfd> entries_;
    /**
     * @brief Socket generations, with zero marking free slots.
     */
    std::vector<std::uintptr_t> ids_;
    /**
     * @brief Next slot considered for dispatch.
     */
    std::size_t cursor_ = 0;
};

}  // namespace

/**
 * @brief Construct the portable POSIX queue.
 * @return Owned poll queue.
 */
std::unique_ptr<Readiness> CreatePollReadiness() {
    return std::make_unique<PollQueue>();
}

}  // namespace XOS::Service::Detail
