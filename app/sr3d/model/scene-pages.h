/**
 * @file scene-pages.h
 * @brief Share unmodified chunks of a document between view, history and worker snapshots.
 */
#ifndef APP_SR3D_MODEL_SCENE_PAGES_H
#define APP_SR3D_MODEL_SCENE_PAGES_H

#include <algorithm>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Sr3d::Detail {
/**
 * @brief Indexed rows with copy-on-write pages. Range iteration is always read-only.
 * @details Keep mutable references local to one operation. Publish snapshots only after
 *          writes finish. A page owns the resources of its constructed rows alone.
 */
template <class T>
class ScenePages {
    using Page                               = std::vector<T>;
    static constexpr std::size_t       kSize = 128;
    std::vector<std::shared_ptr<Page>> pages_;
    std::size_t                        size_{};

    /** @brief Detach only the page receiving the edit. */
    Page& Write(std::size_t index) {
        auto& page = pages_[index / kSize];
        if (page.use_count() > 1) {
            auto copy = std::make_shared<Page>();
            copy->reserve(kSize);
            copy->assign(page->begin(), page->end());
            page = std::move(copy);
        }
        return *page;
    }

public:

    /** @brief Read without detaching pages even when iterating a mutable document. */
    struct Cursor {
        using value_type        = T;
        using difference_type   = std::ptrdiff_t;
        using iterator_category = std::forward_iterator_tag;
        const ScenePages* source_{};
        std::size_t       index_{};
        bool              operator==(const Cursor&) const = default;

        const T& operator*() const {
            return (*source_)[index_];
        }

        Cursor& operator++() {
            ++index_;
            return *this;
        }

        Cursor operator++(int) {
            auto it = *this;
            ++*this;
            return it;
        }
    };

    ScenePages() = default;

    ScenePages(std::initializer_list<T> items) {
        for (const auto& item : items) {
            push_back(item);
        }
    }

    ScenePages(const ScenePages&)            = default;
    ScenePages& operator=(const ScenePages&) = default;

    ScenePages(ScenePages&& source) noexcept
        : pages_(std::move(source.pages_)), size_(std::exchange(source.size_, 0)) {
    }

    ScenePages& operator=(ScenePages&& source) noexcept {
        if (this != &source) {
            pages_ = std::move(source.pages_);
            size_  = std::exchange(source.size_, 0);
        }
        return *this;
    }

    [[nodiscard]] Cursor begin() const {
        return {this, 0};
    }

    [[nodiscard]] Cursor end() const {
        return {this, size_};
    }

    [[nodiscard]] bool empty() const {
        return !size_;
    }

    [[nodiscard]] std::size_t size() const {
        return size_;
    }

    const T& operator[](std::size_t i) const {
        return (*pages_[i / kSize])[i % kSize];
    }

    T& operator[](std::size_t i) {
        return Write(i)[i % kSize];
    }

    const T& at(std::size_t i) const {
        return pages_.at(i / kSize)->at(i % kSize);
    }

    T& at(std::size_t i) {
        if (i >= size_) {
            throw std::out_of_range("Scene row");
        }
        return (*this)[i];
    }

    const T& front() const {
        return (*this)[0];
    }

    T& front() {
        return (*this)[0];
    }

    const T& back() const {
        return (*this)[size_ - 1];
    }

    T& back() {
        return (*this)[size_ - 1];
    }

    void reserve(std::size_t count) {
        pages_.reserve((count + kSize - 1) / kSize);
    }

    void clear() {
        pages_.clear();
        size_ = 0;
    }

    T& emplace_back(T item = {}) {
        if (size_ % kSize == 0) {
            auto page = std::make_shared<Page>();
            page->reserve(kSize);
            pages_.push_back(std::move(page));
        }
        auto& added = Write(size_).emplace_back(std::move(item));
        ++size_;
        return added;
    }

    void push_back(T item) {
        emplace_back(std::move(item));
    }

    void pop_back() {
        resize(size_ - 1);
    }

    void resize(std::size_t count) {
        if (count < size_) {
            pages_.resize((count + kSize - 1) / kSize);
            if (count % kSize) {
                Write(count - 1).resize(count % kSize);
            }
            size_ = count;
        }
        while (size_ < count) {
            emplace_back();
        }
    }

    /** @brief Skip identical pages and visit just the changed rows in the common prefix. */
    template <class F>
    bool VisitChanges(const ScenePages& next, F visit) const {
        const auto end = std::min(size_, next.size_);
        for (std::size_t start = 0; start < end; start += kSize) {
            if (pages_[start / kSize] == next.pages_[start / kSize]) {
                continue;
            }
            for (auto i = start; i < std::min(start + kSize, end); ++i) {
                const auto& a = (*this)[i];
                const auto& b = next[i];
                if (a != b && !visit(i, a, b)) {
                    return false;
                }
            }
        }
        return true;
    }

    bool operator==(const ScenePages& next) const {
        return size_ == next.size_ &&
               VisitChanges(next, [](auto, const T&, const T&) { return false; });
    }
};
}
#endif
