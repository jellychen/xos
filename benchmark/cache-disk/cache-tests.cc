/**
 * @file cache-tests.cc
 * @brief Exercises persistent disk cache behavior against an in-memory byte model.
 */

#include "components/cache-disk/cache.h"
#include "components/cache-disk/iterator.h"

#include <sqlite3.h>

#include <random>
#include <stdexcept>
#include <thread>

namespace {

using XOS::CacheDisk::Cache;

/**
 * @brief Keeps assertions active in release builds.
 * @param condition Expected cache invariant.
 * @throws std::runtime_error On failed verification.
 */
void Check(bool condition) {
    if (!condition) {
        throw std::runtime_error("Disk cache invariant failed");
    }
}

/**
 * @brief Verifies detached generations and atomic open policies.
 * @param path Isolated cache directory.
 */
void TestHandles(const std::filesystem::path& path) {
    using XOS::CacheDisk::Entry;
    std::shared_ptr<Entry> old;
    {
        Cache cache(path, 128);
        Check(!cache.Open("key"));
        bool created = false;
        old          = cache.OpenOrCreate("key", &created);
        Check(created && old->Key() == "key");
        Check(cache.OpenOrCreate("key", &created) == old && !created);
        Check(!cache.CreateEntry("key"));
        old->Write(0, "header");
        old->Write(4, "body", 1);
        Check(cache.Read("key", 4, 4, 1) == "body");
        old->SetHint(3);
        Check(cache.Hint("key") == 3);
        old->Doom();
        Check(!cache.Open("key") && cache.Size() == 0 && cache.Hint("key") == 0);
        auto fresh = cache.CreateEntry("key");
        fresh->Write(0, "new");
        old->Write(0, "old", 0, true);
        old->Doom();
        Check(old->Inspect().sizes_[1] == 8 && old->Read(0, 3) == "old");
        Check(cache.Get("key") == "new" && cache.Size() == 6);
        cache.Clear();
        Check(cache.Count() == 0 && fresh->Read(0, 3) == "new");
        cache.Put("key", "again");
        auto pinned = cache.Open("key");
        cache.Resize(0);
        Check(cache.Count() == 0 && pinned->Read(0, 5) == "again");
        const auto stats = cache.GetStats();
        Check(stats.evictions_ == 1 && stats.writes_ >= 5 && stats.hits_ >= 3);
        cache.Resize(128);
        Check(cache.MaxFileSize("key") == 125);
        auto item = cache.OpenOrCreate("persist");
        item->SetHint(2);
        item->WriteSparse(9, "x");
        Check(item->CouldBeSparse());
        item->Write(0, "control");
        Check(item->Read(0, 7) == "control");
        try {
            item->Write(0, "invalid", 2);
            Check(false);
        } catch (const std::logic_error&) {
            Check(item->Inspect().sparse_bytes_ == 1);
        }
        try {
            old->WriteSparse(0, "invalid");
            Check(false);
        } catch (const std::logic_error&) {
            Check(old->Read(4, 4, 1) == "body");
        }
    }
    Check(old->Read(4, 4, 1) == "body");
    old.reset();

    /*
     * Reopen after every database owner has been destroyed.
     */
    Cache reopened(path, 0);
    Check(reopened.Hint("persist") == 2 && reopened.Count() == 1);
    reopened.Put("other", "v");
    const auto keys   = reopened.Keys();
    auto       cursor = reopened.Iterate();
    auto       first  = cursor.Next();
    Check(first && first->Key() == "persist");
    Check(cursor.Next()->Key() == "other" && !cursor.Next());
    Check(keys == reopened.Keys());
    reopened.Clear();
    reopened.Idle();
}

/**
 * @brief Holds a worker behind a barrier for deterministic cancellation and close tests.
 * @param path Empty cache directory.
 */
void TestQueue(const std::filesystem::path& path) {
    using XOS::CacheDisk::IoQueue;
    Cache              cache(path);
    IoQueue            queue;
    auto               entry = cache.OpenOrCreate("pending");
    std::promise<void> release;
    auto               block     = queue.Submit([wait = release.get_future()] { wait.wait(); });
    auto               operation = entry->WriteSparseAsync(queue, 5, "drop");
    bool               busy      = false;
    try {
        (void)entry->ReadSparse(0, 1);
    } catch (const std::logic_error&) {
        busy = true;
    }
    bool keyBusy = false;
    try {
        (void)cache.ReadSparse("pending", 0, 1);
    } catch (const std::logic_error&) {
        keyBusy = true;
    }
    entry->CancelSparseIO();
    entry.reset();
    auto       reopened = cache.Open("pending");
    auto       ready    = reopened->WhenReady();
    const bool waiting  = !reopened->ReadyForSparseIO() &&
                          ready.wait_for(std::chrono::seconds(0)) == std::future_status::timeout;
    release.set_value();
    block.get();
    Check(busy && keyBusy && waiting);
    ready.get();
    bool notified = false;
    queue.Then(ready, [&](std::shared_future<void> result) {
        result.get();
        notified = true;
    });
    Check(queue.Poll() == 1 && notified);

    /*
     * Completion must run on the owner thread even when cancellation wins.
     */
    const auto owner     = std::this_thread::get_id();
    int        callbacks = 0;
    queue.Then(std::move(operation), [&](std::future<std::size_t> done) {
        try {
            (void)done.get();
        } catch (const std::system_error& error) {
            if (error.code() == std::errc::operation_canceled &&
                std::this_thread::get_id() == owner) {
                ++callbacks;
            }
        }
    });
    queue.Drain();
    Check(callbacks == 1 && reopened->ReadyForSparseIO() && !reopened->Available(0, 20));
    Check(reopened->WriteSparseAsync(queue, 5, "keep").get() == 4);
    Check(reopened->AvailableAsync(queue, 0, 20).get() == Cache::Range(5, 4));
    auto read = reopened->ReadSparseAsync(queue, 5, 4);
    reopened->Doom();
    reopened.reset();
    cache.Put("pending", "replacement");
    queue.Then(std::move(read), [&](std::future<std::string> done) {
        if (done.get() == "keep") {
            ++callbacks;
        }
    });
    queue.Drain();
    Check(callbacks == 2 && cache.Get("pending") == "replacement");
    cache.Clear();
}

/**
 * @brief Ensures volatile stores are independent and priority dispatch is stable.
 */
void TestMemory() {
    auto memory = Cache::Memory(90);
    auto first  = memory.OpenOrCreate("first");
    first->Write(0, "data");
    first->SetLastUsedTimeForTest(123);
    Check(memory.Size(123, 124) == 9 && !Cache::Memory().Get("first"));
    memory.Clear(123, 124);
    Check(memory.Count() == 0 && first->Read(0, 4) == "data");

    /*
     * Start a barrier before posting work so both priorities are queued together.
     */
    XOS::CacheDisk::IoQueue queue;
    std::promise<void>      started;
    std::promise<void>      release;
    auto                    barrier = queue.Submit([&started, wait = release.get_future()] {
        started.set_value();
        wait.wait();
    });
    started.get_future().wait();
    std::string order;
    auto        low  = queue.Submit([&order] { order += 'L'; }, 1);
    auto        high = queue.Submit([&order] { order += 'H'; }, 3);
    auto        next = queue.Submit([&order] { order += 'N'; }, 3);
    release.set_value();
    queue.Drain();
    Check(order == "HNL");
}

/**
 * @brief Separates backend destruction from entry completion ownership.
 */
void TestCompletionLifetime() {
    XOS::CacheDisk::IoQueue queue;
    bool                    dropped   = true;
    bool                    completed = false;
    bool                    opened    = false;
    {
        auto cache = Cache::Memory();
        cache.Post(
            queue,
            [](Cache& backend) { return backend.OpenOrCreate("job"); },
            [&](auto result) { opened = result.get()->Key() == "job"; });
        queue.Drain();
        Check(opened);
        auto item = cache.Open("job");
        Check(item->WriteAsync(queue, 0, "value").get() == 5);
        queue.Then(item->ReadAsync(queue, 0, 5), [&](auto result) {
            completed = result.get() == "value";
        });
        cache.Post(
            queue, [](Cache& backend) { return backend.Count(); }, [&](auto) { dropped = false; });
    }
    queue.Drain();
    Check(completed && dropped);
}

/**
 * @brief Checks partial overwrites, truncation and zero-filled extension.
 * @param cache Empty test cache.
 */
void TestStreams(Cache& cache) {
    const std::string key("a\0b", 3);
    cache.Put(key, "header");
    cache.Put(key, "metadata", 2);
    std::string model(95000, 'x');
    cache.Put(key, model, 1);
    cache.Write(key, 32766, "abcd", 1);
    model.replace(32766, 4, "abcd");
    Check(cache.Read(key, 32765, 6, 1) == "xabcdx");

    /*
     * Vary the boundaries independently to catch lost suffixes and stale tails.
     */
    std::mt19937 random(42);
    for (int step = 0; step < 120; ++step) {
        const auto        offset = random() % 100000;
        const std::string bytes(random() % 5000, static_cast<char>(step));
        const bool        truncate = step % 7 == 0;
        cache.Write(key, offset, bytes, 1, truncate);
        if (truncate || model.size() < offset + bytes.size()) {
            model.resize(offset + bytes.size());
        }
        model.replace(offset, bytes.size(), bytes);
        Check(cache.Get(key, 1) == model);
        Check(cache.Size() == static_cast<std::int64_t>(model.size() + 17));
    }
    Check(cache.Get(key) == "header" && cache.Get(key, 2) == "metadata");
    cache.Put(key, "", 1);
    Check(cache.Get(key, 1) == "");
    Check(cache.Remove(key) && !cache.Remove(key) && !cache.Get(key));
}

/**
 * @brief Exercises distant sparse ranges and overlap accounting.
 * @param cache Empty test cache.
 */
void TestSparse(Cache& cache) {
    constexpr std::int64_t kBase = 1LL << 42;
    cache.WriteSparse("s", kBase, "abc");
    cache.WriteSparse("s", kBase + 5, "fgh");
    Check(cache.ReadSparse("s", kBase - 1, 10) == "");
    Check(cache.ReadSparse("s", kBase, 10) == "abc");
    Check(cache.Available("s", 0, kBase + 10) == Cache::Range(kBase, 3));
    cache.WriteSparse("s", kBase + 2, "CDEF");
    Check(cache.Size() == 9 && cache.ReadSparse("s", kBase, 10) == "abCDEFgh");
    Check(cache.Available("s", kBase + 1, 6) == Cache::Range(kBase + 1, 6));
    Check(!cache.Available("s", kBase + 8, 1));
    Check(cache.Inspect("s")->sparse_bytes_ == 8);
    cache.WriteSparse("s", INT64_MAX - 1, "z");
    Check(cache.ReadSparse("s", INT64_MAX - 1, 1) == "z");
    try {
        cache.WriteSparse("s", INT64_MAX, "xy");
        Check(false);
    } catch (const std::invalid_argument&) {
        Check(cache.Size() == 10);
    }
    cache.Clear();
}

/**
 * @brief Simulates a payload checksum failure and replaces the damaged stream.
 * @param path Cache directory with no other active connection.
 */
void TestDamage(const std::filesystem::path& path) {
    {
        Cache cache(path);
        Check(cache.Create("x") && !cache.Create("x"));
        cache.Put("x", "original");
        Check(!cache.Create("x") && cache.Inspect("x")->sizes_[0] == 8);
        Check(cache.Count() == 1 && cache.Touch("x") && !cache.Touch("absent"));
    }

    /*
     * Damage only the checksum to keep SQLite page structure intact.
     */
    sqlite3*   db   = nullptr;
    const auto file = (path / "cache-v1.sqlite3").u8string();
    Check(sqlite3_open(reinterpret_cast<const char*>(file.c_str()), &db) == SQLITE_OK);
    Check(sqlite3_exec(db, "UPDATE chunks SET hash=-1", nullptr, nullptr, nullptr) == SQLITE_OK);
    Check(sqlite3_close(db) == SQLITE_OK);
    Cache cache(path);
    bool  rejected = false;
    try {
        (void)cache.Get("x");
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(rejected);
    cache.Put("x", "fixed");
    Check(cache.Get("x") == "fixed");
    const auto stamp = cache.Inspect("x")->last_used_;
    Check(cache.Size(stamp, stamp + 1) == 6);
    cache.Clear(stamp, stamp + 1);
    Check(cache.Count() == 0);
}

/**
 * @brief Verifies persistent recency, failed replacement rollback and concurrent writers.
 * @param path Unique scratch directory.
 */
void TestCache(const std::filesystem::path& path) {
    {
        Cache cache(path);
        TestStreams(cache);
        TestSparse(cache);
        cache.Put("a", "one");
        cache.Put("b", "two");
        Check(cache.Get("a") == "one");
    }
    Cache cache(path, 8);
    cache.Put("c", "new");
    Check(cache.Keys() == std::vector<std::string>{"c", "a"});
    try {
        cache.Put("a", "12345678");
        Check(false);
    } catch (const std::length_error&) {
        Check(cache.Get("a") == "one" && cache.Get("c") == "new");
    }
    cache.Resize(4);
    Check(cache.Keys() == std::vector<std::string>{"c"});
    cache.Clear(0, 1);
    Check(cache.Size(0, INT64_MAX) == 4);
    cache.Clear();
    Cache peer(path, 1024);
    Check(cache.Capacity() == 1024);

    /*
     * Disjoint writes to the same entry must survive either transaction order.
     */
    std::thread writer([&peer] {
        for (int index = 0; index < 32; ++index) {
            peer.Write("shared", index * 2, "a");
        }
    });
    for (int index = 0; index < 32; ++index) {
        cache.Write("shared", index * 2 + 1, "b");
    }
    writer.join();
    Check(cache.Size() == 70);
    for (int index = 0; index < 32; ++index) {
        Check(peer.Read("shared", index * 2, 2) == "ab");
    }
}

}

/**
 * @brief Runs the suite in an isolated directory and removes the database.
 * @return Zero when every check passes.
 */
int main() {
    const auto path = std::filesystem::temp_directory_path() /
                      ("cache-test-" + std::to_string(std::random_device{}()));
    Check(std::filesystem::create_directory(path));
    try {
        TestMemory();
        TestCompletionLifetime();
        TestHandles(path);
        TestQueue(path);
        TestDamage(path);
        TestCache(path);
    } catch (...) {
        std::filesystem::remove_all(path);
        throw;
    }
    std::filesystem::remove_all(path);
    return 0;
}
