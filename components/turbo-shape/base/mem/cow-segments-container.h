/**
 * @file cow-segments-container.h
 * @brief Paged property storage for sparse edits and cheap mesh history.
 */

#ifndef TS_BASE_MEM_COW_SEGMENTS_CONTAINER_H
#define TS_BASE_MEM_COW_SEGMENTS_CONTAINER_H

#include "base/containers/fixed-capacity-array.h"
#include "cow-shared-ptr.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace XOS::TS::Base::Storage {

/**
 * @brief Copies share the page directory and start without a borrowed read table.
 * @details Use Ref for observation. A mutable reference is valid until the next structural
 * edit or snapshot. Independent writers must operate on separate container instances.
 */
template <class T, std::size_t CellSize = 1024>
class CowSegmentsContainer final {
    static_assert(CellSize > 0 && CellSize <= std::numeric_limits<unsigned int>::max());
    using Cell = Base::FixedCapacityArray<T, CellSize>;
    using Page = CowSharedPtr<Cell>;
    /**
     * @brief Maximum number of page handles copied on a single block detachment.
     */
    static constexpr std::size_t block_size_ = 16;

    using Block     = std::array<Page, block_size_>;
    using Directory = std::vector<std::shared_ptr<Block>>;

public:

    using reference       = T&;
    using const_reference = const T&;

    /**
     * @brief Initializes the COW segments container with its default state.
     */
    CowSegmentsContainer() = default;

    /**
     * @brief Constructs the COW segments container from an existing instance.
     * @param other Instance to copy or compare.
     */
    CowSegmentsContainer(const CowSegmentsContainer& other) noexcept
        : pages_(other.pages_), single_(other.single_), size_(other.size_) {
    }

    /**
     * @brief Transfers the COW segments container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    CowSegmentsContainer(CowSegmentsContainer&& other) noexcept
        : pages_(std::move(other.pages_)),
          single_(std::move(other.single_)),
          read_table_(std::move(other.read_table_)),
          size_(std::exchange(other.size_, 0)) {
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    CowSegmentsContainer& operator=(CowSegmentsContainer other) noexcept {
        pages_.swap(other.pages_);
        std::swap(single_, other.single_);
        read_table_.swap(other.read_table_);
        std::swap(size_, other.size_);
        return *this;
    }

    /**
     * @brief Checks version identity without scanning individual pages or comparing values.
     * @param other Retained snapshot whose first write would detach its directory.
     * @return True while both containers still share the same logical range and directory.
     */
    [[nodiscard]] bool SharesStorageWith(const CowSegmentsContainer& other) const noexcept {
        return size_ == other.size_ && pages_ == other.pages_ &&
               single_.value_ == other.single_.value_;
    }

    /**
     * @brief Observes the directory without retaining pages or forcing copy-on-write.
     * @return Weak identity for recognizing replacement by a caller-owned branch.
     */
    [[nodiscard]] std::weak_ptr<const void> ObserveStorage() const noexcept {
        if (pages_) {
            return pages_;
        }
        return single_.value_;
    }

    /**
     * @brief Compares a saved directory identity without pinning pages or incrementing counts.
     * @param observed Weak identity acquired from ObserveStorage.
     * @return True when both handles refer to the same control block.
     */
    [[nodiscard]] bool OwnsStorage(const std::weak_ptr<const void>& observed) const noexcept {
        if (pages_) {
            return !pages_.owner_before(observed) && !observed.owner_before(pages_);
        }
        return !single_.value_.owner_before(observed) && !observed.owner_before(single_.value_);
    }

    /**
     * @brief Borrows the backing address without acquiring writable ownership.
     * @param page Zero-based storage page.
     * @return Borrowed pointer invalidated by release or replacement of its backing storage.
     */
    [[nodiscard]] const T* UnsafePtr(std::size_t page) const {
        if (page >= CountOfCells()) {
            throw std::out_of_range("Property page outside initialized directory");
        }
        return ReadPage(page).UnsafePtr()->UnsafePtr();
    }

    /**
     * @brief Checks whether the COW segments container contains no elements.
     * @return True when the active range is empty.
     */
    [[nodiscard]] bool empty() const noexcept {
        return size_ == 0;
    }

    /**
     * @brief Reports the size of the COW segments container.
     * @return Current number of elements.
     */
    [[nodiscard]] std::size_t size() const noexcept {
        return size_;
    }

