/**
 * @file branches.cc
 * @brief Persistent checkout selectors, named references and snapshot ancestry.
 */

#include "branches.h"

#include "history.h"

#include <algorithm>
#include <chrono>
#include <array>
#include <map>
#include <vector>

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Reject malformed reference records before reading a historical path.
 * @param engine Locked volume.
 * @param row Borrowed branch record.
 * @param active Currently selected branch name.
 * @param result Receives the validated name and revision ids.
 * @return True when the named head exists in the snapshot catalogue.
 */
bool DecodeBranch(Engine& engine, const Row& row, View active, Branch& result) {
    const auto key = row.Key(), value = row.Value();
    const auto end = value.find('\0', 16);
    if (key.size() < 3 || key.back() || end == value.npos ||
        (end + 1 != value.size() && (!engine.layers_ || end + 17 != value.size()))) {
        engine.db_.Fail(EIO);
        return false;
    }
    const auto name       = key.substr(1, key.size() - 2);
    const auto from       = value.substr(16, end - 16);
    const bool extended   = end + 1 != value.size();
    const auto node       = extended ? Field(value, end + 1) : row.Int();
    const auto generation = extended ? Field(value, end + 9) : 0;
    Row        marker;
    if (!BranchName(name) || (!from.empty() && !BranchName(from)) || row.Int() <= 0 ||
        row.Int(1) < 0 || row.Int(1) > engine.seq_ || node < row.Int() || node > engine.seq_ ||
        generation < 0 || generation > engine.seq_ ||
        !engine.db_.Read(Data(Table::SNAPSHOT, row.Int()), marker)) {
        engine.db_.Fail(EIO);
        return false;
    }
    result = {
        std::string(name),
        std::string(from),
        row.Int(),
        row.Int(1),
        name == active,
        node,
        generation};
    return node == result.head_ || Publisher(engine, result) != 0;
}

}

/**
 * @brief Check bounded names including optional nonempty slash-separated components.
 * @param name Borrowed name, without a trailing null.
 * @return True for a valid reference key.
 */
bool BranchName(View name) noexcept {
    if (name.empty() || name.size() > 255 || name.front() == '/' || name.back() == '/' ||
        name.find("//") != name.npos || name.find('\\') != name.npos) {
        return false;
    }
    for (unsigned char c : name) {
        if (c < 32 || c == 127) {
            return false;
        }
    }
    while (!name.empty()) {
        const auto split = name.find('/');
        const auto part  = name.substr(0, split);
        if (part == "." || part == "..") {
            return false;
        }
        if (split == name.npos) {
            break;
        }
        name.remove_prefix(split + 1);
    }
    return true;
}

/**
 * @brief Read the active branch, defaulting to main on an unbranched volume.
 * @param engine Locked volume.
 * @return Empty for a detached historical checkout.
 */
std::string ActiveBranch(Engine& engine) {
    if (!engine.branched_) {
        return "main";
    }
    Row row;
    if (!engine.db_.Read(Data(Table::ACTIVE), row) || row.Value().empty() || row.Value().back()) {
        engine.db_.Fail(EIO);
        return {};
    }
    const auto name = row.Value().substr(0, row.Value().size() - 1);
    if (!name.empty() && !BranchName(name)) {
        engine.db_.Fail(EIO);
        return {};
    }
    return std::string(name);
}

/**
 * @brief Load an exact branch, including the implicit pre-fork main.
 * @param engine Locked reader.
 * @param name Branch name.
 * @param result Receives the validated row.
 * @return True if the branch is present and its head is valid.
 */
bool ReadBranch(Engine& engine, View name, Branch& result) {
    auto& db = engine.db_;
    if (!BranchName(name)) {
        db.Fail(EINVAL);
        return false;
    }
    if (!engine.branched_ && name == "main") {
        result = {"main", {}, engine.snapshot_, 0, true, engine.snapshot_};
        return true;
    }
    Row row;
    if (!db.Read(Data(Table::BRANCH, name), row)) {
        db.Fail(name == "main" ? EIO : ENOENT);
        return false;
    }
    return DecodeBranch(engine, row, ActiveBranch(engine), result) && !db.error_;
}

