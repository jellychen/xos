/**
 * @file observation.cc
 * @brief Watches Linux kernel and desktop status notification sources.
 */

#include "observation.h"
#include "../../files/file-watch-native.h"
#include "../../pointer-internal.h"
#include "commands.h"
#include "clipboard-observation.h"
#include "input-method.h"

#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Owns an event descriptor, its interruptible worker, and any backing subprocess.
 */
class DescriptorObservation final {
public:

    using Read = std::function<bool(int, const SignalStatus&)>;

    /**
     * @brief Takes ownership of the descriptor and starts an interruptible notification worker.
     * @param fd Owned or borrowed descriptor identified by the enclosing operation.
     * @param signal Callback that wakes the owning event worker.
     * @param read Callable that reads and processes the event source.
     * @param child Process ID of the owned subprocess.
     * @return The owning observation token, or null if native registration failed.
     */
    static std::shared_ptr<DescriptorObservation>
    Start(int fd, SignalStatus signal, Read read, pid_t child = -1) {
        if (fd < 0) {
            return nullptr;
        }
        std::shared_ptr<DescriptorObservation> watch;
        try {
            watch = std::make_shared<DescriptorObservation>(fd, child);
        } catch (...) {
            close(fd);
            StopLinuxCommandStream(child);
            throw;
        }
        if (watch->stop_ < 0) {
            return nullptr;
        }
        watch->worker_ = std::thread([instance = watch.get(),
                                      read     = std::move(read),
                                      signal = std::move(signal)] { instance->Run(read, signal); });
        return watch;
    }

    /**
     * @brief Stores the supplied descriptor and optional subprocess for later cleanup.
     * @param fd Owned or borrowed descriptor identified by the enclosing operation.
     * @param child Process ID of the owned subprocess.
     */
    DescriptorObservation(int fd, pid_t child) : fd_(fd), child_(child) {
    }

    /**
     * @brief Wakes and joins the worker, then releases the descriptor and subprocess.
     */
    ~DescriptorObservation() {
        if (worker_.joinable()) {
            const std::uint64_t wake = 1;
            while (write(stop_, &wake, sizeof(wake)) < 0 && errno == EINTR) {
            }
            worker_.join();
        }
        if (stop_ >= 0) {
            close(stop_);
        }
        close(fd_);
        StopLinuxCommandStream(child_);
    }

private:

    /**
     * @brief Waits on the native source and shutdown descriptor without polling application state.
     * @param read Callable that reads and processes the event source.
     * @param signal Callback that wakes the owning event worker.
     */
    void Run(const Read& read, const SignalStatus& signal) const {
        std::array<pollfd, 2> ready{
            {{stop_, POLLIN, 0}, {fd_, POLLIN, 0}}
        };
        for (;;) {
            const int count = poll(ready.data(), ready.size(), -1);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (ready[0].revents) {
                return;
            }
            if (count < 0 || (ready[1].revents & (POLLERR | POLLHUP | POLLNVAL)) ||
                ((ready[1].revents & POLLIN) && !read(fd_, signal))) {
                signal(StatusSignal::SOURCE_LOST);
                return;
            }
        }
    }

    int         fd_;
    pid_t       child_;
    int         stop_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    std::thread worker_;
};

/**
 * @brief Reads event output from a local helper for as long as the subscription is active.
 * @param command Executable or native command to dispatch.
 * @param args Arguments passed directly to the native helper.
 * @param signal Callback that wakes the owning event worker.
 * @return The owning observation token, or null if native registration failed.
 */
std::shared_ptr<DescriptorObservation>
ObserveHelper(std::string_view command, const std::vector<std::string>& args, SignalStatus signal) {
    const auto  result = StartLinuxCommandStream(command, args);
    const auto* helper = std::get_if<LinuxCommandStream>(&result);
    if (!helper) {
        return nullptr;
    }
    return DescriptorObservation::Start(
        helper->fd_,
        std::move(signal),
        [](int fd, const SignalStatus& notify) {
            char       buffer[4096];
            const auto count = read(fd, buffer, sizeof(buffer));
            if (count > 0) {
                notify(StatusSignal::REFRESH);
            }
            return count > 0 || (count < 0 && (errno == EAGAIN || errno == EINTR));
        },
        helper->child_);
}

