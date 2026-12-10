/**
 * @file operation.h
 * @brief Converts media backend failures at the public AV boundary.
 */

#ifndef XOS_AV_VIDEO_OPERATION_H
#define XOS_AV_VIDEO_OPERATION_H

#include "../error.h"
#include "../audio/audio-task.h"
#include "../audio/ffmpeg.h"
#include "common/thread/stop-token.h"

#include <array>
#include <exception>
#include <future>
#include <type_traits>
#include <utility>

namespace XOS::AV::Detail {

constexpr AVRational kMediaTimeBase{1, AV_TIME_BASE};  ///< FFmpeg time base in microseconds.

/**
 * @brief Raise a typed error on a failed FFmpeg operation.
 * @param status FFmpeg return value.
 * @param code Category to expose through the AV API.
 * @param operation Context to attach to the backend diagnostic.
 */
inline void Check(int status, Error::Code code, const char* operation) {
    if (status < 0) {
        std::array<char, AV_ERROR_MAX_STRING_SIZE> reason{};
        av_strerror(status, reason.data(), reason.size());
        throw Error{code, std::string(operation) + ": " + reason.data()};
    }
}

/**
 * @brief Run an operation and preserve errors from each stage.
 * @param fallback Category for exceptions from an existing project API.
 * @param work Operation whose result becomes the successful payload.
 * @return A typed result describing the operation outcome.
 */
template <class Work>
auto Run(Error::Code fallback, Work&& work) -> Result<std::invoke_result_t<Work>> {
    using Outcome = Result<std::invoke_result_t<Work>>;
    try {
        if constexpr (std::is_void_v<std::invoke_result_t<Work>>) {
            std::forward<Work>(work)();
            return Outcome::Success();
        } else {
            return Outcome::Success(std::forward<Work>(work)());
        }
    } catch (Error& error) {
        return Outcome::Failure(std::move(error));
    } catch (const std::bad_alloc& error) {
        return Outcome::Failure({Error::Code::INTERNAL, error.what()});
    } catch (const std::exception& error) {
        return Outcome::Failure({fallback, error.what()});
    } catch (...) {
        return Outcome::Failure({fallback, "Unexpected AV operation failure"});
    }
}

/**
 * @brief Queue an operation on the component's bounded workers.
 * @param work Operation returning a typed AV result.
 * @param executor Queue factory. Long operations may provide an independent queue.
 * @return A future that also reports queue submission errors as a result.
 */
template <class Work>
auto RunAsync(Work work, Common::TaskRunner& (*executor)() = XOS::Detail::AudioTasks)
    -> std::future<std::invoke_result_t<Work>> {
    using Outcome = std::invoke_result_t<Work>;
    try {
        return XOS::Detail::RunAudioTask(std::move(work), executor());
    } catch (const std::exception& error) {
        std::promise<Outcome> failed;
        auto                  result = failed.get_future();
        failed.set_value(Outcome::Failure({Error::Code::INTERNAL, error.what()}));
        return result;
    }
}

/**
 * @brief Stop an operation at a cooperative cancellation point.
 * @param stop Token shared with the caller.
 */
inline void CheckStop(Common::StopToken stop) {
    if (stop.stop_requested()) {
        throw Error{Error::Code::CANCELLED, "AV operation cancelled"};
    }
}

}  // namespace XOS::AV::Detail

#endif
