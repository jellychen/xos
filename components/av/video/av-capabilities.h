/**
 * @file av-capabilities.h
 * @brief Reports the media operations present in the current native build.
 */

#ifndef XOS_AV_VIDEO_AV_CAPABILITIES_H
#define XOS_AV_VIDEO_AV_CAPABILITIES_H

#include <string>
#include <vector>

namespace XOS::AV {

/**
 * @brief Build capabilities for choosing editor features at startup.
 */
struct Capabilities {
    bool video_decode_{};         ///< A video decoder is registered.
    bool mp4_export_{};           ///< MP4 muxer and at least one supported video encoder.
    bool aac_export_{};           ///< An AAC encoder is registered for composition audio.
    bool native_audio_output_{};  ///< An audio output backend is compiled for this platform.
    std::vector<std::string> hardware_devices_;  ///< FFmpeg device types present in this SDK.
};

/**
 * @brief Query the build without opening a file, audio device, or hardware codec.
 * @return Build capabilities. Use the per-source and per-encoder probes for runtime availability.
 */
[[nodiscard]] Capabilities QueryCapabilities();

}  // namespace XOS::AV

#endif
