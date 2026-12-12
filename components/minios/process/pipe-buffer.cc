/**
 * @file pipe-buffer.cc
 * @brief Transactional pipe allocation and page-aligned transfer operations.
 */
#include "process/pipe-buffer.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Initializes an unowned ring and its first payload frame.
 */
bool PipeBuffer::Initialize(size_t capacity) noexcept {
    capacity_ = capacity;
    if (capacity > kDefault) {
        const auto frame = ClaimKernelFrame();
        if (!frame) {
            return false;
        }
        extended_ = new (reinterpret_cast<void*>(frame)) uint8_t*[kMaximum / kPageSize]{};
    }
    if (!Reserve(0, 1)) {
        Release();
        return false;
    }
    return true;
}

/**
 * @brief Records newly committed pages in a small rollback bitmap.
 */
bool PipeBuffer::Reserve(size_t offset, size_t length) noexcept {
    auto** pages = Pages();
    if (length <= kPageSize - offset % kPageSize && pages[offset / kPageSize]) {
        return true;
    }
    uint64_t added[kMaximum / kPageSize / 64]{};
    for (size_t done = 0; done < length;) {
        const size_t index = offset / kPageSize;
        if (!pages[index]) {
            pages[index] = reinterpret_cast<uint8_t*>(ClaimKernelFrame());
            if (!pages[index]) {
                for (size_t i = 0; i < capacity_ / kPageSize; ++i) {
                    if (added[i / 64] & (uint64_t{1} << (i % 64))) {
                        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(pages[i]));
                        pages[i] = nullptr;
                        --resident_;
                    }
                }
                return false;
            }
            ++resident_;
            added[index / 64] |= uint64_t{1} << (index % 64);
        }
        const auto step = kPageSize - offset % kPageSize;
        done += step;
        offset = (offset + step) & (capacity_ - 1);
    }
    return true;
}

/**
 * @brief Keeps boundary fragments byte-exact and exchanges aligned full pages.
 */
bool PipeBuffer::Transfer(
    PipeBuffer& source,
    size_t      from,
    size_t      to,
    size_t      count,
    bool        move) noexcept {
    if (!Reserve(to, count)) {
        return false;
    }
    while (count) {
        size_t     chunk     = kPageSize - from % kPageSize;
        const auto available = kPageSize - to % kPageSize;
        if (chunk > available) {
            chunk = available;
        }
        if (chunk > count) {
            chunk = count;
        }
        if (move && chunk == kPageSize) {
            auto*& src = source.Pages()[from / kPageSize];
            auto*& dst = Pages()[to / kPageSize];
            auto*  tmp = src;
            src        = dst;
            dst        = tmp;
        } else {
            __builtin_memcpy(At(to), source.At(from), chunk);
        }
        from = (from + chunk) & (source.capacity_ - 1);
        to   = (to + chunk) & (capacity_ - 1);
        count -= chunk;
    }
    return true;
}

/**
 * @brief Exchanges page ownership without touching the payload.
 */
void PipeBuffer::Swap(PipeBuffer& other) noexcept {
    const auto tmp = *this;
    *this          = other;
    other          = tmp;
}

/**
 * @brief Retains one hot page for subsequent small transfers.
 */
void PipeBuffer::Trim() noexcept {
    auto** pages = Pages();
    for (unsigned i = 1; resident_ > 1 && i < capacity_ / kPageSize; ++i) {
        if (pages[i]) {
            ReleaseKernelFrame(reinterpret_cast<uintptr_t>(pages[i]));
            pages[i] = nullptr;
            --resident_;
        }
    }
}

/**
 * @brief Frees the page directory after the last payload reference is gone.
 */
void PipeBuffer::Release() noexcept {
    Trim();
    if (resident_) {
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(Pages()[0]));
    }
    if (extended_) {
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(extended_));
    }
    *this = {};
}

}  // namespace XOS::MiniOS::Detail