/**
 * @brief Reserve main and all names still awaiting explicit compaction.
 * @param engine Locked volume.
 * @param name Candidate name.
 * @return True for a new valid name.
 */
bool VacantBranch(Engine& engine, View name) {
    Row   row;
    auto& db = engine.db_;
    if (!BranchName(name)) {
        db.Fail(EINVAL);
    } else if (
        name == "main" || db.Read(Data(Table::BRANCH, name), row) ||
        db.Read(Data(Table::RETIRED_BRANCH, name), row)) {
        db.Fail(EEXIST);
    }
    return !db.error_;
}

/**
 * @brief Check legacy commits, commits with layer hints and publication edges.
 * @param child Graph id allocated after both parents.
 * @param row Immutable node value.
 * @return True if all fields are structurally valid.
 */
bool ValidParents(Number child, const Row& row) {
    const auto size = row.Value().size();
    if (child <= 0 || (size != 16 && size != 24 && size != 32) || row.Int() < 0 ||
        row.Int() >= child || row.Int(1) < 0 || row.Int(1) >= child ||
        (row.Int(1) && (!row.Int() || row.Int() == row.Int(1)))) {
        return false;
    }
    if (size == 32) {
        return row.Int(1) && row.Int(2) == child && row.Int(3) > 0 && row.Int(3) <= child;
    }
    return size == 16 || (row.Int(2) > 0 && row.Int(2) < child);
}

/**
 * @brief Verify a publication and the reverse entry used for idempotent retries.
 * @param engine Locked workspace.
 * @param branch Decoded branch with a separately readable tree.
 * @return Publishing generation or zero for a commit or a malformed record.
 */
Number Publisher(Engine& engine, const Branch& branch) {
    if (branch.node_ == branch.head_) {
        return 0;
    }
    auto& db = engine.db_;
    Row   layer, index;
    if (!db.Need(Data(Table::PARENTS, branch.node_), layer, 32) ||
        !ValidParents(branch.node_, layer) || layer.Int(1) != branch.head_ ||
        !db.Need(Data(Table::PUBLICATION, layer.Int(3), branch.head_), index, 8) ||
        index.Int() != branch.node_) {
        db.Fail(EIO);
        return 0;
    }
    return layer.Int(3);
}

namespace {

/**
 * @brief Read a single immutable graph node and validate both backward links.
 * @param db Database with sticky errors.
 * @param child Version being expanded, including pruned branch history.
 * @param row Receives the two parent fields on success.
 * @return False at a pre-graph boundary or if reading failed.
 */
bool Parents(Database& db, Number child, Row& row) {
    if (!db.Read(Data(Table::PARENTS, child), row)) {
        /*
         * Old volumes and pruning before the first branch can leave a prefix
         * with no links. A hole inside the recorded graph is an I/O error.
         */
        const Data prefix(Table::PARENTS);
        if (db.Read(prefix, row, 1, prefix) &&
            (row.Key().size() != 9 || child >= Field(row.Key(), 1))) {
            db.Fail(EIO);
        }
        return false;
    }
    if (!ValidParents(child, row)) {
        db.Fail(EIO);
        return false;
    }
    return true;
}

/**
 * @brief Rank by newest reachable publication, first-parent depth, then smaller local id.
 * @param db Locked metadata store.
 * @param id Common ancestor not contained by a newer common ancestor.
 * @return Ordering key. A failed lookup leaves its error on the database.
 */
std::array<Number, 3> Rank(Database& db, Number id) {
    Row    row;
    Number layer = 0, depth = 0;
    for (auto node = id; node && Parents(db, node, row); node = row.Int()) {
        if (node == id) {
            layer = row.Int(2);
        }
        if (row.Value().size() == 32) {
            break;
        }
        ++depth;
    }
    return {layer, depth, -id};
}

}

/**
 * @brief Find a maximal shared ancestor, considering both parents of every merge.
 * @param engine Locked volume.
 * @param left First head.
 * @param right Second head.
 * @param selected Optional graph node corresponding to the returned readable snapshot.
 * @return Best retained common ancestor or zero for disconnected or missing history.
 */
