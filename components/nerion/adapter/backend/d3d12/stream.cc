/**
 * @file stream.cc
 * @brief Select a Windows adapter and protect asynchronous submissions with a native queue fence.
 */

#include "stream.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Reserve optional upload start, raster start, render end and optional readback end.
 */
static constexpr UINT kQueriesPerSlot = 4;

/**
 * @brief Open the supplied stream or prefer the highest-performance available hardware adapter.
 * @param host Borrowed direct queue, if the renderer is embedded.
 * @param timing Whether to record native timestamps.
 */
Stream::Stream(const HostGraphics& host, bool timing) {
    Check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory_)), "create DXGI factory");
    ComPtr<IDXGIAdapter1> adapter;
    if (host.backend_ == Backend::D3D12) {
        queue_ = static_cast<ID3D12CommandQueue*>(host.queue_);
        if (!queue_ || queue_->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            queue_->GetDesc().NodeMask > 1) {
            throw std::invalid_argument("D3D12 host requires a node-zero direct queue");
        }
        Check(queue_->GetDevice(IID_PPV_ARGS(&device_)), "query host device");
        Check(
            factory_->EnumAdapterByLuid(device_->GetAdapterLuid(), IID_PPV_ARGS(&adapter)),
            "identify host adapter");
    } else {
        ComPtr<IDXGIFactory6> preferred;
        factory_.As(&preferred);

        /*
         * Older DXGI versions still enumerate usable hardware. Avoid software adapters in
         * automatic selection, since their timings cannot represent hardware performance.
         */
        for (UINT index = 0;; ++index) {
            const auto result =
                preferred ? preferred->EnumAdapterByGpuPreference(
                                index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter))
                          : factory_->EnumAdapters1(index, &adapter);
            if (result == DXGI_ERROR_NOT_FOUND) {
                throw std::runtime_error("D3D12 found no compatible hardware adapter");
            }
            Check(result, "enumerate adapter");
            DXGI_ADAPTER_DESC1 description{};
            Check(adapter->GetDesc1(&description), "query adapter");
            if (!(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                SUCCEEDED(D3D12CreateDevice(
                    adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_)))) {
                break;
            }
            adapter.Reset();
        }
        D3D12_COMMAND_QUEUE_DESC description{};
        Check(
            device_->CreateCommandQueue(&description, IID_PPV_ARGS(&queue_)),
            "create direct queue");
    }
    DXGI_ADAPTER_DESC1 description{};
    Check(adapter->GetDesc1(&description), "query adapter name");
    char utf8[512]{};
    WideCharToMultiByte(
        CP_UTF8, 0, description.Description, -1, utf8, sizeof(utf8), nullptr, nullptr);
    driver_ = utf8;
    Check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "create fence");
    if (timing && SUCCEEDED(queue_->GetTimestampFrequency(&timestamp_hz_)) && timestamp_hz_) {
        const D3D12_QUERY_HEAP_DESC queries{
            D3D12_QUERY_HEAP_TYPE_TIMESTAMP, UINT(kQueriesPerSlot * slots_.size()), 0};
        Check(
            device_->CreateQueryHeap(&queries, IID_PPV_ARGS(&timestamps_)),
            "create timestamp heap");
        timestamp_results_ = Allocate(
            device_.Get(),
            BufferDescription(queries.Count * sizeof(UINT64)),
            D3D12_HEAP_TYPE_READBACK,
            D3D12_RESOURCE_STATE_COPY_DEST);
    }
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event_) {
        Check(HRESULT_FROM_WIN32(GetLastError()), "create fence event");
    }
}

/**
 * @brief Wait for the last valid submission before discarding the native objects.
 */
Stream::~Stream() {
    try {
        Drain();
    } catch (...) {
        /*
         * A removed device can no longer execute the recorded references.
         */
    }
    CloseHandle(event_);
}

/**
 * @brief Retire one slot, then reset only the storage owned by that slot.
 * @return Active frame's command list and resource leases.
 */
