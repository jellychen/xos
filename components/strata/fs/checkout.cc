/**
 * @file checkout.cc
 * @brief Maintain net differences on mutation and project selected snapshots on demand.
 */

#include "history.h"

#include "links.h"

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Store one path's visible difference alongside the pinned predecessor.
 * @param engine Exclusive writer after the last content link has been published.
 * @param path Canonical live path.
 * @param row Change index entry for the newest snapshot.
 * @param rebuild Count the whole entry instead of the change from its preceding flag.
 * @return Contribution to the difference count.
 */
Number Compare(Engine& engine, const std::string& path, const Row& row, bool rebuild) {
    auto& db = engine.db_;
    if ((row.Value().size() != 8 && row.Value().size() != 16) || row.Int() < 0 ||
        row.Int() > engine.snapshot_ || row.Int(1) < 0 || row.Int(1) > 1) {
        db.Fail(EIO);
        return 0;
    }
    const auto   saved = Find(engine, path, engine.baseline_);
    const auto   live  = Find(engine, path);
    const Number prior = row.Int(1);
    const Number different =
        saved.mode_ != live.mode_ || saved.size_ != live.size_ || saved.key_ != live.key_ ||
        Rebound(saved, live) ||
        (live.mode_ && !IsDirectory(live) && live.size_ && saved.version_ != live.version_ &&
         !SameContent(engine, path, saved, live));
    if (different != prior) {
        db.Put(row.Key(), Data(row.Int(), different));
    }
    return rebuild ? different : different - prior;
}

}

/**
 * @brief Account for net changes after a write has installed its final block links.
 */
void Engine::CompareChanges() {
    Row row;
    for (const auto& path : comparisons_) {
        if (!db_.Read(Data(Table::CHANGE, snapshot_, path), row)) {
            db_.Fail(EIO);
            break;
        }
        differences_ += Compare(*this, path, row, false);
    }
    comparisons_.clear();
    if (differences_ < 0) {
        db_.Fail(EIO);
    }
}

/**
 * @brief Recompute the change count on upgrade, redaction or removal of the baseline.
 */
void Engine::Recount() {
    comparisons_.clear();
    differences_ = 0;
    if (!snapshot_) {
        return;
    }
    db_.Scan(Data(Table::CHANGE, snapshot_), [&](const Row& row) {
        auto key = row.Key();
        if (key.size() < 11 || key[9] != '/' || key.back()) {
            db_.Fail(EIO);
            return false;
        }
        differences_ += Compare(*this, std::string(key.substr(9, key.size() - 10)), row, true);
        return !db_.error_;
    });
}

/**
 * @brief Prepare writable indexes and descriptor bindings on first mutation after checkout.
 * @details The persisted selector is already authoritative for direct reads. Only
 * the final selection in a series of rollbacks needs a writable projection. Crash
 * recovery sees either that selector or the fully rebuilt indexes in one transaction.
 */
void Engine::Project() {
    auto pending = handles_;
    projecting_  = true;
    Change([&] {
        selected_.store(false, std::memory_order_release);

        /*
         * Preserve each replaced open file once across all of its descriptors.
         * A descriptor detached by a previous selection cannot reattach on roll-forward.
         */
        std::set<std::string> pinned;
        for (const auto fd : pending.Active()) {
            auto&       handle = *pending.Find(fd);
            const auto& name   = handles_.Find(fd)->path_;
            if (name.starts_with('@')) {
                continue;
            }
            auto old = Get(*this, name);
            if (old.version_ > oldest_view_) {
                handle.path_ = "@" + std::to_string(seq_) + name;
                if (pinned.insert(name).second) {
                    Publish(*this, handle.path_, old, name);
                }
            }
        }

        /*
         * Each restored predecessor is shared once. A strict successor seek also
         * visits entries created in the newest change set during projection.
         */
        Row  change;
        bool found = db_.Read(Data(Table::CHANGE, baseline_), change, 1);
        while (found && change.Key().starts_with(View(Data(Table::CHANGE)))) {
            auto key = change.Key();
            if (key.size() < 11 || key[9] != '/' || key.back() || Field(key, 1) > snapshot_) {
                db_.Fail(EIO);
                break;
            }
            std::string path(key.substr(9, key.size() - 10));
            auto        live = Find(*this, path);
            if (live.version_ != seq_ && live.version_ > baseline_) {
                auto saved    = Find(*this, path, baseline_);
                saved.source_ = saved.version_;
                Publish(*this, path, saved);
            }
            if (Field(key, 1) == snapshot_ && change.Int(1)) {
                db_.Put(key, Data(change.Int()));
            }
            found = db_.Read(key, change, 2);
        }
    });
    projecting_ = false;
    if (!db_.error_) {
        oldest_view_ = kMax;
        std::swap(handles_, pending);
#ifndef STRATA_NO_CACHE
        open_index_.Rebuild(*this);
#endif
    }
}

}