Number MergeBase(Engine& engine, Number left, Number right, Number* selected) {
    auto& db = engine.db_;
    Row   row;
    if (selected) {
        *selected = 0;
    }

    /*
     * A publication shares its source tree. Keep the graph identity for
     * ancestry decisions and return only the public readable snapshot id.
     */
    const auto resolve = [&](Number node) -> Number {
        auto tree = node;
        if (!db.Read(Data(Table::SNAPSHOT, tree), row)) {
            if (!engine.layers_ || !Parents(db, node, row) || row.Value().size() != 32) {
                return 0;
            }
            tree = row.Int(1);
            if (!db.Read(Data(Table::SNAPSHOT, tree), row)) {
                return 0;
            }
        }
        if (selected) {
            *selected = node;
        }
        return tree;
    };
    const auto [lower, upper] = std::minmax(left, right);
    if (lower <= 0) {
        return 0;
    }
#ifndef STRATA_NO_CACHE
    /*
     * Only positive ancestry is reusable. Pruning can hide a snapshot but
     * cannot change its parents after branching. Abort and reopen clear all
     * proofs. Collisions simply evict the previous exact pair.
     */
    const auto slot = [&](Number node) -> auto& {
        const auto key = static_cast<std::uint64_t>(node) * 0x9e3779b97f4a7c15ULL +
                         static_cast<std::uint64_t>(lower) * 0xbf58476d1ce4e5b9ULL;
        return engine.ancestry_[key >> 58];
    };
    const auto known = [&](Number node) {
        return engine.branched_ && slot(node) == std::pair{node, lower};
    };
    if (known(upper)) {
        return resolve(lower);
    }
#endif
    if (lower == upper) {
        return resolve(lower);
    }

    /*
     * Parents have strictly lower ids. Visit each revision after all incoming
     * edges have arrived. Covered ancestors can never be maximal. Stop when
     * either side has no uncovered path to another possible common ancestor.
     */
    constexpr unsigned kLeft = 1, kRight = 2, kBoth = kLeft | kRight, kCovered = 4;
    std::map<Number, unsigned, std::greater<>> pending{
        { left,  kLeft},
        {right, kRight}
    };
    std::size_t           fromLeft = 1, fromRight = 1;
    Number                best = 0;
    std::array<Number, 3> rank{};
    while (fromLeft && fromRight && !db.error_) {
        const auto [id, reach] = *pending.begin();
        pending.erase(pending.begin());
        fromLeft -= (reach & kLeft) != 0;
        fromRight -= (reach & kRight) != 0;
#ifndef STRATA_NO_CACHE
        /*
         * A node newer than the older head can only have been reached from
         * the newer head. A proof here establishes transitive ancestry.
         */
        if (id > lower && known(id)) {
            best = lower;
            break;
        }
#endif
        unsigned propagate = reach;
        if (reach == kBoth) {
            /*
             * A single base needs no depth walk. For a criss-cross history,
             * rank only maximal candidates, never their shared predecessors.
             */
            if (!best) {
                best = id;
            } else {
                if (!rank[2]) {
                    rank = Rank(db, best);
                }
                const auto candidate = Rank(db, id);
                if (candidate > rank) {
                    rank = candidate;
                    best = id;
                }
            }
            if (!fromLeft || !fromRight || id == lower) {
                break;
            }
            propagate = kCovered;
        }
        if (!Parents(db, id, row)) {
            continue;
        }
        for (const auto parent : {row.Int(), row.Int(1)}) {
            if (!parent) {
                continue;
            }
            auto& prior = pending[parent];
            if (prior == kCovered) {
                continue;
            }
            if (propagate == kCovered) {
                fromLeft -= (prior & kLeft) != 0;
                fromRight -= (prior & kRight) != 0;
                prior = kCovered;
            } else {
                const auto added = propagate & ~prior;
                fromLeft += (added & kLeft) != 0;
                fromRight += (added & kRight) != 0;
                prior |= propagate;
            }
        }
    }
    if (db.error_ || !best) {
        return 0;
    }
#ifndef STRATA_NO_CACHE
    if (best == lower && engine.branched_) {
        slot(upper) = {upper, lower};
    }
#endif
    return resolve(best);
}