/**
 * @brief Registers real subdirectories on the existing inotify instance.
 * @param fd Inotify instance that already observes the root directory.
 * @param root Directory at the top of the recursive scope.
 * @param mask Changes requested for each directory.
 * @param maxEntries Maximum visited entries including the root, or zero for unlimited.
 * @param stop Cancellation checked before adding another directory.
 * @return True when the tree is covered. Failure leaves the caller on snapshot scanning.
 */
bool AddSubdirectoryWatches(
    int                          fd,
    const std::filesystem::path& root,
    std::uint32_t                mask,
    std::size_t                  maxEntries,
    std::stop_token              stop) {
    namespace fs = std::filesystem;
    std::error_code                  error;
    fs::recursive_directory_iterator entry(root, error);
    std::size_t                      visited = 1;
    for (const fs::recursive_directory_iterator end; !error && entry != end;
         entry.increment(error)) {
        if (stop.stop_requested() || visited == maxEntries) {
            // Closing the instance releases every partial registration before sampling resumes.
            return false;
        }
        ++visited;
        const auto status = entry->symlink_status(error);
        if (error) {
            return false;
        }
        if (fs::is_directory(status) &&
            inotify_add_watch(fd, entry->path().c_str(), mask | IN_ONLYDIR | IN_DONT_FOLLOW) < 0) {
            return false;
        }
    }
    return !error;
}

/**
 * @brief Reads an inotify batch and requests a refresh or registration rebuild.
 * @param source Readable inotify instance.
 * @param notify Callback that wakes the snapshot or status worker.
 * @param filter Optional exact name for clock observation.
 * @param recursive Whether directory topology is part of the native registration.
 * @return False when the instance must be replaced.
 */
bool ReadDirectoryEvents(
    int                 source,
    const SignalStatus& notify,
    std::string_view    filter,
    bool                recursive) {
    char       buffer[4096];
    const auto bytes = read(source, buffer, sizeof(buffer));
    if (bytes < 0) {
        return errno == EAGAIN || errno == EINTR;
    }
    bool       refresh = false;
    const auto length  = static_cast<std::size_t>(bytes);
    for (std::size_t pos = 0; pos < length;) {
        inotify_event event{};
        if (length - pos < sizeof(event)) {
            return false;
        }
        std::memcpy(&event, buffer + pos, sizeof(event));
        pos += sizeof(event);
        if (event.len > length - pos) {
            return false;
        }

        // A dropped batch can hide a directory change that invalidates recursive coverage.
        constexpr auto kTopology = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO;
        if ((event.mask & (IN_IGNORED | IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT)) ||
            (recursive && ((event.mask & IN_Q_OVERFLOW) ||
                           ((event.mask & IN_ISDIR) && (event.mask & kTopology))))) {
            return false;
        }
        const std::string_view name(buffer + pos, strnlen(buffer + pos, event.len));
        refresh |=
            filter.empty() || (event.mask & IN_Q_OVERFLOW) || name == filter || name == "timezone";
        pos += event.len;
    }
    if (refresh) {
        notify(StatusSignal::REFRESH);
    }
    return bytes > 0;
}

/**
 * @brief Observes matching changes in a local directory through inotify.
 * @param path Directory passed to inotify, if available.
 * @param signal Callback that wakes the owning event worker.
 * @param filter Optional exact name whose changes are relevant to the observer.
 * @param recursive Whether to register real directories throughout the subtree.
 * @param stop Cancellation checked during recursive registration.
 * @param maxEntries Maximum visited entries for recursive registration, or zero for unlimited.
 * @return The owning observation token, or null if native registration failed.
 */
