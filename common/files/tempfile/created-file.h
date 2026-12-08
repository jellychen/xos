/**
 * @file created-file.h
 * @brief Holds the file handle and persistent name returned by MkSTemp().
 */

#ifndef COMMON_FILES_TEMPFILE_CREATED_FILE_H
#define COMMON_FILES_TEMPFILE_CREATED_FILE_H

#include "../file.h"

namespace XOS::Common::TempFile {

/**
 * @brief Exclusively created temporary file with a name the caller must remove.
 */
struct CreatedFile {
    /**
     * @brief Owned read-write file and its absolute path.
     */
    File file_;

    /**
     * @brief Absolute name of the created file, which the caller is responsible for deleting.
     */
    std::filesystem::path path_;
};

}  // namespace XOS::Common::TempFile

#endif  // COMMON_FILES_TEMPFILE_CREATED_FILE_H
