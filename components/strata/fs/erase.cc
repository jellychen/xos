/**
 * @file erase.cc
 * @brief Redact versioned content and persist pending external key retirement.
 */

#include "engine.h"

#include "history.h"

#include <algorithm>
#include <map>

namespace XOS::Strata {

using namespace Detail;

namespace {

/**
 * @brief Validate the opaque random key name before passing it to an external service.
 * @param key Candidate identifier without a terminator.
 * @return True for exactly 32 bytes encoded in lowercase hexadecimal.
 */
bool ValidKey(View key) {
    return key.size() == 64 && key.find_first_not_of("0123456789abcdef") == key.npos;
}

/**
 * @brief Check for pending revocations using an exact path field, including its terminator.
 * @param db Locked metadata database.
 * @param path Canonical file or directory name.
 * @return True when the original operation still needs external revocation.
 */
bool Pending(Database& db, const std::string& path) {
    Data prefix(Table::REVOKE, path);
    Row  row;
    return db.Read(prefix, row, 1) && row.Key().starts_with(View(prefix));
}

/**
 * @brief Finish only revocations already committed by a verified erasure.
 * @param engine Locked volume with the original external key provider.
 * @param path Original selection. A reused live name must not be traversed here.
 * @param retry Accept an already missing key only on replay after a possible interruption.
 */
void FinishRevocations(Engine& engine, const std::string& path, bool retry) {
    auto& db = engine.db_;
    if (!Pending(db, path)) {
        if (retry) {
            db.Fail(ENOENT);
        }
        return;
    }

    /*
     * External key destruction is irreversible. Roll back queue removals on any
     * failure, so a crash between Destroy and commit leaves an idempotent retry.
     */
    engine.Change([&] {
        Data prefix(Table::REVOKE, path);
        db.Scan(prefix, [&](const Row& row) {
            auto key = row.Value();
            if (row.Key().size() != View(prefix).size() + 8 || key.size() != 65 || key.back() ||
                !ValidKey(key.substr(0, 64))) {
                db.Fail(EIO);
                return false;
            }
            int error = engine.keys_->Destroy(std::string(key.substr(0, 64)));
            if (error && !(retry && error == ENOENT)) {
                db.Fail(error);
                return false;
            }
            db.Erase(row.Key());
            return !db.error_;
        });
    });
}

/**
 * @brief Require access to every selected key before changing any metadata.
 * @param keys Original external provider.
 * @param id Validated key name.
 * @return Zero when the key is present, otherwise the provider's positive errno.
 */
int CheckKey(KeyStore& keys, const std::string& id) {
    Secret                  secret{};
    int                     status = keys.Load(id, secret);
    volatile unsigned char* bytes  = secret.data();
    for (std::size_t i = 0; i < secret.size(); ++i) {
        bytes[i] = 0;
    }
    return status;
}

}

/**
 * @brief Preflight the target, redact retained states and journal pending key revocations.
 * @param path Absolute path within the volume.
 * @param protectedOnly True to require cryptographic key destruction.
 * @param directory Require a directory target and include historical descendants.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Erase(const std::string& path, bool protectedOnly, bool directory) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run([&] {
        auto& db = engine.db_;
        if (engine.batch_) {
            return db.Fail(EBUSY);
        }
        auto name = Clean(db, path);
        if (name == "/") {
            return db.Fail(EPERM);
        }
        if (protectedOnly && (!engine.keys_ || engine.options_.unsafe_no_sync_)) {
            return db.Fail(ENOTSUP);
        }
        if (Pending(db, name)) {
            return db.Fail(EINPROGRESS);
        }
        auto info = Get(engine, name);
        if (db.error_) {
            return -1;
        }
        if (directory != IsDirectory(info)) {
            return db.Fail(directory ? ENOTDIR : EISDIR);
        }

        /*
         * A directory includes all retained descendants, even those no longer
         * live. A single file follows its birth identity through earlier renames.
         */
        std::map<Number, std::string> identities;
        auto                          collect = [&](const Version& item) {
            if (!item.mode_ || IsDirectory(item)) {
                return true;
            }
            if (protectedOnly && item.key_.empty()) {
                db.Fail(ENOTSUP);
                return false;
            }
            if (!protectedOnly && !item.key_.empty()) {
                db.Fail(EPERM);
                return false;
            }
            if (item.identity_ <= 0 || (protectedOnly && !ValidKey(item.key_))) {
                db.Fail(EIO);
                return false;
            }
            auto [entry, inserted] = identities.try_emplace(item.identity_, item.key_);
            if (!inserted && entry->second != item.key_) {
                db.Fail(EIO);
                return false;
            }
            return true;
        };
        auto prefix = name + "/";
        if (directory) {
            Data start(Table::REVISION, prefix);
            db.Scan(View(start).substr(0, View(start).size() - 1), [&](const Row& row) {
                return collect(DecodeVersion(db, row.Value())) && !db.error_;
            });
        } else {
            collect(info);
        }
        if (db.error_) {
            return -1;
        }

