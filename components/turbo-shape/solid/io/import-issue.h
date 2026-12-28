/**
 * @file import-issue.h
 * @brief Preserves the part and occurrence data of one import diagnostic.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_IMPORT_ISSUE_H
#define TS_SOLID_IO_IMPORT_ISSUE_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Identifies the affected stage or the kind of repair.
 */
enum class ImportIssueKind {
    /**
     * @brief The part is absent from the imported design.
     */
    NOT_IMPORTED,
    /**
     * @brief Neither the boundary nor its individual faces could be accepted.
     */
    REFUSED,
    /**
     * @brief Only separate surfaces were retained.
     */
    IMPORTED_AS_SURFACES,
    /**
     * @brief One face could not be made.
     */
    FACE_LEFT_OUT,
    /**
     * @brief The shell has open boundaries.
     */
    OPEN_BODY,
    /**
     * @brief Some faces could not be tessellated.
     */
    FACES_NOT_SHOWN,
    /**
     * @brief The solid failed or could not complete validation.
     */
    NEEDS_REPAIR,
    /**
     * @brief The importer repaired a boundary.
     */
    REPAIRED,
    /**
     * @brief The whole document is affected.
     */
    FILE
};

/**
 * @brief Describes a diagnostic once, with the locations of the affected part.
 */
struct ImportIssue {
    /**
     * @brief Category of the diagnostic.
     */
    ImportIssueKind kind_ = ImportIssueKind::FILE;

    /**
     * @brief Original STEP entity number, if the source retained it.
     */
    std::optional<std::uint64_t> item_;

    /**
     * @brief Source product name, or empty for an unnamed part.
     */
    std::string part_;

    /**
     * @brief Product names from the assembly root to each affected occurrence.
     */
    std::vector<std::vector<std::string>> paths_;

    /**
     * @brief Number of omitted or invisible faces.
     */
    std::size_t faces_ = 0;

    /**
     * @brief Number of affected occurrences.
     */
    std::size_t times_ = 1;

    /**
     * @brief Explanation suitable for the diagnostic log.
     */
    std::string detail_;
};

}

#endif
