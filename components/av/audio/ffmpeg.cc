/**
 * @file ffmpeg.cc
 * @brief Translates FFmpeg failures into audio component errors.
 */

#include "ffmpeg.h"

#include <array>
#include <stdexcept>
#include <string>

namespace XOS::Detail {

/**
 * @brief Preserve the native error message when an FFmpeg operation fails.
 * @param status Return value from the operation.
 * @param operation Human-readable operation name.
 * @throws std::runtime_error If status is negative.
 */
void CheckAudioStatus(int status, const char* operation) {
    if (status < 0) {
        // FFmpeg fills the supplied buffer without using a process-global message.
        std::array<char, AV_ERROR_MAX_STRING_SIZE> message{};
        av_strerror(status, message.data(), message.size());
        throw std::runtime_error(std::string(operation) + ": " + message.data());
    }
}

}  // namespace XOS::Detail
