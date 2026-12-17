/**
 * @file course-histories.h
 * @brief Course histories for polygon soup.
 */

#ifndef TS_SOUP_PICKER_COURSE_COURSE_HISTORIES_H
#define TS_SOUP_PICKER_COURSE_COURSE_HISTORIES_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "container.h"

namespace XOS::TS {

/**
 * @brief Soup picker course histories for polygon soup.
 */
class SoupPickerCourseHistories final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup picker course histories from the supplied parameters.
     * @param container Shared soup picker container handle.
     * @param maxRecords Max records.
     */
    SoupPickerCourseHistories(
        std::shared_ptr<SoupPickerContainer> container,
        uint32_t                             maxRecords = 32);

    /**
     * @brief Recorder for polygon soup.
     */
    struct Recorder {
        /**
         * @brief Newly selected indices.
         */
        std::vector<int> added_;

        /**
         * @brief Indices removed from the selection.
         */
        std::vector<int> deleted_;
    };

    /**
     * @brief Reports the number of max records.
     * @return Number of max records in the active range.
     */
    size_t MaxRecordsCount() const;

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Creates a new recoder.
     * @return Borrowed pointer to the new recoder, valid while its owner retains the storage.
     */
    Recorder* NewRecoder();

    /**
     * @brief Checks whether the operation can undo.
     * @return True if the requested undo is allowed.
     */
    bool CanUndo() const;

    /**
     * @brief Checks whether the operation can redo.
     * @return True if the requested redo is allowed.
     */
    bool CanRedo() const;

    /**
     * @brief Retrieves the undo of the soup picker course histories.
     * @return True if the requested operation succeeds.
     */
    bool Undo();

    /**
     * @brief Retrieves the redo of the soup picker course histories.
     * @return True if the requested operation succeeds.
     */
    bool Redo();

private:

    /**
     * @brief Recorders in storage order.
     */
    std::vector<Recorder> recorders_;

    /**
     * @brief Maximum records.
     */
    uint32_t max_records_ = 32;

    /**
     * @brief Number of current records entries.
     */
    uint32_t current_records_count_ = 0;

    /**
     * @brief Shared ownership of the picker container.
     */
    std::shared_ptr<SoupPickerContainer> picker_container_;
};

}

#endif
