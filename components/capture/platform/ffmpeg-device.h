/** Device discovery and input shared by desktop routing and capability queries. */
#ifndef XOS_CAPTURE_PLATFORM_FFMPEG_DEVICE_H
#define XOS_CAPTURE_PLATFORM_FFMPEG_DEVICE_H

#include "../backend.h"

namespace XOS::Capture::Detail {

#if defined(XOS_CAPTURE_FFMPEG)
[[nodiscard]] bool HasDeviceInput(const char* name) noexcept;
[[nodiscard]] Result<std::unique_ptr<Stream>> OpenDevice(const char* name, std::string device,
    const Options& source, const OpenControl& control, std::uint64_t window = 0);
#else
[[nodiscard]] inline bool HasDeviceInput(const char*) noexcept {
    return false;
}

[[nodiscard]] inline Result<std::unique_ptr<Stream>> OpenDevice(const char*, const std::string&,
    const Options&, const OpenControl&, std::uint64_t = 0) {
    return Result<std::unique_ptr<Stream>>::Failure({ErrorCode::UNSUPPORTED, "This build has no FFmpeg capture devices"});
}
#endif

}  // namespace XOS::Capture::Detail

#endif  // XOS_CAPTURE_PLATFORM_FFMPEG_DEVICE_H
