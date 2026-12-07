/**
 * @file async-stream.h
 * @brief Keeps a callback queue alive for an asynchronous capture session.
 */

#ifndef NXR_COMPONENTS_CAPTURE_DETAIL_ASYNC_STREAM_H
#define NXR_COMPONENTS_CAPTURE_DETAIL_ASYNC_STREAM_H

#include "sample-queue.h"

#include <functional>

namespace XOS::Capture::Detail {

/** Runs the backend's ordered teardown before releasing its sample queue. */
class AsyncStream final : public Stream {
public:
    AsyncStream(std::shared_ptr<SampleQueue> samples, std::function<void()> close)
        : samples_(std::move(samples)), close_(std::move(close)) {}

    ~AsyncStream() override { close_(); }

    Result<Sample> Read(Clock::time_point deadline) override { return samples_->Read(deadline); }

private:
    std::shared_ptr<SampleQueue> samples_;
    std::function<void()> close_;
};

}  // namespace XOS::Capture::Detail

#endif  // NXR_COMPONENTS_CAPTURE_DETAIL_ASYNC_STREAM_H
