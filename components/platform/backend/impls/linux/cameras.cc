/**
 * @file cameras.cc
 * @brief Enumerates Linux V4L2 video capture endpoints without streaming.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "../../../../../common/functional/scope-exit.h"

#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace XOS::Platform::Internal {

/**
 * @brief Probes visible V4L2 nodes and groups capture nodes by their provider identity.
 * @return Capture inventory or the error that prevented a complete enumeration.
 */
Result<CameraStatus> ReadNativeCameras() {
    namespace fs = std::filesystem;
    std::error_code error;
    if (!fs::is_directory("/sys/class", error)) {
        return error ? FileError(error)
                     : Unavailable("The Linux device class filesystem is unavailable");
    }
    fs::directory_iterator entry("/sys/class/video4linux", error);
    if (error == std::errc::no_such_file_or_directory) {
        return CameraStatus{};
    }
    CameraStatus snapshot;
    for (; !error && entry != fs::directory_iterator{}; entry.increment(error)) {
        const auto name = entry->path().filename();
        if (!name.native().starts_with("video")) {
            continue;
        }
        const auto node = fs::path("/dev") / name;
        const int  fd   = open(node.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            const auto failure = errno;
            if (failure == ENOENT && !fs::exists(entry->path())) {
                continue;
            }
            return FileError({failure, std::generic_category()});
        }
        const XOS::Common::ScopeExit closeDevice([fd]() noexcept { close(fd); });
        v4l2_capability              capability{};
        int                          status;
        do {
            status = ioctl(fd, VIDIOC_QUERYCAP, &capability);
        } while (status < 0 && errno == EINTR);
        if (status < 0) {
            if (errno == ENODEV) {
                continue;
            }
            return FileError({errno, std::generic_category()});
        }
        const auto flags = (capability.capabilities & V4L2_CAP_DEVICE_CAPS)
                               ? capability.device_caps
                               : capability.capabilities;
        if (flags & (V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_VIDEO_CAPTURE_MPLANE)) {
            const auto*            bus = reinterpret_cast<const char*>(capability.bus_info);
            const std::string_view identity(bus, strnlen(bus, sizeof(capability.bus_info)));
            snapshot.device_ids_.push_back(
                identity.empty() ? node.string() : std::string(identity));
        }
    }
    return error ? Result<CameraStatus>(FileError(error))
                 : Result<CameraStatus>(std::move(snapshot));
}

}  // namespace XOS::Platform::Internal