/**
 * @brief Require an exact ancestor and a readable tree before forking or publishing.
 * @param engine Locked workspace.
 * @param tip Observed reference node.
 * @param node Requested snapshot or publication node.
 * @return Readable snapshot, or zero with a sticky error.
 */
Number RetainedAncestor(Engine& engine, Number tip, Number node) {
    auto& db = engine.db_;
    Row   row;
    if (!db.Read(Data(Table::SNAPSHOT, node), row) &&
        (!engine.layers_ || !db.Read(Data(Table::PARENTS, node), row) ||
         row.Value().size() != 32)) {
        db.Fail(ENOENT);
        return 0;
    }

    /*
     * Two publications can share a source. Comparing only the readable
     * version would admit a later layer outside the requested history.
     */
    Number     selected = 0;
    const auto tree     = MergeBase(engine, tip, node, &selected);
    if (!tree || selected != node) {
        db.Fail(ENOENT);
        return 0;
    }
    if (tree != node) {
        Branch prior;
        prior.node_ = node;
        prior.head_ = tree;
        if (!Publisher(engine, prior)) {
            return 0;
        }
    }
    return tree;
}

/**
 * @brief Protect each head, the selected baseline and pairwise merge bases during pruning.
 * @param engine Locked workspace, before or during a writer transaction.
 * @param keep Maximum number of distinct readable versions.
 * @return Required ids, or an empty set with an error when the request cannot succeed.
 */
std::set<Number> BranchPins(Engine& engine, Number keep) {
    auto&            db = engine.db_;
    std::set<Number> pins;
    const auto       protect = [&](Number id) {
        if (id <= 0 || id > engine.snapshot_) {
            db.Fail(EIO);
            return false;
        }
        pins.insert(id);
        if (static_cast<Number>(pins.size()) > keep) {
            db.Fail(EBUSY);
            return false;
        }
        return true;
    };

    /*
     * Most impossible requests can be rejected from the heads alone.
     * Keep the sorted heads separate so newly protected merge bases are
     * never treated as additional branches during the pairwise search.
     */
    std::vector<Number> heads;
    db.Scan(Data(Table::BRANCH), [&](const Row& row) {
        if (!protect(row.Int())) {
            return false;
        }
        if (engine.layers_) {
            Branch branch;
            if (!DecodeBranch(engine, row, {}, branch)) {
                return false;
            }
            heads.push_back(branch.node_);
        }
        return true;
    });
    if (db.error_) {
        return {};
    }
    if (engine.layers_) {
        std::sort(heads.begin(), heads.end());
        heads.erase(std::unique(heads.begin(), heads.end()), heads.end());
    } else {
        heads.assign(pins.begin(), pins.end());
    }
    if (!protect(engine.snapshot_) || (engine.baseline_ && !protect(engine.baseline_))) {
        return {};
    }
    for (auto it = heads.begin(); it != heads.end(); ++it) {
        for (auto prior = heads.begin(); prior != it; ++prior) {
            const auto base = MergeBase(engine, *it, *prior);
            if (db.error_ || (base && !protect(base))) {
                return {};
            }
        }
    }
    return pins;
}

/**
 * @brief Capture the current transaction in the immutable workspace catalogue.
 * @param engine Locked writer with a new sequence number.
 * @param label Display name.
 * @param message Display description.
 * @param second Optional incoming graph node.
 * @param first Selected graph node, zero for a detached or legacy checkout.
 */
void Capture(Engine& engine, View label, View message, Number second, Number first) {
    const auto now = std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    /*
     * The newest publication in a stack is also the largest reachable
     * publication id. Derive it from the two immediate parents only.
     */
    first         = first ? first : engine.baseline_;
    Number newest = 0;
    if (engine.layers_) {
        Row row;
        for (const auto parent : {first, second}) {
            if (parent && Parents(engine.db_, parent, row)) {
                newest = std::max(newest, row.Int(2));
            }
        }
    }
    const Data parents(first, second, newest);
    engine.db_.Put(Data(Table::PARENTS, engine.seq_), View(parents).substr(0, newest ? 24 : 16));
    engine.snapshot_ = engine.baseline_ = engine.seq_;
    engine.differences_                 = 0;
    ++engine.snapshot_count_;
    engine.db_.Put(Data(Table::SNAPSHOT, engine.snapshot_), Data(now, label, message));
}

