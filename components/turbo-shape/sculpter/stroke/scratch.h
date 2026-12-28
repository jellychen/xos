/**
 * @file scratch.h
 * @brief Lazy per-vertex storage for local surface queries.
 */
#ifndef TS_SCULPTER_STROKE_SCRATCH_H
#define TS_SCULPTER_STROKE_SCRATCH_H

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Reserve a directory, then allocate only pages touched by this stroke.
 * @details Growth and allocation are serial. Workers may read any page and write distinct
 * prepared entries while the directory is stable. Unallocated pages have a uniform value.
 */
template <class T>
class Scratch final {
public:

    explicit Scratch(T initial = {}) : initial_(initial) {
    }

    void Resize(size_t entries) {
        pages_.resize(entries / kSize + (entries % kSize != 0));
        size_ = entries;
    }

    [[nodiscard]] size_t Size() const noexcept {
        return size_;
    }

    [[nodiscard]] T Get(size_t id) const noexcept {
        const auto& page = pages_[id / kSize];
        return page ? (*page)[id % kSize] : initial_;
    }

    /** @brief Allocate before scheduling writes. Only the owning thread calls this method. */
    T& Touch(size_t id) {
        auto& page = pages_[id / kSize];
        if (!page) {
            page = std::make_unique_for_overwrite<Page>();
            page->fill(initial_);
        }
        return (*page)[id % kSize];
    }

    /** @brief Write a distinct entry after Touch has prepared its page. */
    T& Prepared(size_t id) noexcept {
        return (*pages_[id / kSize])[id % kSize];
    }

    /** @brief Discard all data pages while keeping the directory ready for the next stroke. */
    void Release() noexcept {
        for (auto& page : pages_) {
            page.reset();
        }
    }

private:

    static constexpr size_t kSize = 4096 / sizeof(T);
    using Page                    = std::array<T, kSize>;
    std::vector<std::unique_ptr<Page>> pages_;
    size_t                             size_ = 0;
    T                                  initial_;
};
}
#endif
