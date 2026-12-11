/**
 * @file stream.h
 * @brief Own the Windows hardware device, direct queue and bounded in-flight command storage.
 */

#ifndef NXR_ADAPTER_D3D12_STREAM_H
#define NXR_ADAPTER_D3D12_STREAM_H

#include "frame-slot.h"
#include "../../../host-graphics.h"

#include <array>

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
     * @brief Discard an unsubmitted recording after a validation or allocation error.
     */
    void Cancel() noexcept;

    /**
     * @brief Wait for the specified queue position and report device removal.
     * @param value Previously returned completion value.
     */
    void Wait(UINT64 value);

    /**
     * @brief Drain work before swap-chain resize or destruction.
     */
    void Drain();

    /**
     * @brief Collect GPU times from already signaled slots without waiting for hardware.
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
     * @brief Publish the completed duration of a slot before reusing its query indexes.
     * @param index Slot position in the hardware query heap.
     */
    void CollectTime(std::size_t index);

    /**
     * @brief Optional direct-queue timestamps and completed durations awaiting collection.
     */
    ComPtr<ID3D12QueryHeap> timestamps_;
    ComPtr<ID3D12Resource>  timestamp_results_;
    UINT64                  timestamp_hz_{};
    std::vector<float>      completed_times_;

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
