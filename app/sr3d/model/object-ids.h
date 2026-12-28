/**
 * @file object-ids.h
 * @brief Ordered, copy-on-write selection shared by view, document and undo snapshots.
 */
#ifndef APP_SR3D_MODEL_OBJECT_IDS_H
#define APP_SR3D_MODEL_OBJECT_IDS_H

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <set>
#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief Store one compact sorted sequence per distinct selection.
 * @details Iterators are read-only and valid until the owning value changes.
 * Mutation detaches shared storage before exposing an update.
 */
class ObjectIds final {
public:

    /**
     * @brief Construct an empty selection without allocating.
     */
    ObjectIds() = default;

    /**
     * @brief Normalize ids supplied by individual tools.
     * @param ids Document indices in any order.
     */
    ObjectIds(std::initializer_list<int> ids) : ObjectIds(std::vector<int>(ids)) {
    }

    /**
     * @brief Import ordered scene tree and deletion batches.
     * @param ids Unique sorted object indices.
     */
    ObjectIds(const std::set<int>& ids) : ObjectIds(std::vector<int>(ids.begin(), ids.end())) {
    }

    /**
     * @brief Take ownership of a completed pick or selection operation.
     * @param ids Unsorted or already sorted document indices.
     */
    explicit ObjectIds(std::vector<int>&& ids) {
        if (!ids.empty()) {
            if (!std::is_sorted(ids.begin(), ids.end())) {
                std::sort(ids.begin(), ids.end());
            }
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            data_ = std::make_shared<std::vector<int>>(std::move(ids));
        }
    }

    /**
     * @brief Read the number of selected roots.
     * @return Distinct index count.
     */
    [[nodiscard]] std::size_t size() const noexcept {
        return data_ ? data_->size() : 0;
    }

    /**
     * @brief Check for an empty document selection.
     * @return True when no root is selected.
     */
    [[nodiscard]] bool empty() const noexcept {
        return !size();
    }

    /**
     * @brief Iterate from the lowest document slot.
     * @return First element, or end for an empty set.
     */
    [[nodiscard]] auto begin() const noexcept {
        return Values().begin();
    }

    /**
     * @brief Bound an ordered selection scan.
     * @return Past-the-end iterator.
     */
    [[nodiscard]] auto end() const noexcept {
        return Values().end();
    }

    /**
     * @brief Check the highest index before a removal.
     * @return Reverse iterator into immutable storage.
     */
    [[nodiscard]] auto rbegin() const noexcept {
        return Values().rbegin();
    }

    /**
     * @brief Test membership without touching other document state.
     * @param id Document slot.
     * @return Whether this slot is selected.
     */
    [[nodiscard]] bool contains(int id) const noexcept {
        return std::binary_search(begin(), end(), id);
    }

    /**
     * @brief Compare snapshots by identity before comparing independent results.
     * @param other Another ordered selection.
     * @return True for identical memberships.
     */
    [[nodiscard]] bool operator==(const ObjectIds& other) const noexcept {
        return data_ == other.data_ || Values() == other.Values();
    }

    /**
     * @brief Release this snapshot without modifying any history entry.
     */
    void clear() noexcept {
        data_.reset();
    }

    /**
     * @brief Add an individual slot, normally while reading a project in order.
     * @param id Document slot.
     */
    void insert(int id) {
        if (empty() || id > Values().back()) {
            Write().push_back(id);
            return;
        }
        const auto at = std::lower_bound(begin(), end(), id);
        if (*at != id) {
            const auto offset = at - begin();
            auto&      values = Write();
            values.insert(values.begin() + offset, id);
        }
    }

    /**
     * @brief Drop an individual slot after a visibility or locking change.
     * @param id Document slot.
     */
    void erase(int id) {
        const auto at = std::lower_bound(begin(), end(), id);
        if (at != end() && *at == id) {
            const auto offset = at - begin();
            auto&      values = Write();
            values.erase(values.begin() + offset);
        }
    }

private:

    /**
     * @brief Return a valid read range even for moved-from selections.
     * @return Storage borrowed until the next mutation.
     */
    [[nodiscard]] const std::vector<int>& Values() const noexcept {
        static const std::vector<int> kEmpty;
        return data_ ? *data_ : kEmpty;
    }

    /**
     * @brief Copy the sequence only for an actual edit of a shared selection.
     * @return Private writable storage for this operation.
     */
    std::vector<int>& Write() {
        if (!data_ || data_.use_count() > 1) {
            data_ = std::make_shared<std::vector<int>>(Values());
        }
        return *data_;
    }

    /**
     * @brief Shared ids retain no object, geometry or scene handles.
     */
    std::shared_ptr<std::vector<int>> data_;
};
}
#endif
