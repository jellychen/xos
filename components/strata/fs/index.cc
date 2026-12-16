/**
 * @file index.cc
 * @brief Persistent basename index maintained in the same transaction as each path.
 */

#include "index.h"
#include "history.h"

namespace XOS::Strata::Detail {

namespace {
#ifndef STRATA_NO_SEARCH

/**
 * @brief Pack three consecutive UTF-8 bytes into an index key.
 * @param name Canonical basename.
 * @param i Zero-based position with three bytes remaining.
 * @return Unsigned token value represented as a database integer.
 */
Number Token(const std::string& name, std::size_t i) {
    /*
     * Treat UTF-8 bytes as unsigned to avoid sign extension in token keys.
     */
    auto data = reinterpret_cast<const unsigned char*>(name.data() + i);

    return (data[0] << 16) | (data[1] << 8) | data[2];
}

/**
 * @brief Fold ASCII uppercase letters without changing UTF-8 multibyte sequences.
 * @param text UTF-8 input text.
 * @return ASCII-folded copy of the name.
 */
std::string Fold(View text) {
    /*
     * Preserve every non-ASCII byte so no locale-dependent offsets enter the index.
     */
    std::string folded(text);
    for (auto& ch : folded) {
        if (ch >= 'A' && ch <= 'Z') {
            ch += 'a' - 'A';
        }
    }

    return folded;
}
#endif

}

/**
 * @brief Invalidate cached content and update the live name index.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param present Whether the path belongs in the current directory listing.
 * @param unchanged True for content edits that preserve the existing name and parent.
 */
void Index(Engine& engine, const std::string& path, bool present, bool unchanged) {
#ifndef STRATA_NO_CACHE
    if (engine.read_cache_.path_ == path) {
        engine.read_cache_.ClearRange();
    }
#endif

    if (auto it = engine.encoded_.find(path); it != engine.encoded_.end()) {
        engine.cached_ -= CachedFrame::Charge(it->second.bytes_);
        engine.encoded_.erase(it);
    }
    if (auto it = engine.cache_.find(path); it != engine.cache_.end()) {
        engine.cached_ -= it->second.size();
        engine.cache_.erase(it);
    }

    if (unchanged || path == "/" || path.starts_with('@')) {
        return;
    }

    auto& db   = engine.db_;
    auto  base = View(path).substr(path.rfind('/') + 1);
    Data  child(Table::CHILD, Parent(path), base);
    Data  key(Table::NAME, path);
    if (present) {
        db.Put(child);
        db.Put(key);
    } else {
        db.Erase(child);
        db.Erase(key);
    }
#ifndef STRATA_NO_SEARCH
    auto name = Fold(base);
    for (std::size_t i = 0; i + 3 <= name.size(); ++i) {
        Data gram(Table::GRAM, Token(name, i), path);
        if (present) {
            db.Put(gram);
        } else {
            db.Erase(gram);
        }
    }
#endif
}

#ifndef STRATA_NO_SEARCH
/**
 * @brief Rebuild trigram rows after opening a volume written without the search module.
 * @param engine Exclusive writer.
 */
void RebuildTokens(Engine& engine) {
    auto& db = engine.db_;
    db.Scan(Data(Table::GRAM), [&](const Row& row) {
        db.Erase(row.Key());
        return true;
    });
    db.Scan(Data(Table::NAME), [&](const Row& row) {
        auto path = row.Key().substr(1, row.Key().size() - 2);
        auto name = Fold(path.substr(path.rfind('/') + 1));
        for (std::size_t i = 0; i + 3 <= name.size(); ++i) {
            db.Put(Data(Table::GRAM, Token(name, i), path));
        }
        return true;
    });
}
#endif

/**
 * @brief Find current basenames matching a substring under a directory with ASCII case folding.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param term UTF-8 basename fragment, empty to match all names.
 * @param matches Receives matching absolute paths in bytewise order.
 * @param limit Maximum result count, zero for an empty result.
 */
void Search(
    Engine&                   engine,
    const std::string&        path,
    const std::string&        term,
    std::vector<std::string>& matches,
    std::size_t               limit) {
#ifdef STRATA_NO_SEARCH
    (void)engine;
    (void)path;
    (void)term;
    (void)matches;
    (void)limit;
    engine.db_.Fail(ENOTSUP);
#else
    Directory(engine, path);
    if (term.find('\0') != term.npos) {
        engine.db_.Fail(EINVAL);
        return;
    }
    matches.clear();
    if (!limit) {
        return;
    }

    /*
     * The path prefix is part of the seek key. Confirm the entire folded basename
     * before publishing a hit from the first trigram.
     */
    auto key     = Fold(term);
    bool indexed = key.size() >= 3;
    auto prefix  = path == "/" ? path : path + "/";
    Data gram(Table::GRAM, indexed ? Token(key, 0) : 0, prefix);
    Data plain(Table::NAME, prefix);
    auto start = indexed ? View(gram) : View(plain);
    engine.db_.Scan(start.substr(0, start.size() - 1), [&](const Row& row) {
        auto candidate = row.Key().substr(indexed ? 9 : 1);
        candidate.remove_suffix(1);
        auto name = candidate.substr(candidate.rfind('/') + 1);
        if (Fold(name).find(key) != std::string::npos) {
            matches.emplace_back(candidate);
        }
        return matches.size() < limit;
    });
#endif
}

}