FrameSlot& Stream::Begin() {
    if (failed_) {
        throw std::runtime_error("D3D12 queue failed, recreate the renderer");
    }
    auto& slot = slots_[next_];
    Wait(slot.completion_);
    slot.Begin(device_.Get());
    if (timestamps_) {
        slot.upload_timestamps_ = timestamps_.Get();
        slot.upload_query_      = UINT(next_ * kQueriesPerSlot);
        slot.list_->EndQuery(
            timestamps_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot.upload_query_ + 1);
    }
    recording_ = true;
    return slot;
}

/**
 * @brief Mark the end of the render commands without splitting a capture into two submissions.
 */
void Stream::MarkReadbackStart() {
    if (timestamps_) {
        auto& slot = slots_[next_];
        slot.list_->EndQuery(
            timestamps_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot.upload_query_ + 2);
        slot.has_readback_timestamp_ = true;
    }
}

/**
 * @brief Submit new assets before rendering and protect both recordings with the same fence.
 * @return Completion fence value.
 */
UINT64 Stream::Submit() {
    auto& slot = slots_[next_];
    if (timestamps_) {
        /*
         * Resolve only initialized queries. Cached frames start at the raster timestamp.
         */
        const UINT query = slot.upload_query_ + (slot.uploading_ ? 0u : 1u);
        const UINT count = (slot.has_readback_timestamp_ ? 3u : 2u) + UINT(slot.uploading_);
        slot.list_->EndQuery(timestamps_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query + count - 1);
        slot.list_->ResolveQueryData(
            timestamps_.Get(),
            D3D12_QUERY_TYPE_TIMESTAMP,
            query,
            count,
            timestamp_results_.Get(),
            UINT64(query) * sizeof(UINT64));
    }
    ID3D12CommandList* lists[2];
    UINT               count = 0;
    if (slot.uploading_) {
        Check(slot.upload_list_->Close(), "close asset uploads");
        lists[count++] = slot.upload_list_.Get();
    }
    Check(slot.list_->Close(), "close command list");
    lists[count++] = slot.list_.Get();
    recording_     = false;
    queue_->ExecuteCommandLists(count, lists);
    const auto value  = submitted_ + 1;
    const auto result = queue_->Signal(fence_.Get(), value);
    if (FAILED(result)) {
        failed_ = true;
        Check(result, "signal submitted work");
    }
    slot.completion_ = submitted_ = value;
    slot.timing_pending_          = timestamps_ != nullptr;
    next_                         = (next_ + 1) % slots_.size();
    return value;
}

/**
 * @brief Drop a failed recording so its allocator can start fresh on retry.
 * @param sharedWork Retain the active slot through earlier Ganesh work on the direct queue.
 */
void Stream::Cancel(bool sharedWork) noexcept {
    if (!recording_) {
        return;
    }
    auto& slot = slots_[next_];
    slot.list_.Reset();
    if (slot.uploading_) {
        slot.upload_list_.Reset();
    }
    recording_ = false;
    if (!sharedWork) {
        /*
         * An unsubmitted list owns no GPU work. Drop its transient leases immediately.
         */
        slot.Recycle();
        return;
    }

    /*
     * Ganesh can have flushed part of the failed frame before a painter threw.
     * Preserve its native attachment leases through the shared queue's fence even
     * though the compositor list never executes.
     */
    const auto value = submitted_ + 1;
    if (FAILED(queue_->Signal(fence_.Get(), value))) {
        failed_ = true;
        return;
    }
    slot.completion_ = submitted_ = value;
    slot.timing_pending_          = false;
    next_                         = (next_ + 1) % slots_.size();
}

/**
 * @brief Read the fence without treating device removal as completed GPU work.
 * @return Native completion value below the device-removal sentinel.
 */
UINT64 Stream::CompletedFence() const {
    const auto done = fence_->GetCompletedValue();
    if (done == UINT64_MAX) {
        const auto reason = device_->GetDeviceRemovedReason();
        Check(FAILED(reason) ? reason : DXGI_ERROR_DEVICE_REMOVED, "device removed");
    }
    return done;
}