        for (const auto fd : engine.handles_.Active()) {
            const auto& handle = *engine.handles_.Find(fd);
            if (handle.path_ == name || (directory && handle.path_.starts_with(prefix)) ||
                identities.contains(Get(engine, handle.path_).identity_)) {
                return db.Fail(EBUSY);
            }
        }
        if (protectedOnly) {
            for (const auto& [identity, id] : identities) {
                if (int error = CheckKey(*engine.keys_, id)) {
                    return db.Fail(error);
                }
            }
        }

        /*
         * Redact and queue in one durable transaction. Redact rejects a surviving
         * live alias outside the selection before any external key can be retired.
         */
        engine.Change([&] {
            auto live = Tree(engine, name);
            for (auto it = live.rbegin(); it != live.rend() && !db.error_; ++it) {
                Publish(engine, *it, {});
            }
            for (const auto& [identity, id] : identities) {
                Redact(engine, identity);
                if (db.error_) {
                    return;
                }
                if (protectedOnly) {
                    db.Put(Data(Table::REVOKE, name, identity), Data(id));
                }
            }
            if (directory) {
                RedactDirectories(engine, name);
            }
            Touch(engine, name);

            /*
             * Redaction also affects historical aliases that no longer have live entries.
             */
#ifndef STRATA_NO_CACHE
            engine.read_cache_.Clear();
#endif
            engine.Recount();
        });
        if (protectedOnly && !db.error_ && !identities.empty()) {
            FinishRevocations(engine, name, false);
            if (db.error_) {
                db.error_ = EINPROGRESS;
            }
        }
        return 0;
    });
}

/**
 * @brief Redact an ordinary file's history without claiming physical erasure.
 * @param path Absolute path within the volume.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Purge(const std::string& path) {
    return Erase(path, false, false);
}

/**
 * @brief Destroy the key and remove all retained revisions of a closed protected file.
 * @param path Absolute live file path.
 * @return Zero after revocation, or minus one with errno. ResumeShred retries pending keys.
 */
int Volume::Shred(const std::string& path) {
    return Erase(path, true, false);
}

/**
 * @brief Shred a closed directory tree, including protected files retained only by snapshots.
 * @param path Absolute live directory path other than the volume root.
 * @return Zero after all revocations, or minus one with errno. Rejects ordinary content.
 * @details No snapshot can restore the erased content. A vault failure after redaction
 * leaves persistent revocations to finish with the same external provider.
 */
int Volume::ShredDirectory(const std::string& path) {
    return Erase(path, true, true);
}

/**
 * @brief Finish a previously committed erasure without touching any new path contents.
 * @param path Original absolute path. Supply the same vault used for the original operation.
 * @return Zero when finished, or minus one with errno. ENOENT means no pending operation.
 */
int Volume::ResumeShred(const std::string& path) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run([&] {
        auto& db = engine.db_;
        if (engine.batch_) {
            return db.Fail(EBUSY);
        }
        if (!engine.keys_ || engine.options_.unsafe_no_sync_) {
            return db.Fail(ENOTSUP);
        }
        auto name = Clean(db, path);
        if (name == "/") {
            return db.Fail(EPERM);
        }
        FinishRevocations(engine, name, true);
        return 0;
    });
}

}
