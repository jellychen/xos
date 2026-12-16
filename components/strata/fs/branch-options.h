/**
 * @file branch-options.h
 * @brief Public workspace branch metadata and operation parameters.
 */

#ifndef STRATA_FS_BRANCH_OPTIONS_H
#define STRATA_FS_BRANCH_OPTIONS_H

#include "branch-choice.h"
#include "branch.h"

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Strata {

/**
 * @brief Optional conditions and merge policy. Zero ids omit a condition.
 */
struct BranchOptions {
    /**
     * @brief Expected destination version or node, and optional source commit for publication.
     */
    std::int64_t expected_ = 0, at_ = 0;

    /**
     * @brief Optional source version or node checked before merging or publishing.
     */
    std::int64_t expected_source_ = 0;

    /**
     * @brief Explicitly allow publication over a diverged main. A supplied expected id still wins.
     */
    bool force_ = false;

    /**
     * @brief Optional new merge destination and commit message.
     */
    std::string into_, message_;

    /**
     * @brief Each group lists absolute subtree roots resolved together by latest change time.
     * The first matching group wins. Unlisted paths use ordinary three-way merging.
     */
    std::vector<std::vector<std::string>> units_;

    /**
     * @brief Force all files or just selected absolute paths to use whole-file conflict handling.
     */
    bool                     binary_ = false;
    std::vector<std::string> binary_paths_;

    /**
     * @brief Exact-path decisions, preferably paired with both expected heads.
     */
    std::vector<BranchChoice> choices_;

    /**
     * @brief Exact graph identities. A later publication of the same file version is distinct.
     */
    std::int64_t expected_node_ = 0, expected_source_node_ = 0;

    /**
     * @brief Bind a merge or publication to both observed references.
     * @param destination Observed target, main for a publication.
     * @param source Observed branch providing changes.
     * @return Strict conditions checked together under the workspace lock. A missing
     *         node makes the operation fail with INVALID_ARGUMENT instead of disabling a guard.
     */
    [[nodiscard]] static BranchOptions AtHeads(const Branch& destination, const Branch& source) {
        BranchOptions options;
        options.expected_node_        = destination.node_ > 0 ? destination.node_ : -1;
        options.expected_source_node_ = source.node_ > 0 ? source.node_ : -1;
        return options;
    }
};

}

#endif
