/**
 * @file stream.cc
 * @brief Select a Windows adapter and protect asynchronous submissions with a native queue fence.
 */

#include "stream.h"

namespace XOS::Nerion::Detail::D3D {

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
            D3D12_QUERY_HEAP_TYPE_TIMESTAMP, UINT(2 * slots_.size()), 0};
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
    CollectTime(next_);
    slot.Recycle();
    if (!slot.allocator_) {
        Check(
            device_->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator_)),
            "create allocator");
    }
    Check(slot.allocator_->Reset(), "reset allocator");
    if (slot.list_) {
        Check(slot.list_->Reset(slot.allocator_.Get(), nullptr), "reset command list");
    } else {
        Check(
            device_->CreateCommandList(
                0,
                D3D12_COMMAND_LIST_TYPE_DIRECT,
                slot.allocator_.Get(),
                nullptr,
                IID_PPV_ARGS(&slot.list_)),
            "create command list");
    }
    if (timestamps_) {
        slot.list_->EndQuery(timestamps_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(next_ * 2));
    }
    recording_ = true;
    return slot;
}

/**
 * @brief Submit one list and signal its slot before the next recording can overwrite it.
 * @return Completion fence value.
 */
UINT64 Stream::Submit() {
    auto& slot = slots_[next_];
    if (timestamps_) {
        const UINT query = UINT(next_ * 2);
        slot.list_->EndQuery(timestamps_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query + 1);
        slot.list_->ResolveQueryData(
            timestamps_.Get(),
            D3D12_QUERY_TYPE_TIMESTAMP,
            query,
            2,
            timestamp_results_.Get(),
            UINT64(query) * sizeof(UINT64));
    }
    Check(slot.list_->Close(), "close command list");
    recording_ = false;
    ID3D12CommandList* lists[]{slot.list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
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
 */
void Stream::Cancel() noexcept {
    if (recording_) {
        slots_[next_].list_.Reset();
        recording_ = false;
    }
}

/**
 * @brief Avoid kernel waits when the GPU has already retired the requested work.
 * @param value Last required fence value.
 */
void Stream::Wait(UINT64 value) {
    if (!value) {
        return;
    }
    const auto done = fence_->GetCompletedValue();
    if (done == UINT64_MAX) {
        Check(device_->GetDeviceRemovedReason(), "device removed");
    }
    if (done < value) {
        Check(fence_->SetEventOnCompletion(value, event_), "arm fence event");
        if (WaitForSingleObject(event_, INFINITE) != WAIT_OBJECT_0) {
            throw std::runtime_error("D3D12 fence wait failed");
        }
        Check(device_->GetDeviceRemovedReason(), "complete frame");
    }
}

/**
 * @brief Release submitted references once their shared queue reaches the last signal.
 */
void Stream::Drain() {
    Wait(submitted_);
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        CollectTime(index);
        slots_[index].Recycle();
    }
}

/**
 * @brief Read only results whose queue work completed.
 * @param index Slot using this query pair.
 */
void Stream::CollectTime(std::size_t index) {
    auto& slot = slots_[index];
    if (!slot.timing_pending_) {
        return;
    }
    const auto        offset = index * 2 * sizeof(UINT64);
    const D3D12_RANGE read{offset, offset + 2 * sizeof(UINT64)};
    void*             mapped{};
    Check(timestamp_results_->Map(0, &read, &mapped), "map timestamp results");
    const auto*       pair    = static_cast<const UINT64*>(mapped) + index * 2;
    const auto        elapsed = float(double(pair[1] - pair[0]) * 1000.0 / double(timestamp_hz_));
    const D3D12_RANGE noWrite{0, 0};
    timestamp_results_->Unmap(0, &noWrite);
    slot.timing_pending_ = false;
    if (completed_times_.size() < 256) {
        completed_times_.push_back(elapsed);
    }
}

/**
 * @brief Read the fence once and return durations in submission order.
 * @return Available GPU durations in milliseconds.
 */
std::vector<float> Stream::TakeTimes() {
    const auto done = fence_->GetCompletedValue();
    if (done == UINT64_MAX) {
        Check(device_->GetDeviceRemovedReason(), "read timestamps after device removal");
    }
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        const auto index = (next_ + i) % slots_.size();
        if (slots_[index].completion_ <= done) {
            CollectTime(index);
        }
    }
    auto result = std::move(completed_times_);
    completed_times_.clear();
    return result;
}

}  // namespace XOS::Nerion::Detail::D3D