    /**
     * @brief Retrieves the count of cells of the COW segments container.
     * @return Number of allocated pages.
     */
    [[nodiscard]] std::size_t CountOfCells() const noexcept {
        return PageCount(size_);
    }

    /**
     * @brief Reports the number of elements that fit without reallocation.
     * @return Maximum number of elements before another allocation is needed.
     */
    [[nodiscard]] std::size_t capacity() const noexcept {
        return CountOfCells() * CellSize;
    }

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param count Number of entries to process.
     */
    void reserve(std::size_t count) {
        if (count <= CellSize) {
            return;
        }
        const auto requested = BlockCount(PageCount(count));
        if (requested && (!pages_ || requested > pages_->capacity())) {
            WritableDirectory().reserve(requested);
        }
    }

    /**
     * @brief Requests release of unused capacity.
     */
    void shrink_to_fit() {
        if (pages_ && pages_->capacity() != pages_->size()) {
            WritableDirectory().shrink_to_fit();
        }
        read_table_.shrink_to_fit();
    }

    /**
     * @brief Removes the stored contents of the COW segments container.
     */
    void clear() noexcept {
        pages_.reset();
        single_.Reset();
        read_table_.clear();
        size_ = 0;
    }

    /**
     * @brief Changes the number of stored elements.
     * @param count Number of entries to process.
     */
    void resize(std::size_t count) {
        resize(count, T{});
    }