/**
 * @brief Avoid kernel waits when the required queue value has already signaled.
 * @param value Last required fence value, or zero for a nonblocking poll.
 * @return Render time of this submission when its queries retire during the wait.
 */
std::optional<double> Stream::Wait(UINT64 value) {
    auto done = CompletedFence();
    if (done < value) {
        Check(fence_->SetEventOnCompletion(value, event_), "arm fence event");
        // A borrowed queue can legitimately stall behind a host fence. Poll for
        // removal without imposing a deadline or registering duplicate events.
        do {
            const auto status = WaitForSingleObject(event_, 500);
            if (status == WAIT_TIMEOUT) {
                Check(device_->GetDeviceRemovedReason(), "device removed during fence wait");
            } else if (status != WAIT_OBJECT_0) {
                throw std::runtime_error("D3D12 fence wait failed");
            }
            done = CompletedFence();
        } while (done < value);
    }
    return RetireCompleted(done, value);
}

/**
 * @brief Release submitted references once their shared queue reaches the last signal.
 */
void Stream::Drain() {
    Wait(submitted_);
}

/**
 * @brief Release native references as soon as the render thread observes their completed fence.
 * @param completed Latest signal already visible to the CPU.
 * @param requested Signal whose render duration is needed by the caller.
 * @return Render duration for that signal alone.
 */
std::optional<double> Stream::RetireCompleted(UINT64 completed, UINT64 requested) {
    std::optional<double> result;
    const auto            oldest = next_;

    /*
     * Walk the slot ring in submission order. A zero completion value identifies idle or
     * unsubmitted state and cannot authorize reclamation of a queued resource.
     */
    for (std::size_t offset = 0; offset < slots_.size(); ++offset) {
        const auto index = (oldest + offset) % slots_.size();
        auto&      slot  = slots_[index];
        if (slot.completion_ && slot.completion_ <= completed) {
            const auto duration = CollectTime(index);
            if (slot.completion_ == requested) {
                result = duration;
            }
            slot.Recycle();
        }
    }
    return result;
}

/**
 * @brief Read only results whose queue work completed.
 * @param index Slot whose resolved results are safe to read.
 * @return Render duration in milliseconds if timing was enabled.
 */
std::optional<double> Stream::CollectTime(std::size_t index) {
    auto& slot = slots_[index];
    if (!slot.timing_pending_) {
        return std::nullopt;
    }
    const auto        first = index * kQueriesPerSlot + (slot.uploading_ ? 0u : 1u);
    const auto        count = (slot.has_readback_timestamp_ ? 3u : 2u) + UINT(slot.uploading_);
    const D3D12_RANGE read{first * sizeof(UINT64), (first + count) * sizeof(UINT64)};
    void*             mapped{};
    Check(timestamp_results_->Map(0, &read, &mapped), "map timestamp results");
    const auto*       ticks     = static_cast<const UINT64*>(mapped) + first;
    const auto        begin     = ticks[0];
    const auto        end       = ticks[count - 1];
    const auto        renderEnd = ticks[1 + UINT(slot.uploading_)];
    const D3D12_RANGE noWrite{0, 0};
    timestamp_results_->Unmap(0, &noWrite);
    slot.timing_pending_ = false;

    /*
     * The transfer endpoint can be disjoint even when both render queries are
     * valid. Validate the two intervals independently before unsigned subtraction.
     */
    if (renderEnd < begin || begin == 0) {
        return std::nullopt;
    }
    if (end >= renderEnd) {
        completed_times_.Record(float(double(end - begin) * 1000.0 / double(timestamp_hz_)));
    }
    return double(renderEnd - begin) * 1000.0 / double(timestamp_hz_);
}

/**
 * @brief Read the fence once and return durations in submission order.
 * @return Available GPU durations in milliseconds.
 */
std::vector<float> Stream::TakeTimes() {
    RetireCompleted(CompletedFence(), 0);
    return completed_times_.Take();
}

}  // namespace XOS::Nerion::Detail::D3D
