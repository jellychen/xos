/**
 * @file branch-moves.h
 * @brief Match changed names by birth revision while comparing immutable branch heads.
 */

#ifndef STRATA_FS_BRANCH_MOVES_H
#define STRATA_FS_BRANCH_MOVES_H

#include "engine.h"

#include <array>
#include <map>

namespace XOS::Strata::Detail {

/**
 * @brief Physical paths at the common ancestor, destination and source, in that order.
 */
using MergeNames = std::array<std::string, 3>;

/**
 * @brief Temporary name translations for one three-way merge under the engine lock.
 */
class MergeMoves {
public:

    /**
     * @brief A replacement directory can disconnect a descendant from its old parent.
     */
    enum class Binding {
        /**
         * @brief Apply ordinary three-way reconciliation.
         */
        NORMAL,

        /**
         * @brief Preserve the destination binding, including its absence.
         */
        KEEP,

        /**
         * @brief Drop a descendant that would be left without its original parent.
         */
        REMOVE,

        /**
         * @brief Retain the original parent listing after a source-side child rebind.
         */
        RESTORE_PARENT,

        /**
         * @brief Treat a source replacement as a new binding even if bytes match the base.
         */
        INCOMING,

        /**
         * @brief Refuse an ambiguous parent restoration before making any changes.
         */
        CONFLICT
    };

    /**
     * @brief Inspect the name decision made before processing ordinary content edits.
     * @param path Canonical output path.
     * @return Ordinary three-way comparison unless a replacement owns this name.
     */
    [[nodiscard]] Binding Decision(const std::string& path) const {
        if (!decisions_.empty()) {
            const auto found = decisions_.find(path);
            if (found != decisions_.end()) {
                return found->second;
            }
        }
        return Binding::NORMAL;
    }

    /**
     * @brief Remember changed bindings encountered during a normal snapshot comparison.
     * @param name Canonical path from the change index.
     * @param base Entry at the common ancestor.
     * @param side Entry at the branch head.
     * @param boundary Common ancestor revision, excluding births on the child branch.
     * @param incoming True for the source branch.
     */
    void Record(
        const std::string& name,
        const Version&     base,
        const Version&     side,
        Number             boundary,
        bool               incoming);

    /**
     * @brief Align changed subtrees and extend the candidate set with newly translated names.
     * @param engine Locked reader.
     * @param options Atomic subtree groups that keep their original policy.
     * @param result Both heads and common ancestor. Receives structural conflicts.
     * @param paths Sorted union of changes, extended in place.
     */
    void Prepare(
        Engine&                   engine,
        const BranchOptions&      options,
        BranchResult&             result,
        std::vector<std::string>& paths);

    /**
     * @brief Find the three input names of a re-bound result path.
     * @param path Logical result name.
     * @param names Receives physical paths, empty where a binding has moved away.
     * @return True if the path or an ancestor was translated.
     */
    [[nodiscard]] bool Resolve(const std::string& path, MergeNames& names) const;

    /**
     * @brief Resolve an extra name created by independent moves of an ordinary file.
     * @param path Possible second name from the incoming branch.
     * @return The primary output name, or null for ordinary paths.
     */
    [[nodiscard]] const std::string* Duplicate(const std::string& path) const;

private:

    /**
     * @brief Resolve replacements after moved bindings are known.
     * @param engine Locked reader.
     * @param result Common ancestor and the two branch heads.
     * @param paths Ordered changed names, including independently added descendants.
     */
    void
    Replacements(Engine& engine, const BranchResult& result, const std::vector<std::string>& paths);

    /**
     * @brief Replaced directory paths, true for a replacement first seen at the source.
     */
    std::map<std::string, bool, std::less<>> rebuilt_;

    /**
     * @brief Per-descendant decisions for this merge only, with ancestor precedence.
     */
    std::map<std::string, Binding> decisions_;

    /**
     * @brief Changed birth bindings. Released before processing file contents.
     */
    std::map<Number, MergeNames> bindings_;

    /**
     * @brief Logical roots and their original names. Unchanged paths use no entries.
     */
    std::map<std::string, MergeNames, std::less<>> roots_;

    /**
     * @brief Incoming name to destination name for independently moved ordinary files.
     */
    std::map<std::string, std::string> duplicates_;
};

/**
 * @brief Walk the change index once, optionally collecting binding changes for a merge.
 * @param engine Locked volume.
 * @param from First retained revision, the common ancestor when tracking moves.
 * @param to Second retained revision.
 * @param paths Empty destination for sorted differing paths.
 * @param moves Optional translation index owned by the caller.
 * @param incoming True when comparing the source branch.
 * @param firstOnly Stop at the first difference for a publication equality test.
 * @param truncated Optional preview flag. A null pointer requests unrestricted comparison.
 * @return Zero on success or minus one with a sticky storage error.
 */
int ComparePaths(
    Engine&                   engine,
    Number                    from,
    Number                    to,
    std::vector<std::string>& paths,
    MergeMoves*               moves     = nullptr,
    bool                      incoming  = false,
    bool                      firstOnly = false,
    bool*                     truncated = nullptr);

}

#endif
