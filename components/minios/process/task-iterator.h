/**
 * @file task-iterator.h
 * @brief Sequential access to noncontiguous scheduler records.
 */

#ifndef MINIOS_PROCESS_TASK_ITERATOR_H
#define MINIOS_PROCESS_TASK_ITERATOR_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Iterates the exposed prefix without assuming contiguous records.
 */
template <typename Table, typename Task>
class TaskIterator {
public:

    /**
     * @brief Creates a cursor into a borrowed scheduler table.
     * @param table Table that must outlive this cursor.
     * @param index Slot number or the end position.
     */
    TaskIterator(Table& table, unsigned index) noexcept : table_(table), index_(index) {
    }

    /**
     * @brief Borrows the current exposed record.
     * @return Mutable task at a non-end position.
     */
    Task& operator*() const noexcept {
        return table_[index_];
    }

    /**
     * @brief Moves to the next slot.
     * @return This cursor after advancement.
     */
    TaskIterator& operator++() noexcept {
        ++index_;
        return *this;
    }

    /**
     * @brief Compares positions in the same table.
     * @param other Cursor into the same table.
     * @return True for different slot numbers.
     */
    bool operator!=(const TaskIterator& other) const noexcept {
        return index_ != other.index_;
    }

private:

    /**
     * @brief Table retaining ownership of all task records.
     */
    Table& table_;

    /**
     * @brief Zero-based position, including the end sentinel.
     */
    unsigned index_;
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_TASK_ITERATOR_H
