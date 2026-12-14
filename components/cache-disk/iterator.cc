/**
 * @file iterator.cc
 * @brief Bounded row traversal without materializing a key list.
 */

#include "iterator.h"

#include "database.h"
#include "statement.h"

namespace XOS::CacheDisk {

/**
 * @brief Snapshots the highest currently allocated row.
 * @param cache Source cache.
 */
Iterator::Iterator(const Cache& cache) : cache_(cache) {
    cache_.lifetime_.reset();
    std::lock_guard   lock(cache_.state_->mutex_);
    Detail::Statement row(cache_.state_->db_, "SELECT max(id) FROM entries");
    row.Next();
    limit_ = row.Number();
}

/**
 * @brief Skips rows removed between selection and handle acquisition.
 * @return Next handle or null at end.
 */
std::shared_ptr<Entry> Iterator::Next() {
    while (last_ < limit_) {
        std::string key;
        {
            std::lock_guard   lock(cache_.state_->mutex_);
            Detail::Statement row(
                cache_.state_->db_,
                "SELECT id,key FROM entries WHERE id>?1 AND id<=?2 AND typeof(key)='blob' ORDER BY "
                "id LIMIT 1",
                last_,
                limit_);
            if (!row.Next()) {
                last_ = limit_;
                return {};
            }
            last_ = row.Number();
            key   = row.Bytes(1);
        }
        if (auto item = cache_.Acquire(key, true, false, nullptr, last_)) {
            return item;
        }
    }
    return {};
}

}
