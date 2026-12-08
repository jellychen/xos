/**
 * @file io-poller.cc
 * @brief Combines native readiness with poll fallback for unsupported descriptors.
 */

#include "io-poller.h"
#include "../../../diagnostics/check.h"

#include <algorithm>
#include <cerrno>
#include <iterator>
#include <limits>

#include <unistd.h>

namespace XOS::Common::Detail {

/**
 * @brief Construct the platform collector with a fallback poll slot for its wake source.
 * @throws std::bad_alloc If poll storage cannot be allocated.
 * @throws std::system_error If the native queue cannot be opened.
 */
IoPoller::IoPoller() : poll_entries_(1) {
    OpenNative();
    poll_entries_.front() = {wait_fd_, POLLIN, 0};
}

/**
 * @brief Close owned platform handles.
 */
IoPoller::~IoPoller() {
    if (wake_fd_ >= 0) {
        close(wake_fd_);
    }
    close(wait_fd_);
}

/**
 * @brief Register readiness with the native queue or the fallback list.
 * @param id Nonzero watch ID.
 * @param fd Borrowed descriptor.
 * @param mask Read and write poll interest flags.
 * @return True for poll fallback, false for native readiness, or a system error.
 * @throws std::bad_alloc If the fallback list cannot grow.
 */
Result<bool, std::error_code> IoPoller::Register(std::uint64_t id, int fd, short mask) {
    using RegisterResult = Result<bool, std::error_code>;
    const auto error     = RegisterNative(id, fd, mask);
    if (error != std::errc::operation_not_supported) {
        if (error) {
            return RegisterResult::Failure(error);
        }
        return RegisterResult::Success(false);
    }
    if (poll_entries_.size() == std::numeric_limits<nfds_t>::max()) {
        return RegisterResult::Failure(std::make_error_code(std::errc::no_buffer_space));
    }

    // Request the read-half EOF indication when poll exposes it.
#ifdef POLLRDHUP
    if ((mask & POLLIN) != 0) {
        mask |= POLLRDHUP;
    }
#endif
    // Keep the arrays aligned if the second append fails.
    poll_entries_.push_back({fd, mask, 0});
    try {
        poll_ids_.push_back(id);
    } catch (...) {
        poll_entries_.pop_back();
        throw;
    }
    return RegisterResult::Success(true);
}

/**
 * @brief Remove the descriptor from its original backend.
 * @param fd Registered descriptor.
 * @param mask Originally registered interest flags.
 * @param usesPoll True for a watch registered on the fallback list.
 */
void IoPoller::Remove(int fd, short mask, bool usesPoll) noexcept {
    if (!usesPoll) {
        RemoveNative(fd, mask);
        return;
    }

    const auto found =
        std::find_if(poll_entries_.begin(), poll_entries_.end(), [fd](const pollfd& entry) {
            return entry.fd == fd;
        });
    CHECK(found != poll_entries_.end() && found != poll_entries_.begin());
    const auto index                           = std::distance(poll_entries_.begin() + 1, found);
    *found                                     = poll_entries_.back();
    poll_ids_[static_cast<std::size_t>(index)] = poll_ids_.back();
    poll_entries_.pop_back();
    poll_ids_.pop_back();
}

/**
 * @brief Collect readiness from the native queue and, when needed, the fallback list.
 * @param timeoutMs Milliseconds to wait, or -1 for an indefinite wait.
 * @return Sorted and consolidated readiness valid until the next wait.
 * @throws std::system_error If the wait fails.
 */
std::span<const IoReadyEvent> IoPoller::Wait(int timeoutMs) {
    auto events = std::span(ready_).first(
        has_native_fds_ && poll_ids_.empty() ? WaitNative(ready_, timeoutMs)
                                             : WaitWithPoll(timeoutMs));
    if (events.empty()) {
        return events;
    }
    // A kqueue read filter and a write filter can report the same watch in one batch.
    std::sort(events.begin(), events.end(), [](const IoReadyEvent& a, const IoReadyEvent& b) {
        return a.id_ < b.id_;
    });
    auto unique = events.begin();
    for (auto event = std::next(unique); event != events.end(); ++event) {
        if (unique->id_ == event->id_) {
            unique->mask_ |= event->mask_;
        } else {
            *++unique = *event;
        }
    }
    return events.first(static_cast<std::size_t>(std::distance(events.begin(), unique)) + 1);
}

/**
 * @brief Wait for fallback events and consume native readiness without a second blocking wait.
 * @param timeoutMs Milliseconds to wait, or -1 for an indefinite wait.
 * @return Number of collected native and fallback events.
 * @throws std::system_error If a wait fails.
 */
std::size_t IoPoller::WaitWithPoll(int timeoutMs) {
    const int ready =
        poll(poll_entries_.data(), static_cast<nfds_t>(poll_entries_.size()), timeoutMs);
    if (ready < 0 && errno != EINTR) {
        throw std::system_error(errno, std::generic_category(), "poll");
    }
    if (ready <= 0) {
        return 0;
    }
    const short wake = poll_entries_.front().revents;
    CHECK((wake & (POLLERR | POLLHUP | POLLNVAL)) == 0);
    std::size_t count = (wake & POLLIN) != 0 ? WaitNative(ready_, 0) : 0;

    // Rotate among poll-only watches when permanently ready descriptors fill a batch.
    const auto total = poll_ids_.size();
    if (total == 0) {
        return count;
    }
    const auto limit = count + native_batch_size_;
    poll_cursor_ %= total;
    for (std::size_t scanned = 0; scanned < total && count < limit; ++scanned) {
        const auto index = poll_cursor_;
        poll_cursor_     = (poll_cursor_ + 1) % total;
        short mask       = poll_entries_[index + 1].revents;
#ifdef POLLRDHUP
        if ((mask & POLLRDHUP) != 0) {
            mask = static_cast<short>((mask & ~POLLRDHUP) | POLLIN | POLLHUP);
        }
#endif
        if (mask != 0) {
            ready_[count++] = {poll_ids_[index], mask};
        }
    }
    return count;
}

}  // namespace XOS::Common::Detail
