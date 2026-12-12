/**
 * @file error.h
 * @brief Preserves the legacy exception-based audio API on unsupported targets.
 */

#ifndef XOS_AV_AUDIO_UNSUPPORTED_ERROR_H
#define XOS_AV_AUDIO_UNSUPPORTED_ERROR_H

#include <future>
#include <system_error>

namespace XOS::Detail {

/**
 * @brief Describe an unavailable audio codec or device without performing any I/O.
 * @return Standard error suitable for comparison with std::errc::operation_not_supported.
 */
inline std::system_error UnsupportedAudio() {
    return std::system_error(
        std::make_error_code(std::errc::operation_not_supported),
        "Audio backend unavailable on this target");
}

/**
 * @brief Complete an asynchronous request without starting a worker.
 * @tparam T Successful operation type.
 * @return Ready future that reports the same error as a synchronous call.
 */
template <class T>
std::future<T> UnsupportedAudioAsync() {
    std::promise<T> completion;
    completion.set_exception(std::make_exception_ptr(UnsupportedAudio()));
    return completion.get_future();
}

}  // namespace XOS::Detail

#endif
