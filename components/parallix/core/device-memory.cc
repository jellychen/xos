/**
 * @file device-memory.cc
 * @brief Transfer only explicitly requested array data across the device boundary.
 */

#include "device-memory.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix::Detail {

/**
 * @brief Allocate uninitialized storage shared by a computer and its derived arrays.
 * @param context Owning device queue and native allocator.
 * @param size Number of floats, zero for empty storage.
 * @return One retained native or host allocation.
 * @throws std::invalid_argument On a size or device limit violation.
 * @throws std::runtime_error For device allocation failure.
 */
std::shared_ptr<DeviceMemory> DeviceMemory::Allocate(
    const std::shared_ptr<ResidentContext>& context,
    std::size_t                             size) {
    if (size > UINT32_MAX || size > std::numeric_limits<std::size_t>::max() / sizeof(float)) {
        throw std::invalid_argument("Device array exceeds addressable storage");
    }
    /*
     * Empty arrays need no driver allocation. Each nonempty handle owns
     * a native buffer and only retains a mapping if one is available.
     */
    auto memory    = std::make_shared<DeviceMemory>();
    memory->owner_ = context;
    memory->size_  = size;
    if (size) {
        if (context->allocate_) {
            memory->resource_ = context->allocate_(size, memory->elements_);
            return memory;
        }

        /*
         * The three CPU executors access the same dense allocation directly.
         */
        auto values       = std::make_shared_for_overwrite<float[]>(size);
        memory->elements_ = {values.get(), size};
        memory->resource_ = std::move(values);
    }
    return memory;
}

/**
 * @brief Populate an idle array while holding the submission lock.
 * @param values Host source of exactly the allocation size.
 * @throws std::runtime_error On a failed driver transfer.
 */
void DeviceMemory::Write(std::span<const float> values) const {
    if (size_ && owner_->write_) {
        owner_->write_(resource_.get(), values);
    } else {
        std::ranges::copy(values, elements_.begin());
    }
    ++version_;
    owner_->traffic_.uploaded_bytes_ += values.size_bytes();
}

/**
 * @brief Fetch an idle array while holding the submission lock.
 * @param result Host destination of exactly the allocation size.
 * @throws std::runtime_error On a failed driver transfer.
 */
void DeviceMemory::Read(std::span<float> result) const {
    if (size_ && owner_->read_) {
        owner_->read_(resource_.get(), result);
    } else {
        std::ranges::copy(elements_, result.begin());
    }
    owner_->traffic_.downloaded_bytes_ += result.size_bytes();
}

}  // namespace XOS::Parallix::Detail
