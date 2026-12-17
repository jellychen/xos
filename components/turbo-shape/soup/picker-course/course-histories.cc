/**
 * @file course-histories.cc
 * @brief Course histories for polygon soup.
 */

#include "course-histories.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup picker course histories from the supplied parameters.
 * @param container Shared soup picker container handle.
 * @param maxRecords Max records.
 * @throws std::invalid_argument Container is empty.
 */
SoupPickerCourseHistories::SoupPickerCourseHistories(
    std::shared_ptr<SoupPickerContainer> container,
    uint32_t                             maxRecords) {
    picker_container_ = std::move(container);
    max_records_      = std::max(1u, maxRecords);
    if (!picker_container_) {
        throw std::invalid_argument("container is empty");
    }
}

/**
 * @brief Reports the number of max records.
 * @return Number of max records in the active range.
 */
size_t SoupPickerCourseHistories::MaxRecordsCount() const {
    return max_records_;
}

/**
 * @brief Restores the initial state.
 */
void SoupPickerCourseHistories::Reset() {
    recorders_.clear();
    current_records_count_ = 0;
}

/**
 * @brief Creates a new recoder.
 * @return Borrowed pointer to the new recoder, valid while its owner retains the storage.
 */
SoupPickerCourseHistories::Recorder* SoupPickerCourseHistories::NewRecoder() {
    assert(current_records_count_ <= recorders_.size());
    if (current_records_count_ < recorders_.size()) {
        recorders_.resize(current_records_count_);
    }

    recorders_.emplace_back();

    if (recorders_.size() > max_records_) {
        recorders_.erase(recorders_.begin());
    }

    current_records_count_ = recorders_.size();

    return &recorders_.back();
}

/**
 * @brief Checks whether the operation can undo.
 * @return True if the requested undo is allowed.
 */
bool SoupPickerCourseHistories::CanUndo() const {
    assert(current_records_count_ <= recorders_.size());
    return current_records_count_ > 0;
}

/**
 * @brief Checks whether the operation can redo.
 * @return True if the requested redo is allowed.
 */
bool SoupPickerCourseHistories::CanRedo() const {
    assert(current_records_count_ <= recorders_.size());
    return recorders_.size() > current_records_count_;
}

/**
 * @brief Retrieves the undo of the soup picker course histories.
 * @return True if the requested operation succeeds.
 */
bool SoupPickerCourseHistories::Undo() {
    assert(current_records_count_ <= recorders_.size());
    assert(picker_container_);
    if (current_records_count_ == 0) {
        return false;
    }

    const auto& records = recorders_[current_records_count_ - 1];
    for (const auto& i : records.added_) {
        picker_container_->SetEdgeSelected(i, false);
    }

    for (const auto& i : records.deleted_) {
        picker_container_->SetEdgeSelected(i, true);
    }

    current_records_count_--;

    return true;
}

/**
 * @brief Retrieves the redo of the soup picker course histories.
 * @return True if the requested operation succeeds.
 */
bool SoupPickerCourseHistories::Redo() {
    assert(current_records_count_ <= recorders_.size());
    assert(picker_container_);
    if (current_records_count_ == recorders_.size()) {
        return false;
    }

    const auto& records = recorders_[current_records_count_];
    for (const auto& i : records.added_) {
        picker_container_->SetEdgeSelected(i, true);
    }

    for (const auto& i : records.deleted_) {
        picker_container_->SetEdgeSelected(i, false);
    }

    current_records_count_++;

    return true;
}

}
