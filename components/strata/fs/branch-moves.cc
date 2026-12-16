/**
 * @file branch-moves.cc
 * @brief Align branch entries by their recorded birth, never by similar names or bytes.
 */

#include "branch-moves.h"

#include "history.h"

#include <algorithm>

namespace XOS::Strata::Detail {

/**
 * @brief Index only bindings that can belong to a previously existing entry.
 * @param name Physical spelling in the change index.
 * @param base Original binding.
 * @param side Binding at one head.
 * @param boundary Last possible birth of a moved base entry.
 * @param incoming True for the incoming branch.
 */
void MergeMoves::Record(
    const std::string& name,
    const Version&     base,
    const Version&     side,
    Number             boundary,
    bool               incoming) {
    if (base.identity_) {
        bindings_[base.identity_][0] = name;
        if (side.identity_ > boundary && IsDirectory(base) && IsDirectory(side)) {
            rebuilt_.try_emplace(name, incoming);
        }
    }
    if (side.identity_ && side.identity_ <= boundary) {
        bindings_[side.identity_][incoming ? 2 : 1] = name;
    }
}

/**
 * @brief Apply the most specific translation on a component boundary.
 * @param path Candidate output path.
 * @param names Receives original names or empty entries for hidden bindings.
 * @return True only for translated paths.
 */
bool MergeMoves::Resolve(const std::string& path, MergeNames& names) const {
    if (roots_.empty()) {
        return false;
    }
    View prefix = path;
    while (!prefix.empty()) {
        const auto entry = roots_.find(prefix);
        if (entry != roots_.end()) {
            const auto suffix = View(path).substr(prefix.size());
            for (std::size_t i = 0; i < names.size(); ++i) {
                names[i] = entry->second[i];
                if (!names[i].empty()) {
                    names[i].append(suffix);
                }
            }
            return true;
        }
        prefix = prefix.substr(0, prefix.rfind('/'));
    }
    return false;
}

/**
 * @brief Identify an extra name that must receive its own independently writable identity.
 * @param path Logical result path.
 * @return Primary name borrowed until this planner is destroyed, or null.
 */
const std::string* MergeMoves::Duplicate(const std::string& path) const {
    const auto entry = duplicates_.find(path);
    return entry == duplicates_.end() ? nullptr : &entry->second;
}

/**
 * @brief Compare bindings below replaced directories, preserving the direction of the merge.
 * @param engine Locked volume.
 * @param result Immutable common ancestor and heads.
 * @param paths Sorted inputs to the content planner.
 */
void MergeMoves::Replacements(
    Engine&                         engine,
    const BranchResult&             result,
    const std::vector<std::string>& paths) {
    MergeNames mapped;
    for (const auto& [root, incoming] : rebuilt_) {
        if (engine.db_.error_) {
            return;
        }
        if (Resolve(root, mapped)) {
            continue;
        }
        const auto oldHead = incoming ? result.previous_ : result.source_;
        const auto newHead = incoming ? result.source_ : result.previous_;
        const auto old     = Find(engine, root, oldHead);
        const auto prefix  = root + "/";
        const auto first   = std::lower_bound(paths.begin(), paths.end(), prefix);
        auto       last    = first;
        while (last != paths.end() && last->starts_with(prefix)) {
            ++last;
        }
        /*
         * A peer that removed or moved the original directory leaves no
         * parent for the new descendants at its old spelling. Both sides
         * rebuilding the name, in contrast, have two listings to reconcile.
         */
        if (!IsDirectory(old)) {
            /*
             * An incoming replacement changes its parent's direct listing.
             * If the destination removed that parent, the original directory
             * survives without the displaced child or its deleted siblings.
             * A deletion arriving from the source has no such listing edit.
             */
            if (incoming && !old.mode_) {
                const auto parent = Parent(root);
                if (parent != "/" && !Find(engine, parent, oldHead).mode_) {
                    const auto original = Find(engine, parent, result.base_);
                    const auto kept     = Find(engine, parent, newHead);
                    if (IsDirectory(original) && IsDirectory(kept) &&
                        original.identity_ == kept.identity_) {
                        decisions_.try_emplace(parent, Binding::RESTORE_PARENT);
                    }
                }
            }
            for (auto entry = first; entry != last; ++entry) {
                decisions_.try_emplace(*entry, Binding::REMOVE);
            }
            continue;
        }
        if (old.identity_ != Find(engine, root, result.base_).identity_) {
            continue;
        }

        /*
         * Changing a file's bytes leaves its parent's name bindings intact.
         * A direct addition, removal or rename instead requires a name merge
         * at that directory. Never mix sibling prefixes such as /docs2.
         */
        bool listed = false;
        bool revive = false;
        for (auto entry = first; entry != last && !engine.db_.error_; ++entry) {
            const auto& path   = *entry;
            const auto  slash  = path.find('/', prefix.size());
            const auto  before = Find(engine, path, result.base_);
            const auto  peer   = Find(engine, path, oldHead);
            if (slash == std::string::npos) {
                listed |= before.identity_ != peer.identity_ || before.mode_ != peer.mode_;
            } else if (!revive && !before.mode_ && peer.mode_) {
                const auto parent = path.substr(0, slash);
                revive            = IsDirectory(Find(engine, parent, result.base_)) &&
                                    !Find(engine, parent, newHead).mode_;
            }
        }
        for (auto entry = first; entry != last && !engine.db_.error_; ++entry) {
            const auto& path   = *entry;
            const auto  slash  = path.find('/', prefix.size());
            const auto  before = Find(engine, path, result.base_);
            const auto  peer   = Find(engine, path, oldHead);
            if (!before.mode_ && peer.mode_ && slash != std::string::npos) {
                if (listed && revive) {
                    /*
                     * Reviving a missing parent while also rebinding its
                     * siblings cannot safely select one listing.
                     */
                    decisions_.try_emplace(path, Binding::CONFLICT);
                } else if (!incoming && !listed) {
                    decisions_.try_emplace(path, Binding::KEEP);
                }
            }
            if (listed) {
                continue;
            }
            if (incoming && revive && !before.mode_ && !peer.mode_) {
                decisions_.try_emplace(path, Binding::KEEP);
            }
            if (!before.identity_ || IsDirectory(before)) {
                continue;
            }
            if (peer.identity_ != before.identity_) {
                /*
                 * A rename or removal under the old child directory cannot
                 * unbind a new destination file. If both sides replaced the
                 * child, reconcile their names normally. An unchanged listing
                 * can hide the child itself from the content diff.
                 */
                if (incoming || slash == std::string::npos) {
                    continue;
                }
                const auto child = rebuilt_.find(View(path).substr(0, slash));
                if (child == rebuilt_.end() ||
                    Find(engine, child->first, oldHead).identity_ !=
                        Find(engine, child->first, result.base_).identity_) {
                    continue;
                }
            }
            const auto replacement = Find(engine, path, newHead);
            if (replacement.identity_ > result.base_) {
                /*
                 * An edit to the displaced serial cannot overwrite a new
                 * destination file. In the other direction the source is
                 * replacing an edited destination, so compare the entries.
                 */
                decisions_.try_emplace(path, incoming ? Binding::INCOMING : Binding::KEEP);
            }
        }
    }
}

/**
 * @brief Translate whole subtrees before reconciling their individual contents.
 * @param engine Locked reader.
 * @param options Explicitly grouped paths retain their original policy.
 * @param result Common ancestor, both heads and bounded directory conflicts.
 * @param paths Sorted changed names, extended with translated descendants.
 */
void MergeMoves::Prepare(
    Engine&                   engine,
    const BranchOptions&      options,
    BranchResult&             result,
    std::vector<std::string>& paths) {
    /*
     * A directory move records all of its descendants. Resolve ancestors first so
     * their children need no per-file remap or extra payload read. A deletion
     * without a new binding on either side needs no move detection.
     */
    std::vector<const MergeNames*> candidates;
    for (const auto& [identity, names] : bindings_) {
        if (!names[0].empty() && (!names[1].empty() || !names[2].empty())) {
            candidates.push_back(&names);
        }
    }
    std::ranges::sort(candidates, {}, [](const MergeNames* names) -> View { return (*names)[0]; });

    std::vector<std::string> added;
    MergeNames               inherited;
    for (const auto* candidate : candidates) {
        const auto& [old, local, remote] = *candidate;
        if (engine.db_.error_) {
            return;
        }
        if (Resolve(old, inherited)) {
            continue;
        }

        /*
         * A policy unit owns its exact paths and subtrees. A disjoint unit
         * must not disable ordinary move handling elsewhere in the volume.
         */
        const auto grouped = [&](const auto& unit) {
            return std::ranges::any_of(unit, [&](const std::string& prefix) {
                return std::ranges::any_of(*candidate, [&](const std::string& path) {
                    return !path.empty() &&
                           (prefix == "/" || prefix == path ||
                            (path.starts_with(prefix) && path[prefix.size()] == '/') ||
                            (prefix.starts_with(path) && prefix[path.size()] == '/'));
                });
            });
        };
        if (std::ranges::any_of(options.units_, grouped)) {
            continue;
        }

        /*
         * A re-used destination is decided by ordinary name conflict rules.
         * A move opposed by deletion retains an unchanged moved entry.
         */
        const auto& target = local.empty() ? remote : local;
        const auto  base   = Find(engine, old, result.base_);
        if (Find(engine, target, result.base_).mode_ || Resolve(target, inherited)) {
            continue;
        }
        if (local.empty() || remote.empty()) {
            const auto peer = local.empty() ? result.previous_ : result.source_;
            if (Find(engine, target, peer).mode_) {
                continue;
            }
            const auto original = Find(engine, old, peer);
            if (original.identity_ != base.identity_) {
                /*
                 * The original serial is gone. Compare the moved file at its
                 * new path against its own base, separately from any conflict
                 * at the old name. An existing replacement at the destination
                 * owns the old name when the move arrives from the source.
                 */
                if (!IsDirectory(base) && (!original.mode_ || !local.empty())) {
                    roots_.emplace(target, *candidate);
                }
                continue;
            }
        } else if (local != remote) {
            /*
             * One directory cannot acquire two parents. A regular file can be
             * copied after reconciling its bytes, with no shared erasure identity.
             */
            if (IsDirectory(base) || !base.key_.empty() ||
                Find(engine, remote, result.base_).mode_ ||
                Find(engine, remote, result.previous_).mode_ ||
                Find(engine, local, result.source_).mode_ || Resolve(remote, inherited)) {
                if (++result.conflict_count_ <= 20) {
                    result.conflicts_.push_back(local);
                }
                if (IsDirectory(base)) {
                    roots_[old] = {};
                }
                continue;
            }
            duplicates_.emplace(remote, local);
        }

        /*
         * A branch that moved the original may have reused its old name.
         * Only that side can contribute a new binding under the old prefix.
         */
        roots_[old]    = {"", local.empty() ? "" : old, remote.empty() ? "" : old};
        roots_[target] = {old, local.empty() ? old : local, remote.empty() ? old : remote};
        if (!std::binary_search(paths.begin(), paths.end(), old)) {
            added.push_back(old);
        }
        if (!std::binary_search(paths.begin(), paths.end(), target)) {
            added.push_back(target);
        }
        if (!IsDirectory(base)) {
            continue;
        }

        /*
         * A new descendant exists only under the old spelling in the diff.
         * Include its result path even if the moving side never touched it.
         */
        const auto prefix = old + "/";
        auto       entry  = std::lower_bound(paths.begin(), paths.end(), prefix);
        for (; entry != paths.end() && entry->starts_with(prefix); ++entry) {
            auto translated = target + entry->substr(old.size());
            if (translated.size() > 4096) {
                engine.db_.Fail(ENAMETOOLONG);
                return;
            }
            if (!std::binary_search(paths.begin(), paths.end(), translated)) {
                added.push_back(std::move(translated));
            }
        }
    }
    bindings_.clear();
    if (!added.empty()) {
        const auto count = paths.size();
        std::ranges::sort(added);
        paths.insert(
            paths.end(),
            std::make_move_iterator(added.begin()),
            std::make_move_iterator(added.end()));
        std::inplace_merge(paths.begin(), paths.begin() + count, paths.end());
        paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    }
    if (!rebuilt_.empty()) {
        Replacements(engine, result, paths);
    }
}

}