std::shared_ptr<DescriptorObservation> ObserveDirectory(
    const std::filesystem::path& path,
    SignalStatus                 signal,
    std::string_view             filter     = {},
    bool                         recursive  = false,
    std::stop_token              stop       = {},
    std::size_t                  maxEntries = 0) {
    if (path.empty() || stop.stop_requested()) {
        return nullptr;
    }
    DescriptorObservation::Read read = [filter, recursive](int source, const SignalStatus& notify) {
        return ReadDirectoryEvents(source, notify, filter, recursive);
    };
    const int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (fd < 0) {
        return nullptr;
    }
    constexpr auto kMask = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_ATTRIB |
                           IN_CLOSE_WRITE | IN_MODIFY | IN_DELETE_SELF | IN_MOVE_SELF;
    if (inotify_add_watch(fd, path.c_str(), kMask | IN_ONLYDIR) < 0) {
        close(fd);
        return nullptr;
    }
    try {
        if (recursive && !AddSubdirectoryWatches(fd, path, kMask, maxEntries, stop)) {
            close(fd);
            return nullptr;
        }
    } catch (...) {
        close(fd);
        throw;
    }
    return DescriptorObservation::Start(fd, std::move(signal), std::move(read));
}

/**
 * @brief Arms timerfd to cancel the next read when the wall clock is set.
 * @param fd Realtime timer descriptor.
 * @return True when the timer was armed.
 */
bool ArmClockTimer(int fd) {
    itimerspec timer{};
    if (clock_gettime(CLOCK_REALTIME, &timer.it_value) != 0) {
        return false;
    }
    timer.it_value.tv_sec += 24 * 60 * 60;
    return timerfd_settime(fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &timer, nullptr) == 0;
}

/**
 * @brief Observes realtime clock jumps and time zone file changes.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveClock(SignalStatus signal) {
    auto      timezone = ObserveDirectory("/etc", signal, "localtime");
    const int fd       = timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC | TFD_NONBLOCK);
    std::shared_ptr<DescriptorObservation> clock;
    if (fd >= 0) {
        if (ArmClockTimer(fd)) {
            clock = DescriptorObservation::Start(
                fd, signal, [](int source, const SignalStatus& notify) {
                    std::uint64_t ticks = 0;
                    const auto    count = read(source, &ticks, sizeof(ticks));
                    if (count == static_cast<ssize_t>(sizeof(ticks))) {
                        notify(StatusSignal::REFRESH);
                    } else if (count < 0 && errno == ECANCELED) {
                        notify(StatusSignal::CLOCK_ADJUSTED);
                    } else {
                        return count < 0 && (errno == EAGAIN || errno == EINTR);
                    }
                    return ArmClockTimer(source);
                });
        } else {
            close(fd);
        }
    }
    if (!timezone && !clock) {
        return {};
    }

    struct ClockObservation {
        std::shared_ptr<DescriptorObservation> timezone_;
        std::shared_ptr<DescriptorObservation> clock_;
    };

    return {
        ObservationSource::NATIVE_AND_SAMPLED,
        std::make_shared<ClockObservation>(
            ClockObservation{std::move(timezone), std::move(clock)})};
}

/**
 * @brief Filters local kernel device events by the selected subsystem.
 * @param subsystem Kernel device subsystem whose notifications can invalidate the snapshot.
 * @param signal Callback that wakes the owning event worker.
 * @return The owning observation token, or null if native registration failed.
 */
