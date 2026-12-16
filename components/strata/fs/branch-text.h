/**
 * @file branch-text.h
 * @brief Bounded content classification and line reconciliation for workspace merges.
 */

#ifndef STRATA_FS_BRANCH_TEXT_H
#define STRATA_FS_BRANCH_TEXT_H

#include "engine.h"

namespace XOS::Strata::Detail {

/**
 * @brief Read a regular file as bounded UTF-8 without NUL bytes, independent of its name.
 * @param engine Locked reader.
 * @param path Absolute file name.
 * @param info File revision to read.
 * @param out Receives the unmodified bytes on success.
 * @return False for non-text, protected files, missing entries or read errors.
 */
[[nodiscard]] bool
ReadMergeText(Engine& engine, const std::string& path, const Version& info, std::string& out);

/**
 * @brief Resolve two edits separated by unchanged lines in both descendants.
 * @param base Common ancestor, empty for two additions.
 * @param left Destination bytes.
 * @param right Source bytes.
 * @param merged Receives the complete merged contents on success.
 * @return False for overlapping edits with different results.
 */
[[nodiscard]] bool MergeLines(View base, View left, View right, std::string& merged);

}

#endif