/**
 * @brief Publish a head and a matching checkout selector in one transaction.
 * @param engine Locked writer.
 * @param branch Reference to advance.
 * @param head New or reused snapshot id.
 * @param node Optional graph node when selecting an existing publication.
 */
void Advance(Engine& engine, const Branch& branch, Number head, Number node) {
    const Data key(Table::BRANCH, branch.name_);
    node = node ? node : head;
    if (node != head || branch.generation_) {
        engine.db_.Put(key, Data(head, branch.base_, branch.from_, node, branch.generation_));
    } else {
        engine.db_.Put(key, Data(head, branch.base_, branch.from_));
    }
    if (branch.active_ && engine.baseline_ != head) {
        engine.baseline_    = head;
        engine.differences_ = 0;
        engine.selected_.store(true, std::memory_order_release);
    }
}

/**
 * @brief Check history and drain namespace changes before a branch mutation.
 * @param engine Locked volume.
 * @param clean Refuse to replace local changes or open descriptions.
 * @return True if the operation may proceed.
 */
bool BranchReady(Engine& engine, bool clean) {
#ifdef STRATA_NO_HISTORY
    engine.db_.Fail(ENOTSUP);
#else
    if (engine.batch_) {
        engine.db_.Fail(EBUSY);
    } else {
        engine.FlushMetadata();
        if (clean && (engine.differences_ || !engine.handles_.Active().empty())) {
            engine.db_.Fail(EBUSY);
        }
    }
#endif
    return !engine.db_.error_;
}

}

namespace XOS::Strata {

using namespace Detail;

/**
 * @brief Enumerate branch names using an exclusive seek and a bounded page.
 * @param branches Receives the current page in byte order.
 * @param query Prefix, excluded prefix, exclusive cursor and count.
 * @param next Receives the last returned name if more names match, or null to omit.
 * @return Zero on success or minus one with errno.
 */
int Volume::ListBranches(std::vector<Branch>& branches, const BranchQuery& query, std::string* next)
    const {
    branches.clear();
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return db.Fail(ENOTSUP);
#endif
            if (!query.limit_ || query.limit_ > 1000 || query.prefix_.size() > 255 ||
                query.exclude_prefix_.size() > 255 ||
                query.prefix_.find('\0') != query.prefix_.npos ||
                query.exclude_prefix_.find('\0') != query.exclude_prefix_.npos ||
                (!query.cursor_.empty() && !BranchName(query.cursor_))) {
                return db.Fail(EINVAL);
            }
            const auto active  = ActiveBranch(engine);
            const auto include = [&](View name) {
                return name.starts_with(query.prefix_) && name > query.cursor_ &&
                       (query.exclude_prefix_.empty() || !name.starts_with(query.exclude_prefix_));
            };
            std::string cursor;
            if (!engine.branched_) {
                if (include("main")) {
                    branches.push_back({"main", {}, engine.snapshot_, 0, true, engine.snapshot_});
                }
            } else {
                const Data lower(Table::BRANCH, query.prefix_);
                const auto prefix = View(lower).substr(0, View(lower).size() - 1);
                Row        row;
                const bool after = query.cursor_ >= query.prefix_;
                const Data start(Table::BRANCH, after ? query.cursor_ : query.prefix_);
                bool       found = db.Read(start, row, after ? 2 : 1, prefix);
                while (found && !db.error_) {
                    const auto key = row.Key();
                    if (key.size() < 3 || key.back()) {
                        return db.Fail(EIO);
                    }
                    if (include(key.substr(1, key.size() - 2))) {
                        if (branches.size() == query.limit_) {
                            cursor = branches.back().name_;
                            break;
                        }
                        if (!DecodeBranch(engine, row, active, branches.emplace_back())) {
                            return -1;
                        }
                    }
                    found = db.Read(key, row, 2, prefix);
                }
            }
            if (next) {
                *next = std::move(cursor);
            }
            return 0;
        },
        true);
}

