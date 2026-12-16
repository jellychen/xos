/**
 * @file branch-rules.h
 * @brief Last-writer decisions from the destination revision's immutable rules.
 */

#ifndef STRATA_FS_BRANCH_RULES_H
#define STRATA_FS_BRANCH_RULES_H

#include "engine.h"

namespace XOS::Strata::Detail {

/**
 * @brief Resolve destination /.lww and its includes with a sixteen-file bound.
 * @param engine Locked volume.
 * @param revision Destination version.
 * @param rules Receives rules in descending precedence.
 */
void LoadMergeRules(Engine& engine, Number revision, std::vector<std::string>& rules);

/**
 * @brief Check an absolute path and its ancestors against the most recent matching rule.
 * @param rules Parsed rules, highest priority first.
 * @param path Canonical absolute path.
 * @return True if the two versions should be selected by modification time.
 */
[[nodiscard]] bool LastWriter(const std::vector<std::string>& rules, View path);

/**
 * @brief Read the entry's modification time, falling back to the nearest surviving parent.
 * @param engine Locked volume.
 * @param path Canonical absolute path.
 * @param revision Retained snapshot.
 * @return Modification time in microseconds.
 */
[[nodiscard]] Number MergeTime(Engine& engine, const std::string& path, Number revision);

}

#endif