std::shared_ptr<DescriptorObservation> ObserveUevents(
    std::string_view subsystem,
    SignalStatus     signal) {
    const int fd =
        socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
    if (fd < 0) {
        return nullptr;
    }
    sockaddr_nl address{};
    address.nl_family = AF_NETLINK;
    address.nl_groups = 1;
    if (bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        close(fd);
        return nullptr;
    }
    return DescriptorObservation::Start(
        fd, std::move(signal), [subsystem](int source, const SignalStatus& notify) {
            std::array<char, 8192> buffer{};
            sockaddr_nl            sender{};
            socklen_t              length = sizeof(sender);
            const auto             bytes  = recvfrom(
                source,
                buffer.data(),
                buffer.size(),
                0,
                reinterpret_cast<sockaddr*>(&sender),
                &length);
            if (bytes < 0) {
                return errno == EAGAIN || errno == EINTR;
            }
            if (sender.nl_pid != 0) {
                return true;
            }
            auto fields = std::string_view(buffer.data(), bytes);
            while (!fields.empty()) {
                const auto end   = fields.find('\0');
                const auto field = fields.substr(0, end);
                if (field.starts_with("SUBSYSTEM=") && field.substr(10) == subsystem) {
                    notify(StatusSignal::REFRESH);
                    break;
                }
                if (end == std::string_view::npos) {
                    break;
                }
                fields.remove_prefix(end + 1);
            }
            return true;
        });
}

/**
 * @brief Listens locally for kernel link, IPv4 address and IPv6 address notifications.
 * @param signal Callback that wakes the inventory reader.
 * @return Owning descriptor worker or a null token when route notifications are unavailable.
 */
std::shared_ptr<DescriptorObservation> ObserveInterfaceChanges(SignalStatus signal) {
    const int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    if (fd < 0) {
        return nullptr;
    }

    sockaddr_nl address{};
    address.nl_family = AF_NETLINK;
    address.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR;
    if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
        close(fd);
        return nullptr;
    }
    return DescriptorObservation::Start(
        fd, std::move(signal), [](int source, const SignalStatus& notify) {
            // Only the sender matters. Each event invalidates the snapshot as a whole.
            char byte{};
            sockaddr_nl sender{};
            socklen_t length = sizeof(sender);
            const auto result = recvfrom(
                source, &byte, sizeof(byte), 0, reinterpret_cast<sockaddr*>(&sender), &length);
            if (result < 0) {
                const auto failure = errno;
                if (failure == ENOBUFS) {
                    notify(StatusSignal::REFRESH);
                }
                return failure == ENOBUFS || failure == EAGAIN || failure == EINTR;
            }
            if (length == sizeof(sender) && sender.nl_family == AF_NETLINK && sender.nl_pid == 0) {
                notify(StatusSignal::REFRESH);
            }
            return true;
        });
}

}  // namespace

#if defined(NXR_PLATFORM_HAS_FILE_WATCH)
/**
 * @brief Uses inotify to wake the filesystem watcher for directory and subtree changes.
 * @param directory Existing directory to pass to inotify.
 * @param recursive Whether to register all non-symlink directories in the subtree.
 * @param maxEntries Maximum entries checked while registering, or zero for unlimited.
 * @param signal Wake callback invoked by the Linux descriptor worker.
 * @param stop Cancellation checked when enumerating the directory tree.
 * @return Owning native registration, or an empty token when no watch can be attached.
 */
std::shared_ptr<void> ObserveFileChanges(
    const std::filesystem::path& directory,
    bool                         recursive,
    std::size_t                  maxEntries,
    SignalStatus                 signal,
    std::stop_token              stop) {
    return ObserveDirectory(directory, std::move(signal), {}, recursive, stop, maxEntries);
}
#endif

/**
 * @brief Resolves the user’s XDG trash files directory.
 * @return An absolute directory path or an empty path when the base is unknown.
 */
std::filesystem::path LinuxTrashFiles() {
    std::filesystem::path data;
    if (const char* configured = std::getenv("XDG_DATA_HOME")) {
        data = configured;
    }
    if (!data.is_absolute()) {
        const char* home = std::getenv("HOME");
        if (!home || !std::filesystem::path(home).is_absolute()) {
            return {};
        }
        data = std::filesystem::path(home) / ".local/share";
    }
    return data / "Trash" / "files";
}

/**
 * @brief Estimates Linux event availability from local providers.
 * @param topic Status topic to observe.
 * @return Expected source before registration.
 */