/**
 * @brief Load one reference under the same mutex as snapshot publication.
 * @param name Exact reference name.
 * @param branch Receives its head and fork information.
 * @return Zero or minus one with errno.
 */
int Volume::GetBranch(const std::string& name, Branch& branch) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return engine_->db_.Fail(ENOTSUP);
#else
            return ReadBranch(*engine_, name, branch) ? 0 : -1;
#endif
        },
        true);
}

/**
 * @brief Create a named reference without cloning a namespace.
 * @param name New branch.
 * @param from Existing source branch.
 * @param at Zero for its head or a retained ancestor.
 * @return Zero on acceptance or minus one with errno.
 */
int Volume::ForkBranch(const std::string& name, const std::string& from, std::int64_t at) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall([&] {
        Branch source;
        if (name == "main") {
            return db.Fail(EINVAL);
        }
        if (!BranchReady(engine) || !VacantBranch(engine, name) ||
            !ReadBranch(engine, from, source)) {
            return -1;
        }
        if (at < 0) {
            return db.Fail(EINVAL);
        }
        const auto requested = at ? RetainedAncestor(engine, source.node_, at) : 0;
        if (at && !requested) {
            return -1;
        }
        return ChangeBranch(engine, [&] {
            if (!engine.branched_) {
                if (!engine.snapshot_) {
                    Capture(engine, {}, {});
                    source.head_ = source.node_ = engine.snapshot_;
                }
                /*
                 * A rollback can already have selected a different revision.
                 * Creating a reference must not discard local changes there.
                 */
                engine.branched_ = true;
                source.active_   = engine.baseline_ == source.head_;
                Advance(engine, source, source.head_);
                db.Put(Data(Table::ACTIVE), Data(source.active_ ? "main" : ""));
            }
            const auto head = at ? requested : source.head_;
            const auto node = at && at != source.head_ ? at : source.node_;
            Advance(engine, Branch{name, from, head, head, false}, head, node);
        });
    });
}

/**
 * @brief Switch only a clean workspace. The first mutation projects its writable indexes.
 * @param name Target branch.
 * @return Zero on acceptance, or minus one if the workspace cannot switch safely.
 */
int Volume::CheckoutBranch(const std::string& name) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.ViewCall([&] {
        Branch branch;
        if (!BranchReady(engine, true) || !ReadBranch(engine, name, branch)) {
            return -1;
        }
        if (branch.active_ && engine.baseline_ == branch.head_) {
            return 0;
        }
        const int status = ChangeBranch(engine, [&] {
            engine.db_.Put(Data(Table::ACTIVE), Data(name));
            engine.baseline_    = branch.head_;
            engine.differences_ = 0;
            engine.selected_.store(true, std::memory_order_release);
        });
        if (!status) {
            engine.oldest_view_ = std::min(engine.oldest_view_, branch.head_);
        }
        return status;
    });
}

/**
 * @brief Remove an inactive branch while retaining a tombstone until compaction.
 * @param name Named branch other than main.
 * @param expected Optional expected head.
 * @return Zero on acceptance or minus one with errno.
 */
int Volume::RemoveBranch(const std::string& name, std::int64_t expected) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.ViewCall([&] {
        auto&  db = engine.db_;
        Branch branch;
        if (!BranchReady(engine) || !ReadBranch(engine, name, branch)) {
            return -1;
        }
        if (name == "main" || expected < 0) {
            return db.Fail(EINVAL);
        }
        if (branch.active_ || (expected && branch.head_ != expected)) {
            return db.Fail(branch.active_ ? EBUSY : EAGAIN);
        }
        return ChangeBranch(engine, [&] {
            db.Erase(Data(Table::BRANCH, name));
            db.Put(Data(Table::RETIRED_BRANCH, name), Data(branch.head_));
        });
    });
}

}
