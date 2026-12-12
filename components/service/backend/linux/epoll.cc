/**
 * @file epoll.cc
 * @brief Collects level-triggered socket readiness on Linux and Android.
 */

#include "../posix/readiness.h"

#if __has_include(<sys/epoll.h>)
#include <array>
#include <cerrno>

#include <sys/epoll.h>
#include <unistd.h>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Owns an epoll queue polled by the service loop thread.
 */
class Epoll final : public Readiness {
public:

    /**
     * @brief Open an epoll queue with close-on-exec.
     * @throws std::system_error If the system cannot allocate a descriptor.
     */
    Epoll() : queue_(epoll_create1(EPOLL_CLOEXEC)) {
        if (queue_ < 0) {
            throw std::system_error(errno, std::generic_category(), "epoll_create1");
        }
    }

    /**
     * @brief Close the epoll descriptor.
     */
    ~Epoll() override {
        close(queue_);
    }

    /**
     * @brief Apply one socket's interest to the queue.
     * @param id Socket generation.
     * @param fd Native descriptor.
     * @param previous Previously armed flags.
     * @param next Requested flags.
     * @return Empty on success or the native error.
     */
    std::error_code Update(std::uintptr_t id, int fd, unsigned previous, unsigned next) override {
        const int   op = previous == 0 ? EPOLL_CTL_ADD : next == 0 ? EPOLL_CTL_DEL : EPOLL_CTL_MOD;
        epoll_event entry{};
        entry.data.u64 = id;
        entry.events   = ((next & 1U) ? EPOLLIN : 0U) | ((next & 2U) ? EPOLLOUT : 0U);
        int result;
        do {
            result = epoll_ctl(queue_, op, fd, &entry);
        } while (result < 0 && errno == EINTR);
        return result < 0 ? std::error_code(errno, std::generic_category()) : std::error_code{};
    }

    /**
     * @brief Read one ready socket from the kernel queue.
     * @param timeoutMs Maximum wait in milliseconds.
     * @param id Ready socket generation.
     * @param mask Ready directions, with both considered ready on terminal events.
     * @return Empty on success or interruption, or a native wait error.
     */
    std::error_code Wait(int timeoutMs, std::uintptr_t& id, unsigned& mask) override {
        if (next_ == count_) {
            const int count =
                epoll_wait(queue_, ready_.data(), static_cast<int>(ready_.size()), timeoutMs);
            if (count < 0 && errno != EINTR) {
                return {errno, std::generic_category()};
            }
            next_  = 0;
            count_ = count > 0 ? static_cast<std::size_t>(count) : 0;
        }
        if (next_ != count_) {
            // Each event carries a generation so a cached event cannot target a reused socket.
            const auto& entry = ready_[next_++];
            id                = static_cast<std::uintptr_t>(entry.data.u64);
            mask = ((entry.events & EPOLLIN) ? 1U : 0U) | ((entry.events & EPOLLOUT) ? 2U : 0U);
            if (entry.events & (EPOLLERR | EPOLLHUP)) {
                mask = 3;
            }
        }
        return {};
    }

private:

    /**
     * @brief Owned epoll descriptor.
     */
    int queue_;

    /**
     * @brief Readiness events retained from one kernel wait.
     */
    std::array<epoll_event, 64> ready_;

    /**
     * @brief First unconsumed event in the current batch.
     */
    std::size_t next_ = 0;

    /**
     * @brief Events placed in the current batch.
     */
    std::size_t count_ = 0;
};

}  // namespace

/**
 * @brief Open the Linux readiness backend.
 * @return Owned epoll queue.
 */
std::unique_ptr<Readiness> CreateNativeReadiness() {
    return std::make_unique<Epoll>();
}

}  // namespace XOS::Service::Detail
#else
/**
 * @brief Use poll when the target SDK omits epoll.
 * @return Owned POSIX readiness queue.
 */
std::unique_ptr<XOS::Service::Detail::Readiness> XOS::Service::Detail::CreateNativeReadiness() {
    return CreatePollReadiness();
}
#endif