ObservationSource LinuxObservationSource(StatusTopic topic) {
    switch (topic) {
    case StatusTopic::POINTER: return NativePointerObservationSource();
    case StatusTopic::CLIPBOARD:
        return HasLinuxClipboardObservation() ? ObservationSource::NATIVE
                                              : ObservationSource::SAMPLED;
    case StatusTopic::TRASH:
    case StatusTopic::POWER:
    case StatusTopic::CLOCK:
    case StatusTopic::USB:
    case StatusTopic::CAMERAS:
    case StatusTopic::INPUT_DEVICES:
    case StatusTopic::NETWORK_INTERFACES:
    case StatusTopic::DISPLAY: return ObservationSource::NATIVE_AND_SAMPLED;
    case StatusTopic::INPUT_METHOD:
        return LinuxIbusMonitoringAddress() ? ObservationSource::NATIVE_AND_SAMPLED
                                           : ObservationSource::SAMPLED;
    case StatusTopic::BLUETOOTH:
    case StatusTopic::WIFI:
        return HasLinuxCommand("gdbus") ? ObservationSource::NATIVE_AND_SAMPLED
                                        : ObservationSource::SAMPLED;
    case StatusTopic::AUDIO:
    case StatusTopic::AUDIO_DEVICES:
        return HasLinuxCommand("pactl") ? ObservationSource::NATIVE_AND_SAMPLED
                                        : ObservationSource::SAMPLED;
    default: return ObservationSource::SAMPLED;
    }
}

/**
 * @brief Selects and starts local Linux notification sources.
 * @param topic Status topic to observe.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveLinuxStatus(StatusTopic topic, SignalStatus signal) {
    std::shared_ptr<DescriptorObservation> watch;
    switch (topic) {
    case StatusTopic::POINTER:   return ObserveNativePointer(std::move(signal));
    case StatusTopic::CLIPBOARD: return ObserveNativeClipboard(std::move(signal));
    case StatusTopic::TRASH:
        if (std::holds_alternative<std::string>(
                RunLinuxCommand("gio", {"info", "-a", "trash::item-count", "trash:///"}))) {
            watch = ObserveHelper("gio", {"monitor", "--dir", "trash:///"}, signal);
        }
        if (!watch) {
            watch = ObserveDirectory(LinuxTrashFiles(), std::move(signal));
        }
        break;
    case StatusTopic::POWER:   watch = ObserveUevents("power_supply", std::move(signal)); break;
    case StatusTopic::CLOCK:   return ObserveClock(std::move(signal));
    case StatusTopic::DISPLAY: watch = ObserveUevents("backlight", std::move(signal)); break;
    case StatusTopic::USB:     watch = ObserveUevents("usb", std::move(signal)); break;
    case StatusTopic::CAMERAS: watch = ObserveUevents("video4linux", std::move(signal)); break;
    case StatusTopic::INPUT_DEVICES: watch = ObserveUevents("input", std::move(signal)); break;
    case StatusTopic::NETWORK_INTERFACES:
        watch = ObserveInterfaceChanges(std::move(signal));
        break;
    case StatusTopic::INPUT_METHOD:
        if (auto address = LinuxIbusMonitoringAddress()) {
            watch = ObserveHelper(
                "gdbus", {"monitor", "--address", std::move(*address), "--dest",
                          "org.freedesktop.IBus", "--object-path", "/org/freedesktop/IBus"},
                std::move(signal));
        }
        break;
    case StatusTopic::BLUETOOTH:
        watch = ObserveHelper(
            "gdbus", {"monitor", "--system", "--dest", "org.bluez"}, std::move(signal));
        break;
    case StatusTopic::WIFI:
        watch = ObserveHelper(
            "gdbus",
            {"monitor", "--system", "--dest", "org.freedesktop.NetworkManager"},
            std::move(signal));
        break;
    case StatusTopic::AUDIO:
    case StatusTopic::AUDIO_DEVICES:
        watch = ObserveHelper("pactl", {"subscribe"}, std::move(signal));
        break;
    default: break;
    }
    return watch ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                 : NativeObservation{};
}

}  // namespace XOS::Platform::Internal