    /**
     * @brief Changes the number of stored elements.
     * @param count Number of entries to process.
     * @param value Value to store or compare.
     */
    void resize(std::size_t count, const T& value) {
        if (count == size_) {
            return;
        }
        ReleaseAccessAccelerator();
        const auto target = PageCount(count);
        if (count < size_) {
            if (count % CellSize) {
                Write(target - 1).Resize(count % CellSize);
            }
            if (!target) {
                clear();
                return;
            }
            if (target == 1 && pages_) {
                single_ = ReadPage(0);
                pages_.reset();
            } else if (target != CountOfCells()) {
                /*
                 * A shared last block may outlive this edit. Release discarded
                 * handles only from the truncated version.
                 */
                if (const auto keep = target % block_size_) {
                    auto& tail = WritableBlock((target - 1) / block_size_);
                    for (std::size_t i = keep; i < block_size_; ++i) {
                        tail[i].Reset();
                    }
                }
                WritableDirectory().resize(BlockCount(target));
            }
            size_ = count;
            return;
        }

        /*
         * Publish a new page only after constructing its values. A failed allocation
         * leaves the initialized prefix and the logical size consistent.
         */
        reserve(count);
        if (const auto used = size_ % CellSize) {
            auto extra = std::min(count - size_, CellSize - used);
            Write(CountOfCells() - 1).Resize(used + extra, value);
            size_ += extra;
        }

        while (size_ < count) {
            auto page  = Page::MakeDefault();
            auto extra = std::min(count - size_, CellSize);
            page->Resize(extra, value);
            AppendPage(std::move(page));
            size_ += extra;
        }
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     * @param value Value to store or compare.
     */
    void push_back(const T& value = T()) {
        if (size_ % CellSize == 0) {
            auto page = Page::MakeDefault();
            page->push_back(value);
            AppendPage(std::move(page));
            ReleaseAccessAccelerator();
        } else {
            Write(CountOfCells() - 1).push_back(value);
        }
        ++size_;
    }

    /**
     * @brief Borrows an element without requesting mutable storage.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    [[nodiscard]] const T& Ref(std::size_t index) const {
        Check(index);
        const auto page = index / CellSize;
        const T*   data =
            read_table_.empty() ? ReadPage(page).UnsafePtr()->UnsafePtr() : read_table_[page];
        return data[index % CellSize];
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    [[nodiscard]] const T& at(std::size_t index) const {
        return Ref(index);
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    [[nodiscard, gnu::always_inline]] T& at(std::size_t index) {
        Check(index);
        return Write(index / CellSize)[index % CellSize];
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    [[nodiscard]] const T& operator[](std::size_t index) const {
        return Ref(index);
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    [[nodiscard]] T& operator[](std::size_t index) {
        return at(index);
    }

    /**
     * @brief Acquires a writable reference to the selected entry.
     * @param index Zero-based element index.
     * @return Reference to the updated value.
     */
    [[nodiscard]] T& operator()(std::size_t index, bool = false) {
        return at(index);
    }

    /**
     * @brief Detaches the affected page before exposing a writable element.
     * @param index Zero-based element index.
     */
    void NotifyValueWillChanged(std::size_t index) {
        Check(index);
        Write(index / CellSize);
    }

    /**
     * @brief Skips unchanged assignments and detaches shared storage only when the value changes.
     * @param index Zero-based element index.
     * @param value Value to store or compare.
     */
    void Set(std::size_t index, const T& value) {
        if (Ref(index) != value) {
            at(index) = value;
        }
    }

    /**
     * @brief Exchanges the requested elements or storage.
     * @param first First element or initial index.
     * @param second Second element or index.
     */
    void swap(std::size_t first, std::size_t second) {
        if (Ref(first) != Ref(second)) {
            std::swap(at(first), at(second));
        }
    }

    /**
     * @brief Appends each initialized page to the output in increasing index order.
     * @param output Destination for computed values.
     */
    void CloneTo(std::vector<T>& output) const {
        output.reserve(output.size() + size_);
        for (std::size_t i = 0; i < CountOfCells(); ++i) {
            const auto& page  = ReadPage(i);
            const auto* first = page->UnsafePtr();
            output.insert(output.end(), first, first + page->Size());
        }
    }

    /**
     * @brief Creates an accessor that retains the logical slot across page detachment.
     * @param index Zero-based element index.
     * @return Non-owning accessor valid only while the container and index remain valid.
     */
    [[nodiscard]] CowIndexedAccessor<CowSegmentsContainer, T> Access(std::size_t index) {
        Check(index);
        return {this, index};
    }

    /**
     * @brief Detaches the writable state from any existing snapshots.
     */
    void MakeIndependent() {
        for (std::size_t i = 0; i < CountOfCells(); ++i) {
            Write(i);
        }
    }

    /**
     * @brief Borrows a page table until resize, page growth, assignment or release.
     * @return Table owned by this instance, or null for an empty range.
     */
    const T** BuildAccessAccelerator() {
        read_table_.resize(CountOfCells());
        for (std::size_t i = 0; i < CountOfCells(); ++i) {
            read_table_[i] = UnsafePtr(i);
        }

        return read_table_.empty() ? nullptr : read_table_.data();
    }

    /**
     * @brief Detach a batch of pages before parallel edits to disjoint slots.
     * @param selected Byte per initialized page, nonzero for writable pages.
     * @param output Writable page bases, null for unselected pages. Pointers expire
     * on the next snapshot, resize, assignment or other structural change.
     * @param schedule Synchronous for-each invoking body once per directory block.
     * @details The caller holds exclusive access to this version. Previous versions
     * can still be read. Separate the root first, then give each worker exclusive
     * access to a whole block and the corresponding range of the read table.
     */
    template <class Schedule>
    void PrepareWritePages(
        std::span<const std::uint8_t> selected,
        std::span<T*>                 output,
        const Schedule&               schedule) {
        const std::size_t count = CountOfCells();
        if (selected.size() != count || output.size() != count) {
            throw std::invalid_argument("Invalid writable page selection");
        }
        if (!count) {
            return;
        }
        auto& directory = WritableDirectory();
        schedule(BlockCount(count), [&](std::size_t index) {
            const auto first = index * block_size_;
            const auto end   = std::min(first + block_size_, count);
            auto&      block = directory[index];
            for (auto page = first; page < end; ++page) {
                if (!selected[page]) {
                    output[page] = nullptr;
                    continue;
                }
                if (block.use_count() != 1) {
                    block = std::make_shared<Block>(*block);
                }
                auto& slot     = (*block)[page - first];
                auto* writable = slot.Get(true);
                auto* data     = &(*writable)[0];
                if (!read_table_.empty()) {
                    read_table_[page] = data;
                }
                output[page] = data;
            }
        });
    }

    /**
     * @brief Drops cached page pointers without disturbing any property values.
     */
    void ReleaseAccessAccelerator() noexcept {
        read_table_.clear();
    }

private:

    /**
     * @brief Computes the number of storage pages for a logical size.
     * @param count Number of entries to process.
     * @return Number of pages required for the specified element count.
     */
    static constexpr std::size_t PageCount(std::size_t count) noexcept {
        return count / CellSize + (count % CellSize != 0);
    }

    /**
     * @brief Rejects access outside the initialized range.
     * @param index Zero-based element index.
     * @throws std::out_of_range Property index outside initialized pages.
     */
    void Check(std::size_t index) const {
        if (index >= size_) {
            throw std::out_of_range("Property index outside initialized pages");
        }
    }

    /**
     * @brief Separates the page handles on the first structural change or data write.
     * @return This column's exclusive directory. The pages can still be shared.
     * @details Readers never call a mutable page accessor. A shared directory may own the
     * only handle to a page even when many snapshots indirectly reference that page.
     */
    Directory& WritableDirectory() {
        if (!pages_) {
            auto directory = std::make_shared<Directory>();
            if (single_) {
                auto block  = std::make_shared<Block>();
                (*block)[0] = single_;
                directory->push_back(std::move(block));
                single_.Reset();
            }
            pages_ = std::move(directory);
        } else if (pages_.use_count() != 1) {
            pages_ = std::make_shared<Directory>(*pages_);
        }

        return *pages_;
    }

    /**
     * @brief Rounds a page count up without risking overflow on long attribute columns.
     * @param pages Number of initialized or reserved pages.
     * @return Required number of second-level blocks.
     */
    static constexpr std::size_t BlockCount(std::size_t pages) noexcept {
        return pages / block_size_ + (pages % block_size_ != 0);
    }

    /**
     * @brief Reads a page handle without changing ownership on the hot traversal path.
     * @param index Initialized page index.
     * @return Page handle borrowed until the next structural change.
     */
    [[nodiscard]] const Page& ReadPage(std::size_t index) const noexcept {
        return pages_ ? (*(*pages_)[index / block_size_])[index % block_size_] : single_;
    }

    /**
     * @brief Separates just the block containing the write after detaching the root.
     * @param index Existing block index in the directory.
     * @return Exclusive block with individually shared page handles.
     */
    Block& WritableBlock(std::size_t index) {
        auto& block = WritableDirectory()[index];
        if (block.use_count() != 1) {
            block = std::make_shared<Block>(*block);
        }
        return *block;
    }

    /**
     * @brief Extends the initialized prefix without copying unrelated page handles.
     * @param page Initialized page ready for publication.
     */
    void AppendPage(Page page) {
        const auto index = CountOfCells();
        if (!index && !pages_) {
            single_ = std::move(page);
            return;
        }
        if (index % block_size_) {
            WritableBlock(index / block_size_)[index % block_size_] = std::move(page);
            return;
        }

        auto block  = std::make_shared<Block>();
        (*block)[0] = std::move(page);
        WritableDirectory().push_back(std::move(block));
    }

    /**
     * @brief Detaches a shared page and refreshes its cached read pointer before mutation.
     * @param page Zero-based storage page.
     * @return Writable page owned by this container.
     */
    [[gnu::always_inline]] Cell& Write(std::size_t page) {
        /*
         * A sole page handle can still belong to a shared block or root.
         * Keep all three ownership tests on every write, including repeated
         * updates to the same point across externally created snapshots.
         */
        if (!pages_) {
            if (single_.Independent()) {
                return *single_.Get(false);
            }
            return DetachPage(page);
        }
        auto& block = (*pages_)[page / block_size_];
        auto& slot  = (*block)[page % block_size_];
        if (pages_.use_count() == 1 && block.use_count() == 1 && slot.Independent()) [[likely]] {
            return *slot.Get(false);
        }
        return DetachPage(page);
    }

    /**
     * @brief Separates shared storage and updates any borrowed read table.
     * @param page Initialized page index.
     * @return Page owned exclusively by this container.
     */
    [[gnu::noinline]] Cell& DetachPage(std::size_t page) {
        auto& slot = pages_ ? WritableBlock(page / block_size_)[page % block_size_] : single_;
        if (!slot.Independent()) {
            slot.MakeIndependent();
            if (!read_table_.empty()) {
                read_table_[page] = slot.Ref().UnsafePtr();
            }
        }

        return *slot.Get(false);
    }

    /**
     * @brief Directory for multiple pages or an explicit reservation beyond one
     * page.
     */
    std::shared_ptr<Directory> pages_;

    /**
     * @brief Sole page of a short column. Promotion shares this handle with the
     * new block.
     * @details At most one of the directory and direct handle owns any storage.
     */
    Page single_;

    /**
     * @brief Optional page addresses used by repeated read-only queries.
     */
    std::vector<const T*> read_table_;

    /**
     * @brief Number of active elements.
     */
    std::size_t size_ = 0;
};
}

#endif
