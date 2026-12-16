/**
 * @file branch-merge.cc
 * @brief Three-way branch reconciliation and conditional publication under one volume lock.
 */

#include "branches.h"

#include "branch-moves.h"
#include "branch-rules.h"
#include "branch-text.h"

#include "history.h"
#include "links.h"
#include "pages.h"

#include <algorithm>
#include <array>
#include <map>

namespace XOS::Strata {

using namespace Detail;

namespace {

/**
 * @brief Check a legacy version or node condition plus a strict node condition.
 * @param actual Locked reference.
 * @param expected Optional readable version or publication node.
 * @param node Optional exact graph identity, even when a tree has been reused.
 * @return True only when all supplied conditions match.
 */
bool MatchesHead(const Branch& actual, Number expected, Number node) noexcept {
    return (!expected || expected == actual.head_ || expected == actual.node_) &&
           (!node || node == actual.node_);
}

/**
 * @brief Preserve the exact observed references on conflicts and failed writes.
 * @param result Empty operation report.
 * @param destination Locked destination.
 * @param source Locked source.
 */
void Observe(BranchResult& result, const Branch& destination, const Branch& source) noexcept {
    result.head_ = result.previous_ = destination.head_;
    result.node_ = result.previous_node_ = destination.node_;
    result.source_                       = source.head_;
    result.source_node_                  = source.node_;
}

/**
 * @brief Keep a bounded public report even for conflicts affecting a large subtree.
 * @param result Current operation report.
 * @param path Absolute conflicting or policy-resolved path.
 * @param resolved True when the caller explicitly requested a grouped resolution.
 */
void Report(BranchResult& result, const std::string& path, bool resolved = false) {
    auto& count = resolved ? result.overwritten_count_ : result.conflict_count_;
    auto& paths = resolved ? result.overwritten_ : result.conflicts_;
    if (++count <= 20) {
        paths.push_back(path);
    }
}

/**
 * @brief Compare contents and permissions independently of projection timestamps.
 * @param engine Locked volume.
 * @param name Canonical path.
 * @param left First version.
 * @param right Second version.
 * @param other Alternate physical name of the second version, empty for the same name.
 * @return True only when the same file state is visible on both sides.
 */
bool Equivalent(
    Engine&            engine,
    const std::string& name,
    const Version&     left,
    const Version&     right,
    const std::string& other = {}) {
    return left.mode_ == right.mode_ && left.size_ == right.size_ && left.key_ == right.key_ &&
           (!left.mode_ || IsDirectory(left) || !left.size_ ||
            ((other.empty() || name == other) && left.version_ == right.version_) ||
            SameContent(engine, name, left, right, other));
}

/**
 * @brief Resolve the first applicable group of exact file or subtree paths.
 * @param options Validated groups.
 * @param path Canonical absolute path.
 * @return Group index, or the group count for ordinary merge rules.
 */
std::size_t Group(const BranchOptions& options, View path) {
    for (std::size_t i = 0; i < options.units_.size(); ++i) {
        for (const auto& prefix : options.units_[i]) {
            if (prefix == "/" || path == prefix ||
                (path.starts_with(prefix) && path[prefix.size()] == '/')) {
                return i;
            }
        }
    }
    return options.units_.size();
}

/**
 * @brief Check all three streams by content before a line merge, independent of file suffix.
 * @param engine Locked reader.
 * @param options Explicit whole-file overrides.
 * @param path Logical output path.
 * @param inputs Physical names before reconciling moves, or null for one spelling.
 * @param base Ancestor, possibly absent for a concurrent addition.
 * @param left Destination revision.
 * @param right Source revision.
 * @param merged Receives a clean merge only.
 * @return False for opaque files, incompatible types or overlapping changes.
 */
bool MergeText(
    Engine&              engine,
    const BranchOptions& options,
    const std::string&   path,
    const MergeNames*    inputs,
    const Version&       base,
    const Version&       left,
    const Version&       right,
    std::string&         merged) {
    if (options.binary_ || std::ranges::any_of(options.binary_paths_, [&](const auto& opaque) {
            return opaque == path ||
                   (inputs && std::ranges::find(*inputs, opaque) != inputs->end());
        })) {
        return false;
    }
    std::string before, local, remote;
    return (!base.mode_ || ReadMergeText(engine, inputs ? (*inputs)[0] : path, base, before)) &&
           ReadMergeText(engine, inputs ? (*inputs)[1] : path, left, local) &&
           ReadMergeText(engine, inputs ? (*inputs)[2] : path, right, remote) &&
           MergeLines(before, local, remote, merged);
}

/**
 * @brief Retain only the directory chain needed by entries surviving a concurrent removal.
 * @param engine Locked reader.
 * @param result Ancestor and both branch heads.
 * @param parent First missing directory in the proposed output.
 * @param changes Replacements to augment with the surviving ancestors.
 * @return True if every missing ancestor was a directory on the surviving side.
 */
bool RestoreParents(
    Engine&                         engine,
    const BranchResult&             result,
    std::string                     parent,
    std::map<std::string, Version>& changes) {
    /*
     * Follow only a verified surviving chain. Never bring back deleted siblings,
     * infer an entry from a different birth or traverse through a regular file.
     */
    while (parent != "/" && !engine.db_.error_) {
        auto       left  = Find(engine, parent, result.previous_);
        auto       right = Find(engine, parent, result.source_);
        const auto base  = Find(engine, parent, result.base_);
        auto&      kept  = left.mode_ ? left : right;
        if (!IsDirectory(base) || !IsDirectory(kept) || (left.mode_ && right.mode_) ||
            base.identity_ != kept.identity_) {
            return false;
        }
        changes.insert_or_assign(parent, std::move(kept));
        parent           = Parent(parent);
        const auto found = changes.find(parent);
        const auto entry =
            found == changes.end() ? Find(engine, parent, result.previous_) : found->second;
        if (entry.mode_) {
            return IsDirectory(entry);
        }
    }
    return false;
}

/**
 * @brief Prepare all replacements without altering any branch or the live workspace.
 * @param engine Locked reader.
 * @param options Caller-specified atomic path groups.
 * @param result Observed heads, common ancestor and output conflicts.
 * @param ours Sorted changes on the destination.
 * @param theirs Sorted changes on the incoming branch.
 * @param aliases Original bindings collected by the diff walks.
 * @param changes Selected incoming file states or deletions.
 * @param text New text bodies for successful line merges.
 * @param copies Vacant targets of explicit or independently moved copies.
 * @param moves Historical names for page references moved across paths.
 */
void Plan(
    Engine&                             engine,
    const BranchOptions&                options,
    BranchResult&                       result,
    const std::vector<std::string>&     ours,
    const std::vector<std::string>&     theirs,
    MergeMoves&                         aliases,
    std::map<std::string, Version>&     changes,
    std::map<std::string, std::string>& text,
    std::map<std::string, std::string>& copies,
    std::map<std::string, std::string>& moves) {
    std::map<std::string, const BranchChoice*> decisions;
    for (const auto& choice : options.choices_) {
        if (Clean(engine.db_, choice.path_) != choice.path_ ||
            !decisions.emplace(choice.path_, &choice).second ||
            (choice.resolution_ != Resolution::KEEP_BOTH && !choice.save_as_.empty())) {
            engine.db_.Fail(EINVAL);
            return;
        }
    }
    std::vector<std::array<Number, 2>> times(options.units_.size());
    if (!times.empty()) {
        for (const auto* side : {&ours, &theirs}) {
            const unsigned index = side == &ours ? 0 : 1;
            const auto     head  = index ? result.source_ : result.previous_;
            for (const auto& path : *side) {
                const auto group = Group(options, path);
                if (group < times.size()) {
                    auto& time = times[group][index];
                    time       = std::max(time, MergeTime(engine, path, head));
                }
            }
        }
    }
    std::vector<std::string> rules;
    bool                     loaded = false;
    std::vector<std::string> paths;
    std::set_union(
        ours.begin(), ours.end(), theirs.begin(), theirs.end(), std::back_inserter(paths));
    aliases.Prepare(engine, options, result, paths);
    if (engine.db_.error_) {
        return;
    }

    /*
     * Structural conflicts already suppress their own duplicate bindings.
     * Finish the decision pass for unrelated files so the public count covers
     * the whole merge even when the bounded path report is already full.
     */
    MergeNames names;
    for (const auto& path : paths) {
        if (const auto* primary = aliases.Duplicate(path)) {
            if (!copies.emplace(path, *primary).second) {
                engine.db_.Fail(EEXIST);
                return;
            }
            continue;
        }

        /*
         * A missing name after translation denotes an unbound entry. Keep the
         * physical paths for actual page reads, including a moved merge base.
         */
        const bool  mapped      = aliases.Resolve(path, names);
        const auto& original    = mapped ? names[0] : path;
        const auto& destination = mapped ? names[1] : path;
        const auto& source      = mapped ? names[2] : path;
        auto left  = destination.empty() ? Version{} : Find(engine, destination, result.previous_);
        auto right = source.empty() ? Version{} : Find(engine, source, result.source_);
        if (engine.db_.error_) {
            return;
        }

        const auto group = Group(options, path);
        const auto binding =
            !mapped && group == times.size() ? aliases.Decision(path) : MergeMoves::Binding::NORMAL;
        if (binding == MergeMoves::Binding::RESTORE_PARENT) {
            changes.emplace(path, std::move(right));
            continue;
        }
        if (binding == MergeMoves::Binding::REMOVE) {
            if (left.mode_) {
                changes.emplace(path, Version{});
            }
            continue;
        }
        if (binding == MergeMoves::Binding::KEEP) {
            continue;
        }
        if (binding == MergeMoves::Binding::CONFLICT) {
            Report(result, path);
            continue;
        }

        /*
         * Retaining the local state can itself require moving or removing a
         * physical entry. A later choice of the incoming state replaces this plan.
         */
        if (destination != path && (left.mode_ || Find(engine, path, result.previous_).mode_)) {
            changes.emplace(path, left);
            if (left.mode_ && !IsDirectory(left)) {
                moves.emplace(path, destination);
            }
        }
        if (Equivalent(engine, destination, left, right, source)) {
            continue;
        }
        const auto base =
            mapped && !original.empty() ? Find(engine, original, result.base_) : Version{};
        const bool local  = mapped ? !Equivalent(engine, original, base, left, destination)
                                   : std::binary_search(ours.begin(), ours.end(), path);
        const bool remote = mapped ? !Equivalent(engine, original, base, right, source)
                                   : std::binary_search(theirs.begin(), theirs.end(), path);
        /*
         * Only the moved binding survived. A pure move keeps the moved
         * file. A content edit against the deleted serial must instead
         * follow the normal conflict and explicit resolution rules below.
         */
        if (mapped && !original.empty() && (destination.empty() || source.empty()) &&
            (!local || !remote)) {
            if (right.mode_) {
                changes.insert_or_assign(path, std::move(right));
            }
            continue;
        }
        const auto& conflict = left.mode_ ? destination : path;
        /*
         * Identical bytes cannot prove a shared file identity. When a new
         * source file repeats the old base bytes, require an explicit choice
         * before replacing a changed destination binding.
         */
        const bool rebound  = local && !remote && binding == MergeMoves::Binding::INCOMING;
        auto       decision = decisions.find(conflict);
        if (decision != decisions.end() && local && (remote || rebound)) {
            const auto& choice = *decision->second;
            decisions.erase(decision);
            if (choice.resolution_ == Resolution::KEEP_BOTH) {
                const auto& save = choice.save_as_;
                if (!left.mode_ || !right.mode_ || IsDirectory(left) || IsDirectory(right) ||
                    !right.key_.empty() || save == "/" || Clean(engine.db_, save) != save) {
                    engine.db_.Fail(EINVAL);
                    return;
                }
                if (Find(engine, save, result.previous_).mode_ ||
                    Find(engine, save, result.source_).mode_ ||
                    !copies.emplace(save, source).second) {
                    engine.db_.Fail(EEXIST);
                    return;
                }
                continue;
            }
            if (choice.resolution_ == Resolution::CONFLICT) {
                Report(result, conflict);
                continue;
            }
            if (choice.resolution_ != Resolution::KEEP_DESTINATION &&
                choice.resolution_ != Resolution::TAKE_SOURCE) {
                engine.db_.Fail(EINVAL);
                return;
            }
            Report(result, conflict, true);
            if (choice.resolution_ == Resolution::KEEP_DESTINATION) {
                continue;
            }
        } else if (group < times.size() && times[group][0] && times[group][1]) {
            const bool take = times[group][1] > times[group][0];
            if (take ? local : remote) {
                Report(result, conflict, true);
            }
            if (!take) {
                continue;
            }
        } else if (rebound) {
            Report(result, conflict);
            continue;
        } else if (!remote) {
            continue;
        } else if (local) {
            if (!loaded) {
                LoadMergeRules(engine, result.previous_, rules);
                loaded = true;
            }
            if (LastWriter(rules, conflict)) {
                Report(result, conflict, true);
                if (MergeTime(engine, destination.empty() ? path : destination, result.previous_) >=
                    MergeTime(engine, source.empty() ? path : source, result.source_)) {
                    continue;
                }
            } else {
                std::string bytes;
                if (!MergeText(
                        engine,
                        options,
                        path,
                        mapped ? &names : nullptr,
                        mapped ? base : Find(engine, path, result.base_),
                        left,
                        right,
                        bytes)) {
                    Report(result, conflict);
                    continue;
                }
                if (static_cast<Number>(bytes.size()) > engine.options_.max_file_size_) {
                    engine.db_.Fail(EFBIG);
                    return;
                }
                text.emplace(path, std::move(bytes));
            }
        }
        if (source != path && right.mode_ && !IsDirectory(right)) {
            moves.insert_or_assign(path, source);
        } else if (mapped) {
            moves.erase(path);
        }
        changes.insert_or_assign(path, std::move(right));
    }

    if (!decisions.empty()) {
        engine.db_.Fail(EINVAL);
        return;
    }
    if (result.conflict_count_ || engine.db_.error_) {
        return;
    }
    /*
     * A parent deletion or type replacement cannot leave live descendants.
     * Check both sides, including additions present only in the destination.
     */
    std::set<Number>      identities;
    std::set<std::string> replaced;
    for (const auto& path : paths) {
        if (path == "/") {
            continue;
        }
        const auto file = changes.find(path);
        const auto state =
            file != changes.end() ? file->second : Find(engine, path, result.previous_);
        if (!state.mode_) {
            continue;
        }
        const auto parent = Parent(path);
        const auto folder = changes.find(parent);
        const auto info =
            folder != changes.end() ? folder->second : Find(engine, parent, result.previous_);
        if (!IsDirectory(info)) {
            /*
             * A file replacing a directory owns that name. New descendants of
             * the displaced directory remain accessible through their input
             * snapshots. Only a plain removal can preserve new children.
             */
            if (Group(options, path) == options.units_.size() &&
                !Find(engine, path, result.base_).mode_ &&
                (replaced.contains(parent) ||
                 (info.mode_ && IsDirectory(Find(engine, parent, result.base_))))) {
                if (IsDirectory(state)) {
                    replaced.insert(path);
                }
                if (Find(engine, path, result.previous_).mode_) {
                    changes.insert_or_assign(path, Version{});
                } else {
                    changes.erase(path);
                }
                moves.erase(path);
                text.erase(path);
                continue;
            }
            if (info.mode_ || Group(options, path) != options.units_.size() ||
                !RestoreParents(engine, result, parent, changes)) {
                Report(result, path);
            }
        }
        if (state.identity_ && !identities.emplace(state.identity_).second) {
            /*
             * Unresolved duplicate identities would join independent file
             * histories and could later target the wrong file during erasure.
             */
            Report(result, path);
        }
    }

    for (const auto& [save, original] : copies) {
        if (changes.contains(save)) {
            engine.db_.Fail(EEXIST);
            return;
        }
        const auto parent = Parent(save);
        const auto folder = changes.find(parent);
        const auto info =
            folder != changes.end() ? folder->second : Find(engine, parent, result.previous_);
        if (!IsDirectory(info)) {
            engine.db_.Fail(ENOTDIR);
            return;
        }
    }
}

/**
 * @brief Project a destination, apply checked replacements and capture both parents atomically.
 * @param engine Locked writer inside a private database transaction.
 * @param target Resulting branch, possibly newly created.
 * @param incoming Graph node supplying the second parent.
 * @param options Caller message and output selection.
 * @param result Input parent identifiers and new commit.
 * @param aliases Duplicate result names created by independent file moves.
 * @param changes Ordered file states with references to retained pages.
 * @param text Combined text files to be encoded into new pages.
 * @param copies Additional result names for ordinary files shared by reference.
 * @param moves Original paths of selected inputs for cross-path page sharing.
 */
void Apply(
    Engine&                                   engine,
    const Branch&                             target,
    Number                                    incoming,
    const BranchOptions&                      options,
    BranchResult&                             result,
    const MergeMoves&                         aliases,
    const std::map<std::string, Version>&     changes,
    const std::map<std::string, std::string>& text,
    const std::map<std::string, std::string>& copies,
    std::map<std::string, std::string>&       moves) {
    const auto original = engine.baseline_;
    engine.batch_       = true;
    if (engine.selected_.load(std::memory_order_relaxed) || original != result.previous_) {
        engine.baseline_ = result.previous_;
        engine.Project();
    }
    engine.projecting_ = true;
    if (!engine.db_.error_) {
        engine.Mutate([&] {
            for (const auto& [path, source] : changes) {
                if (engine.db_.error_) {
                    return;
                }
                auto       info   = source;
                const auto merged = text.find(path);
                if (merged == text.end()) {
                    info.source_    = info.version_;
                    const auto move = moves.find(path);
                    if (move == moves.end()) {
                        Publish(engine, path, info);
                    } else {
                        Publish(engine, path, info, move->second);
                    }
                } else {
                    const auto& value = merged->second;
                    info.source_ = info.version_ = 0;
                    info.size_                   = static_cast<Number>(value.size());
                    Publish(engine, path, info);
                    const auto  page = static_cast<std::size_t>(engine.options_.page_size_);
                    const auto* data = reinterpret_cast<const unsigned char*>(value.data());
                    for (std::size_t i = 0; i < value.size() && !engine.db_.error_; i += page) {
                        Store(
                            engine,
                            path,
                            i / page,
                            {data + i, std::min(page, value.size() - i)},
                            {});
                    }
                }
            }
            for (const auto& [path, source] : changes) {
                if (source.mode_) {
                    Touch(engine, path);
                }
            }
        });
    }
    for (const auto& [save, source] : copies) {
        if (engine.db_.error_) {
            break;
        }
        engine.Mutate([&] {
            auto info =
                aliases.Duplicate(save) ? Get(engine, source) : Get(engine, source, result.source_);
            if (!info.mode_ || IsDirectory(info) || !info.key_.empty()) {
                engine.db_.Fail(EINVAL);
                return;
            }
            info.identity_ = 0;
            info.source_   = info.version_;
            Publish(engine, save, info, source);
            Touch(engine, save);
        });
    }
    engine.projecting_ = false;
    engine.batch_      = false;
    if (engine.db_.error_) {
        return;
    }
    Capture(engine, target.name_, options.message_, incoming, target.node_);
    result.head_ = engine.snapshot_;
    Advance(engine, target, result.head_);
    if (!target.active_) {
        engine.baseline_ = original;
        engine.selected_.store(true, std::memory_order_release);
    }
    PruneSnapshots(engine, engine.options_.retention_);
}

}

/**
 * @brief Merge into an existing branch or fork an independent result.
 * @param destination Branch receiving changes unless a separate name is provided.
 * @param source Incoming branch.
 * @param result Observed heads, status flags and conflicts.
 * @param options Expected head, optional output name, message and path groups.
 * @return Zero on success, EAGAIN on a conflict or another errno on failure.
 */
int Volume::MergeBranch(
    const std::string&   destination,
    const std::string&   source,
    BranchResult&        result,
    const BranchOptions& options) {
    result = {};
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall([&] {
        if (options.expected_ < 0 || options.expected_source_ < 0 || options.force_ ||
            options.expected_node_ < 0 || options.expected_source_node_ < 0 ||
            destination == source || options.into_ == "main" || options.at_ ||
            (destination == "main" && options.into_.empty()) ||
            options.message_.size() > kSnapshotMessageBytes ||
            options.message_.find('\0') != options.message_.npos) {
            return db.Fail(EINVAL);
        }
        for (const auto& unit : options.units_) {
            if (unit.empty()) {
                return db.Fail(EINVAL);
            }
            for (const auto& name : unit) {
                if (Clean(db, name) != name || db.error_) {
                    return db.Fail(EINVAL);
                }
            }
        }
        Branch target, incoming;
        if (!BranchReady(engine, true) || !ReadBranch(engine, destination, target) ||
            !ReadBranch(engine, source, incoming)) {
            return -1;
        }
        Observe(result, target, incoming);
        if (!MatchesHead(target, options.expected_, options.expected_node_) ||
            !MatchesHead(incoming, options.expected_source_, options.expected_source_node_)) {
            return db.Fail(EAGAIN);
        }
        if (!options.into_.empty()) {
            if (!VacantBranch(engine, options.into_)) {
                return -1;
            }
            target = {options.into_, destination, target.head_, target.head_, false, target.node_};
        }
        auto& baseNode = result.base_node_;
        result.base_   = MergeBase(engine, target.node_, incoming.node_, &baseNode);
        if (!result.base_ || db.error_) {
            return db.Fail(EAGAIN);
        }
        std::vector<std::string> ours, theirs;
        MergeMoves               aliases;
        const bool               descendant = baseNode == target.node_;
        auto*                    tracking   = descendant ? nullptr : &aliases;
        if (baseNode != incoming.node_ &&
            ComparePaths(engine, result.base_, incoming.head_, theirs, tracking, true)) {
            return -1;
        }
        const bool writesFile = descendant && std::ranges::any_of(theirs, [&](const auto& path) {
                                    const auto info = Find(engine, path, incoming.head_);
                                    return info.mode_ && !IsDirectory(info);
                                });
        if (db.error_) {
            return -1;
        }
        if (baseNode == incoming.node_ || (descendant && !writesFile)) {
            if (!options.choices_.empty()) {
                return db.Fail(EINVAL);
            }
            /*
             * Creating an output branch advances a new reference, even
             * when the destination already contains the incoming history.
             */
            const bool contained = baseNode == incoming.node_;
            if (contained && options.into_.empty()) {
                result.unchanged_ = true;
                return 0;
            }
            const auto& chosen = contained ? target : incoming;
            const int   status =
                ChangeBranch(engine, [&] { Advance(engine, target, chosen.head_, chosen.node_); });
            if (!status) {
                result.head_         = chosen.head_;
                result.node_         = chosen.node_;
                result.fast_forward_ = true;
            }
            return status;
        }
        if (!descendant && ComparePaths(engine, result.base_, target.head_, ours, tracking)) {
            return -1;
        }
        std::map<std::string, Version>     changes;
        std::map<std::string, std::string> text, copies, moves;
        Plan(engine, options, result, ours, theirs, aliases, changes, text, copies, moves);
        if (db.error_ || result.conflict_count_) {
            return db.Fail(EAGAIN);
        }
        const auto apply = [&] {
            Apply(
                engine,
                target,
                incoming.node_,
                options,
                result,
                aliases,
                changes,
                text,
                copies,
                moves);
        };
        /*
         * A line merge can allocate new content. The LOG writer binds that
         * payload to the same frame as the branch update. Disjoint writes,
         * mapping growth and payloads beyond the budget force ordered publication.
         */
        if (ChangeBranch(engine, apply)) {
            result.head_ = result.previous_;
            return -1;
        }
        result.node_ = result.head_;
        return 0;
    });
}

/**
 * @brief Publish a source head or ancestor to main without switching the writer.
 * @param source Branch whose retained history supplies the target.
 * @param result Destination id on success or observed main head on conflict.
 * @param options Optional source commit, expected publication and force flag.
 * @return Zero on acceptance or minus one with errno.
 */
int Volume::PublishBranch(
    const std::string&   source,
    BranchResult&        result,
    const BranchOptions& options) {
    result = {};
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall([&] {
        if (source == "main" || options.at_ < 0 || options.expected_ < 0 ||
            options.expected_node_ < 0 || options.expected_source_node_ < 0 ||
            options.expected_source_ < 0 || !options.choices_.empty() || options.binary_ ||
            !options.binary_paths_.empty() || !options.into_.empty() || !options.units_.empty() ||
            !options.message_.empty()) {
            return db.Fail(EINVAL);
        }
        Branch main, branch;
        if (!BranchReady(engine) || !ReadBranch(engine, "main", main) ||
            !ReadBranch(engine, source, branch)) {
            return -1;
        }
        if (main.active_ && !BranchReady(engine, true)) {
            return -1;
        }
        Observe(result, main, branch);
        if (options.at_) {
            const auto tree = RetainedAncestor(engine, branch.node_, options.at_);
            if (!tree) {
                return -1;
            }
            if (tree != options.at_) {
                return db.Fail(EINVAL);
            }
            result.source_ = tree;
        } else if (
            branch.node_ != branch.head_ ||
            (branch.from_ == "main" && branch.head_ == branch.base_)) {
            return db.Fail(ENOENT);
        }
        if (!MatchesHead(branch, options.expected_source_, options.expected_source_node_)) {
            return db.Fail(EAGAIN);
        }

        /*
         * A retry is keyed by the branch lifetime and the exact source.
         * Even if main advanced in the meantime, never restore an old
         * publication or transfer its identity to a reused branch name.
         */
        Row marker;
        if (branch.generation_ &&
            db.Read(Data(Table::PUBLICATION, branch.generation_, result.source_), marker)) {
            Branch prior;
            prior.node_ = marker.Int();
            prior.head_ = result.source_;
            if (marker.Value().size() != 8 || prior.node_ > engine.seq_ ||
                Publisher(engine, prior) != branch.generation_) {
                return db.Fail(EIO);
            }
            result.unchanged_ = true;
            result.base_ = result.base_node_ = result.source_;
            result.publication_              = prior.node_;
            return 0;
        }
        if (db.error_ || branch.node_ != branch.head_ ||
            !MatchesHead(main, options.expected_, options.expected_node_)) {
            return db.Fail(EAGAIN);
        }
        auto& baseNode = result.base_node_;
        result.base_   = MergeBase(engine, main.node_, result.source_, &baseNode);
        if (db.error_) {
            return -1;
        }
        if (main.head_ == result.source_ || (!engine.layers_ && result.base_ == result.source_)) {
            result.publication_ = main.node_;
            result.unchanged_   = true;
            return 0;
        }

        /*
         * A matching compare-and-swap condition never authorizes an overwrite.
         * A branch may continue over its own previous publication if the
         * selected commit includes that publication's source.
         */
        const bool forward =
            baseNode == main.node_ || (branch.generation_ && baseNode == main.head_ &&
                                       Publisher(engine, main) == branch.generation_);
        if (db.error_ || (!forward && !options.force_)) {
            return db.Fail(EAGAIN);
        }

        /*
         * Check for a no-op only after authorizing the publication. A branch
         * may have reverted all edits or independently reached the same tree.
         * A rejected overwrite must stay rejected even for equal file bytes.
         */
        std::vector<std::string> differences;
        if (ComparePaths(engine, main.head_, result.source_, differences, nullptr, false, true)) {
            return -1;
        }
        if (differences.empty()) {
            result.publication_ = main.node_;
            result.unchanged_   = true;
            return 0;
        }
        const auto status = ChangeBranch(engine, [&] {
            engine.layers_ = true;
            if (!branch.generation_) {
                branch.generation_ = engine.seq_;
                Advance(engine, branch, branch.head_, branch.node_);
            }
            db.Put(
                Data(Table::PARENTS, engine.seq_),
                Data(main.node_, result.source_, engine.seq_, branch.generation_));
            db.Put(Data(Table::PUBLICATION, branch.generation_, result.source_), Data(engine.seq_));
            Advance(engine, main, result.source_, engine.seq_);
        });
        if (!status) {
            result.head_ = result.source_;
            result.node_ = result.publication_ = engine.seq_;
            result.fast_forward_               = forward;
        }
        return status;
    });
}

}
