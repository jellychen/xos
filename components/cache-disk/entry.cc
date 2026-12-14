/**
 * @file entry.cc
 * @brief Generation-bound I/O and cancellable sparse operations.
 */

#include "entry.h"

#include "database.h"
#include "transaction.h"

namespace XOS::CacheDisk {

using Detail::Statement;
using Detail::Transaction;

/**
 * @brief Binds a private cache view to a generation after registration.
 * @param cache Shared storage owner.
 * @param key Original public identifier.
 */
Entry::Entry(const Cache& cache, std::string_view key) : view_(cache), key_(key) {
    view_.lifetime_.reset();
}

/**
 * @brief Reclaims detached storage on final release.
 */
Entry::~Entry() {
    if (!view_.id_) {
        return;
    }
    /*
     * A concurrent reopen can replace the weak slot before this destructor
     * acquires the lock. Never release the replacement's pin.
     */
    auto& state = *view_.state_;
    try {
        Transaction transaction(state.mutex_, state.db_);
        auto        slot = state.handles_.find(view_.id_);
        if (slot != state.handles_.end() && !slot->second.expired()) {
            return;
        }
        state.handles_.erase(view_.id_);
        Statement(state.db_, "DELETE FROM pins WHERE owner=?1", view_.id_).Next();
        Statement(state.db_, "DELETE FROM entries WHERE id=?1 AND typeof(key)='integer'", view_.id_)
            .Next();
        transaction.Commit();
    } catch (...) {
        /*
         * A failed final deletion is retried by startup cleanup after exclusive open.
         */
    }
}

/**
 * @brief Returns the original identifier even after Doom.
 * @return Key borrowed until final release.
 */
const std::string& Entry::Key() const noexcept {
    return key_;
}

/**
 * @brief Detaches only this generation from future lookups.
 */
void Entry::Doom() {
    auto&           state = *view_.state_;
    std::lock_guard lock(state.mutex_);
    Statement(
        state.db_, "UPDATE entries SET key=id,cost=0 WHERE id=?1 AND typeof(key)='blob'", view_.id_)
        .Next();
}

/**
 * @brief Looks up the pinned generation including detached data.
 * @return Current lengths and last use in Unix microseconds.
 */
EntryInfo Entry::Inspect() const {
    return view_.Inspect(key_).value();
}

/**
 * @brief Reads a regular stream.
 * @param offset First byte.
 * @param length Maximum count.
 * @param stream Regular stream index.
 * @return Owned bytes, empty at EOF.
 */
std::string Entry::Read(std::int64_t offset, std::int64_t length, int stream) const {
    return view_.Read(key_, offset, length, stream).value();
}

/**
 * @brief Replaces bytes in a regular stream.
 * @param offset First byte.
 * @param data Borrowed bytes.
 * @param stream Regular stream index.
 * @param truncate Drop subsequent bytes when true.
 * @return Number of bytes written.
 */
std::size_t Entry::Write(std::int64_t offset, std::string_view data, int stream, bool truncate) {
    view_.Write(key_, offset, data, stream, truncate);
    return data.size();
}

/**
 * @brief Persists an optional two-bit index hint.
 * @param hint Value in the range zero to three.
 * @throws std::invalid_argument On larger values.
 */
void Entry::SetHint(std::uint8_t hint) {
    if (hint > 3) {
        throw std::invalid_argument("Expected two hint bits");
    }
    auto&           state = *view_.state_;
    std::lock_guard lock(state.mutex_);
    Statement(state.db_, "UPDATE attributes SET hint=?1 WHERE owner=?2", hint, view_.id_).Next();
}

/**
 * @brief Tests whether sparse access has been established.
 * @return True for a sparse entry.
 */
bool Entry::CouldBeSparse() const {
    auto&           state = *view_.state_;
    std::lock_guard lock(state.mutex_);
    Statement       row(state.db_, "SELECT mode FROM attributes WHERE owner=?1", view_.id_);
    return row.Next() && row.Number() == 2;
}

/**
 * @brief Reserves the sole sparse operation slot.
 * @return Cancellation flag whose last release frees the slot.
 * @throws std::logic_error When another sparse operation is pending.
 */
std::shared_ptr<std::atomic<bool>> Entry::Reserve() {
    std::lock_guard lock(gate_);
    if (!pending_.expired()) {
        throw std::logic_error("Sparse I/O already pending");
    }

    /*
     * The final token release happens after the transaction guard. Waiters can
     * enqueue new work without blocking a worker on the cancelled operation.
     */
    auto signal = std::make_shared<std::promise<void>>();
    auto token  = std::shared_ptr<std::atomic<bool>>(
        new std::atomic<bool>(false), [signal](std::atomic<bool>* value) {
            delete value;
            signal->set_value();
        });
    ready_   = signal->get_future().share();
    pending_ = token;
    return token;
}

/**
 * @brief Requests cooperative cancellation without discarding completion.
 */
void Entry::CancelSparseIO() {
    std::lock_guard lock(gate_);
    if (auto token = pending_.lock()) {
        token->store(true);
    }
}

/**
 * @brief Checks whether another sparse operation may start.
 * @return False until the pending operation has finished or rolled back.
 */
bool Entry::ReadyForSparseIO() const {
    std::lock_guard lock(gate_);
    return pending_.expired();
}

/**
 * @brief Reads consecutive bytes up to the first hole.
 * @param offset First byte.
 * @param length Maximum count.
 * @return Owned sparse data.
 */
std::string Entry::ReadSparse(std::int64_t offset, std::int64_t length) {
    auto token   = Reserve();
    auto view    = view_;
    view.cancel_ = token.get();
    return view.ReadSparse(key_, offset, length).value();
}

/**
 * @brief Queues a cancellable sparse read.
 * @param queue Worker retaining this generation through completion.
 * @param offset First byte.
 * @param length Maximum count.
 * @return Future containing bytes or the operation error.
 */
std::future<std::string>
Entry::ReadSparseAsync(IoQueue& queue, std::int64_t offset, std::int64_t length) {
    return queue.Submit([self = shared_from_this(), pending = Reserve(), offset, length]() mutable {
        /*
         * Release the reservation before the future becomes ready, even on failure.
         */
        auto token   = std::move(pending);
        auto view    = self->view_;
        view.cancel_ = token.get();
        view.CheckCancelled();
        return view.ReadSparse(self->key_, offset, length).value();
    });
}

/**
 * @brief Writes sparse bytes without filling holes.
 * @param offset First byte.
 * @param data Borrowed nonempty bytes.
 * @return Number of bytes written.
 */
std::size_t Entry::WriteSparse(std::int64_t offset, std::string_view data) {
    auto token   = Reserve();
    auto view    = view_;
    view.cancel_ = token.get();
    view.WriteSparse(key_, offset, data);
    return data.size();
}

/**
 * @brief Queues a cancellable sparse replacement.
 * @param queue Worker retaining this generation through completion.
 * @param offset First byte.
 * @param data Owned bytes transferred to the job.
 * @return Future containing written length or the operation error.
 */
std::future<std::size_t>
Entry::WriteSparseAsync(IoQueue& queue, std::int64_t offset, std::string data) {
    return queue.Submit(
        [self = shared_from_this(), pending = Reserve(), offset, data = std::move(data)]() mutable {
            /*
             * Release the reservation before the future becomes ready, even on failure.
             */
            auto token   = std::move(pending);
            auto view    = self->view_;
            view.cancel_ = token.get();
            view.CheckCancelled();
            view.WriteSparse(self->key_, offset, data);
            return data.size();
        });
}

/**
 * @brief Finds the first stored interval in a window.
 * @param offset First byte.
 * @param length Window size.
 * @return Start and length, or nullopt when unavailable.
 */
std::optional<Cache::Range> Entry::Available(std::int64_t offset, std::int64_t length) {
    auto token   = Reserve();
    auto view    = view_;
    view.cancel_ = token.get();
    return view.Available(key_, offset, length);
}

/**
 * @brief Queues a cancellable sparse range query.
 * @param queue Worker retaining this generation through completion.
 * @param offset First byte.
 * @param length Window size.
 * @return Future containing the clipped range or operation error.
 */
std::future<std::optional<Cache::Range>>
Entry::AvailableAsync(IoQueue& queue, std::int64_t offset, std::int64_t length) {
    return queue.Submit([self = shared_from_this(), pending = Reserve(), offset, length]() mutable {
        /*
         * Release the reservation before the future becomes ready, even on failure.
         */
        auto token   = std::move(pending);
        auto view    = self->view_;
        view.cancel_ = token.get();
        view.CheckCancelled();
        return view.Available(self->key_, offset, length);
    });
}

/**
 * @brief Returns the shared fence for the pending reservation.
 * @return Ready notification independent of the operation's error status.
 */
std::shared_future<void> Entry::WhenReady() const {
    std::lock_guard lock(gate_);
    if (ready_.valid()) {
        return ready_;
    }
    std::promise<void> signal;
    signal.set_value();
    return signal.get_future().share();
}

/**
 * @brief Overrides wall-clock time for deterministic cache tests.
 * @param time Unix microseconds.
 */
void Entry::SetLastUsedTimeForTest(std::int64_t time) {
    auto&           state = *view_.state_;
    std::lock_guard lock(state.mutex_);
    Statement(state.db_, "UPDATE entries SET stamp=?1 WHERE id=?2", time, view_.id_).Next();
}

/**
 * @brief Schedules a read that survives release of the caller's handle.
 * @param queue Worker retaining this generation until completion.
 * @param offset First byte.
 * @param length Maximum byte count.
 * @param stream Regular stream index.
 * @return Future carrying owned bytes or a storage error.
 */
std::future<std::string>
Entry::ReadAsync(IoQueue& queue, std::int64_t offset, std::int64_t length, int stream) {
    return queue.Submit([self = shared_from_this(), offset, length, stream] {
        return self->Read(offset, length, stream);
    });
}

/**
 * @brief Schedules an owning regular write.
 * @param queue Worker retaining this generation until completion.
 * @param offset First byte.
 * @param data Owned replacement bytes.
 * @param stream Regular stream index.
 * @param truncate Drop the suffix when true.
 * @return Future carrying the committed byte count or an error.
 */
std::future<std::size_t> Entry::WriteAsync(
    IoQueue&     queue,
    std::int64_t offset,
    std::string  data,
    int          stream,
    bool         truncate) {
    return queue.Submit(
        [self = shared_from_this(), offset, data = std::move(data), stream, truncate] {
            return self->Write(offset, data, stream, truncate);
        });
}

}
