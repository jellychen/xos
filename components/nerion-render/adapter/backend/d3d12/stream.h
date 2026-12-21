/**
 * @file stream.h
 * @brief Own the Windows hardware device, direct queue and bounded in-flight command storage.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_STREAM_H
#define NXR_RENDER_ADAPTER_D3D12_STREAM_H

#include "frame-slot.h"
#include "../../gpu-frame-times.h"
#include "../../../host-graphics.h"

#include <array>
#include <optional>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Begin and submit command lists on the render thread. Wait only for a reused slot or an
 * explicit capture.
 */
class Stream final {
public:

    /**
     * @brief Retain a host queue or select a hardware adapter and create a direct queue.
     * @param host Optional native direct queue from the application.
     * @param timing Allocate timestamp queries only when requested.
     */
    explicit Stream(const HostGraphics& host, bool timing);

    /**
     * @brief Drain outstanding work before releasing allocator references.
     */
    ~Stream();

    /**
     * @brief Begin a new list after the oldest of three frame slots becomes available.
     * @return Slot retained until the corresponding queue fence signals.
     */
    FrameSlot& Begin();

    /**
     * @brief Close and execute the active recording and publish its fence.
     * @return Completion value of the submitted work.
     */
    UINT64 Submit();

    /**
     * @brief Timestamp the rendered image before a profiled readback issues its copy.
     */
    void MarkReadbackStart();

    /**
     * @brief Discard an unsubmitted recording after a validation or allocation error.
     * @param sharedWork Whether Ganesh may already have submitted writes to retained attachments.
     */
    void Cancel(bool sharedWork) noexcept;

    /**
     * @brief Retire completed frames after waiting only if the requested work is still pending.
     * @param value Previously returned completion value, or zero to poll without waiting.
     * @return Render time when this call retires the requested timestamped submission.
     */
    std::optional<double> Wait(UINT64 value);

    /**
     * @brief Drain work before swap-chain resize or destruction.
     */
    void Drain();

    /**
     * @brief Retire signaled slots and return their GPU times without waiting for hardware.
     * @return Completed GPU durations in milliseconds.
     */
    [[nodiscard]] std::vector<float> TakeTimes();

    /**
     * @brief Device, queue and factory used by all renderer resources and presentations.
     */
    ComPtr<ID3D12Device>       device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDXGIFactory4>      factory_;

    /**
     * @brief Stable UTF-8 driver name exposed by the public renderer.
     */
    std::string driver_;

private:

    /**
     * @brief Monotonic fence and auto-reset notification used only when a wait is necessary.
     */
    ComPtr<ID3D12Fence> fence_;
    HANDLE              event_{};
    UINT64              submitted_{};

    /**
     * @brief Read the native completion value and reject a removed device.
     * @return Last confirmed signal on the renderer's direct queue.
     */
    [[nodiscard]] UINT64 CompletedFence() const;

    /**
     * @brief Release signaled slots in submission order while saving their timestamps.
     * @param completed Latest value confirmed by the native fence.
     * @param requested Signal whose render duration the caller is collecting.
     * @return Render duration of the matching slot, when available.
     */
    std::optional<double> RetireCompleted(UINT64 completed, UINT64 requested);

    /**
     * @brief Publish the completed duration of a slot before reusing its query indexes.
     * @param index Slot position in the hardware query heap.
     * @return GPU duration through rendering, excluding an explicitly profiled pixel transfer.
     */
    std::optional<double> CollectTime(std::size_t index);

    /**
     * @brief Optional direct-queue timestamps and completed durations awaiting collection.
     */
    ComPtr<ID3D12QueryHeap> timestamps_;
    ComPtr<ID3D12Resource>  timestamp_results_;
    UINT64                  timestamp_hz_{};
    GpuFrameTimes           completed_times_;

    /**
     * @brief Three independent native allocators allow overlapping CPU and GPU work.
     */
    std::array<FrameSlot, 3> slots_;
    std::size_t              next_{};
    bool                     recording_{};
    bool                     failed_{};
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
