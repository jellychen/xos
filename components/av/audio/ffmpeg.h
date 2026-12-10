/**
 * @file ffmpeg.h
 * @brief Provides internal ownership and error handling for FFmpeg.
 */

#ifndef NXR_COMPONENTS_AUDIO_FFMPEG_H
#define NXR_COMPONENTS_AUDIO_FFMPEG_H

#include <memory>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libswresample/swresample.h>
}

namespace XOS::Detail {

/**
 * @brief Releases an FFmpeg resource using its pointer-to-pointer deallocation function.
 * @tparam T FFmpeg resource type.
 * @tparam Free Function that releases the resource and clears the pointer.
 */
template <typename T, void (*Free)(T**)>
struct FfmpegDeleter {
    /**
     * @brief Deallocate a non-null resource owned by a smart pointer.
     * @param value Owned FFmpeg resource.
     */
    void operator()(T* value) const noexcept {
        Free(&value);
    }
};

/**
 * @brief Owns an FFmpeg resource with a pointer-to-pointer deallocation function.
 */
template <typename T, void (*Free)(T**)>
using FfmpegPtr = std::unique_ptr<T, FfmpegDeleter<T, Free>>;

/**
 * @brief Translate an FFmpeg failure into an exception with context.
 * @param status Return value from an FFmpeg operation.
 * @param operation Human-readable operation name used for a failure.
 * @throws std::runtime_error If status is negative.
 */
void CheckAudioStatus(int status, const char* operation);

}  // namespace XOS::Detail

#endif
