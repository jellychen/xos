/**
 * @file log.cc
 * @brief Recovery limits, format isolation, metadata space errors and checkpoint reuse.
 */

#include <components/strata/fs/dev.h>

#include "../../components/strata/fs/container.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <thread>

namespace {

using namespace XOS::Strata;
using Path = std::filesystem::path;

/**
 * @brief Fail at the first unexpected result or storage error.
 * @param valid Required invariant.
 * @param line Test line.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Metadata log failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Use synchronous metadata transactions without asynchronous test interference.
 * @return Explicit log format with manual checkpoints.
 */
Options Settings() {
    Options options{.metadata_backend_ = MetadataBackend::LOG, .log_wal_ = false};
    options.metadata_checkpoint_bytes_ = 0;
    options.gc_interval_ms_            = 0;
    options.workspace_                 = false;
    return options;
}

/**
 * @brief Copy a completed container and flip one byte in a selected region.
 * @param file Known-good source.
 * @param copy New test-only path.
 * @param offset Physical offset in the copy.
 */
void Damage(const Path& file, const Path& copy, std::streamoff offset) {
    STRATA_EXPECT(std::filesystem::copy_file(file, copy));
    std::fstream stream(copy, std::ios::binary | std::ios::in | std::ios::out);
    stream.seekg(offset);
    int byte = stream.get();
    STRATA_EXPECT(byte >= 0);
    stream.seekp(offset);
    stream.put(static_cast<char>(byte ^ 1));
    stream.close();
    STRATA_EXPECT(stream.good());
}

/**
 * @brief Never silently materialize a previous version when a published block is bad.
 * @param root Private directory containing only test fixtures.
 */
void Corruption(const Path& root) {
    const auto file    = root / "verified";
    auto       options = Settings();
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        STRATA_EXPECT(volume.Mkdir("/saved") == 0);
        STRATA_EXPECT(volume.Shutdown() == 0);
    }

    /*
     * Initial root and one directory mutation use two sectors and two log blocks.
     * The newest descriptor is in sector one. A torn tail outside it is ignored.
     */
    const auto length = std::filesystem::file_size(file);
    STRATA_EXPECT(length == 4 * 4096);
    Damage(file, root / "block", 8192 + 20);
    Damage(file, root / "one", 4096 + 8);
    Damage(root / "one", root / "root", 8192 - 512 + 8);
    {
        /*
         * One surviving descriptor must recover the latest accepted commit
         * and repair the other before another loss in the opposite copy.
         */
        Version info;
        Volume  restored;
        STRATA_EXPECT(
            restored.Attach(root / "one", options) == 0 && restored.Stat("/saved", info) == 0 &&
            restored.Shutdown() == 0);
        Damage(root / "one", root / "two", 8192 - 512 + 32);
        Volume again;
        STRATA_EXPECT(again.Attach(root / "two", options) == 0 && again.Stat("/saved", info) == 0);
    }
    /*
     * The descriptor CRC must cover the M4 extent table as well. Verify that
     * repair of one damaged map survives a second tear in the opposite half.
     */
    Damage(file, root / "map-one", 4096 + 512 + 8);
    Damage(root / "map-one", root / "map-both", 4096 + 2048 + 8);
    {
        Version info;
        Volume  restored;
        STRATA_EXPECT(
            restored.Attach(root / "map-one", options) == 0 && restored.Stat("/saved", info) == 0 &&
            restored.Shutdown() == 0);
        Damage(root / "map-one", root / "map-two", 4096 + 2048 + 8);
        Volume again;
        STRATA_EXPECT(
            again.Attach(root / "map-two", options) == 0 && again.Stat("/saved", info) == 0);
    }
    STRATA_EXPECT(std::filesystem::copy_file(file, root / "short"));
    std::filesystem::resize_file(root / "short", length - 1);
    for (auto name : {"block", "root", "short", "map-both"}) {
        Volume rejected;
        STRATA_EXPECT(rejected.Attach(root / name, options) < 0 && errno == EIO);
    }
    {
        std::ofstream out(file, std::ios::app | std::ios::binary);
        out << "unpublished";
        out.close();
        STRATA_EXPECT(out.good());
    }
    Volume  volume;
    Version info;
    STRATA_EXPECT(volume.Attach(file, options) == 0 && volume.Stat("/saved", info) == 0);
    STRATA_EXPECT(volume.Mkdir("/after") == 0 && volume.Shutdown() == 0);
    Volume check;
    STRATA_EXPECT(check.Attach(file, options) == 0 && check.Stat("/after", info) == 0);
}

/**
 * @brief Enforce per-open memory limits and resume a trim interrupted after publication.
 * @param file Fresh test-only volume.
 */
void ResumeTail(const Path& file) {
    auto options = Settings();
    for (const auto bytes : {Options::min_metadata_bytes_ - 1, Options::max_metadata_bytes_ + 1}) {
        options.metadata_memory_bytes_ = bytes;
        Volume rejected;
        STRATA_EXPECT(rejected.Attach(file, options) < 0 && errno == EINVAL);
        STRATA_EXPECT(!std::filesystem::exists(file));
    }
    options.metadata_memory_bytes_ = Options::min_metadata_bytes_;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0 && volume.Mkdir("/kept") == 0);
    Space usage;
    STRATA_EXPECT(volume.Usage(usage) == 0 && usage.metadata_memory_ < (29LL << 20));
    STRATA_EXPECT(volume.Shutdown() == 0);

    /*
     * Leave an unreferenced suffix without any remaining discard marker.
     * Initial recovery must schedule work before the one-minute periodic deadline.
     */
    const auto committed = std::filesystem::file_size(file);
    std::filesystem::resize_file(file, committed + 1048576);
    options.metadata_memory_bytes_ = Options::max_metadata_bytes_;
    options.gc_interval_ms_        = 60000;
    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::filesystem::file_size(file) != committed) {
        STRATA_EXPECT(std::chrono::steady_clock::now() < end);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Version kept;
    STRATA_EXPECT(reopened.Stat("/kept", kept) == 0 && reopened.Shutdown() == 0);
}

/**
 * @brief Reject wrong-format opens and keep exclusive volume ownership across backends.
 * @param root Private test location.
 */
void Isolation(const Path& root) {
    for (auto backend : {MetadataBackend::SQLITE, MetadataBackend::LOG}) {
        if (!SupportsBackend(backend)) {
            continue;
        }
        auto    file              = root / (backend == MetadataBackend::LOG ? "log" : "sqlite");
        Options options           = Settings();
        options.metadata_backend_ = backend;
        Options other             = options;
        other.metadata_backend_ =
            backend == MetadataBackend::LOG ? MetadataBackend::SQLITE : MetadataBackend::LOG;
        Volume writer;
        STRATA_EXPECT(writer.Attach(file, options) == 0 && writer.Mkdir("/kept") == 0);
        Volume second;
        STRATA_EXPECT(second.Attach(file, options) < 0 && errno == EBUSY);
        STRATA_EXPECT(writer.Shutdown() == 0);
        auto size = std::filesystem::file_size(file);
        STRATA_EXPECT(second.Attach(file, other) < 0);
        STRATA_EXPECT(std::filesystem::file_size(file) == size);
        Version info;
        STRATA_EXPECT(second.Attach(file, options) == 0 && second.Stat("/kept", info) == 0);
    }
}

/**
 * @brief Confirm no-space errors before publication allow a checked retry.
 * @param file New log volume.
 */
void Capacity(const Path& file) {
    Volume volume;
    auto   options = Settings();
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    const auto size = std::filesystem::file_size(file);
    STRATA_EXPECT(volume.SetCapacity(size) == 0);
    STRATA_EXPECT(volume.Mkdir("/blocked") < 0 && errno == ENOSPC);
    Version info;
    STRATA_EXPECT(volume.Stat("/blocked", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Reclaim() < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.SetCapacity(0) == 0 && volume.Mkdir("/blocked") == 0);
    STRATA_EXPECT(volume.Shutdown() == 0);
    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.Stat("/blocked", info) == 0);
}

/**
 * @brief Simulate failure of the first or second durability barrier.
 * @param file Private test volume with a previously acknowledged row.
 */
void BarrierFailure(const Path& file) {
    using namespace XOS::Strata::Detail;
    const auto path    = file.string();
    const auto options = Settings();
    int        fresh   = 0;
    Database   db;
    STRATA_EXPECT(db.Open(path.c_str(), RegisterContainer(), options, fresh) && fresh);
    db.Put("protected", "stable");
    STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);
    for (int failure : {1, 2}) {
        STRATA_EXPECT(db.Begin(true) == SQLITE_OK);
        db.Put("pending", "whole");
        auto*       host   = Backing(db).host_;
        const auto* native = host->pMethods;
        auto        hooks  = *native;

        /*
         * The test owns the single connection. The production VFS is never
         * patched globally and every unselected barrier reaches the real file.
         */
        static decltype(hooks.xSync) original  = nullptr;
        static int                   remaining = 0;
        original                               = native->xSync;
        remaining                              = failure;
        hooks.xSync                            = [](sqlite3_file* target, int flags) {
            return --remaining == 0 ? SQLITE_IOERR_FSYNC : original(target, flags);
        };
        host->pMethods = &hooks;
        STRATA_EXPECT(db.End(true) == SQLITE_IOERR_FSYNC && !remaining);
        host->pMethods = native;
        STRATA_EXPECT(db.CanUndoPublication() == (failure == 1));
        db.Close();
        STRATA_EXPECT(db.Open(path.c_str(), RegisterContainer(), options, fresh) && !fresh);
        Row row;
        STRATA_EXPECT(db.Read("protected", row) && row.Value() == "stable");
        const bool published = db.Read("pending", row);
        STRATA_EXPECT(!db.error_ && (!published || (failure == 2 && row.Value() == "whole")));
        STRATA_EXPECT(db.End(false) == SQLITE_OK);
    }
}

/**
 * @brief Exceed the arena several times inside one transaction, then undo and retry.
 * @param file Scratch database whose complete working set is larger than its cache.
 */
void Spill(const Path& file) {
    using namespace XOS::Strata::Detail;
    const auto path                = file.string();
    auto       options             = Settings();
    options.mapped_read_bytes_     = 2 << 20;
    options.metadata_memory_bytes_ = Options::min_metadata_bytes_;
    int      fresh                 = 0;
    Database db;
    STRATA_EXPECT(db.Open(path.c_str(), RegisterContainer(), options, fresh) && fresh);
    db.Put("before", "durable");
    STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);

    /*
     * Vary the first field to distinguish equal-sized rows. A refilled cache
     * must not expose the unpublished version after an explicit rollback.
     */
    constexpr int kRows = 9000;
    std::string   payload(8192, 's');
    for (int pass = 0; pass < 2; ++pass) {
        STRATA_EXPECT(db.Begin(true) == SQLITE_OK);
        db.Erase("before");
        for (int i = 0; i < kRows; ++i) {
            std::memcpy(payload.data(), &i, sizeof(i));
            db.Put(Data(Table::CONFIG, i), payload);
            STRATA_EXPECT(!db.error_);
        }
        STRATA_EXPECT(db.End(pass == 1) == SQLITE_OK);
        Row row;
        STRATA_EXPECT(db.Begin(false) == SQLITE_OK);
        STRATA_EXPECT(db.Read("before", row) == (pass == 0));
        STRATA_EXPECT(!db.error_ && (!pass ? row.Value() == "durable" : true));
        STRATA_EXPECT(db.Read(Data(Table::CONFIG, 1), row) == (pass == 1));
        STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);
    }
    db.Close();
    STRATA_EXPECT(db.Open(path.c_str(), RegisterContainer(), options, fresh) && !fresh);
    Backing(db).window_.limit_ = options.mapped_read_bytes_;
    Space usage;
    db.MetadataUsage(usage);
    STRATA_EXPECT(usage.metadata_memory_ < (64LL << 20) && usage.metadata_pages_ > (64LL << 20));
    STRATA_EXPECT(usage.metadata_log_ < (4LL << 20));
    int index = 0;
    db.Scan(Data(Table::CONFIG), [&](const Row& row) {
        std::memcpy(payload.data(), &index, sizeof(index));
        STRATA_EXPECT(row.Key() == View(Data(Table::CONFIG, index)) && row.Value() == payload);
        ++index;
        return true;
    });
    STRATA_EXPECT(index == kRows && !db.error_);
    for (int i = 0; i < kRows; i += 2) {
        db.Erase(Data(Table::CONFIG, i));
    }
    STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);
    db.Close();
    STRATA_EXPECT(db.Open(path.c_str(), RegisterContainer(), options, fresh) && !fresh);
    db.Put(Data(Table::CONFIG, 42), "replacement");
    STRATA_EXPECT(db.Vacuum(0) == SQLITE_OK && db.End(true) == SQLITE_OK);
    db.Close();
    STRATA_EXPECT(db.Open(path.c_str(), RegisterContainer(), options, fresh) && !fresh);
    Row row;
    for (int i = 0; i < kRows; ++i) {
        std::memcpy(payload.data(), &i, sizeof(i));
        const bool found = db.Read(Data(Table::CONFIG, i), row);
        STRATA_EXPECT(!db.error_ && found == (i % 2 != 0 || i == 42));
        STRATA_EXPECT(!found || row.Value() == (i == 42 ? View("replacement") : View(payload)));
    }
    STRATA_EXPECT(db.End(false) == SQLITE_OK);
}

/**
 * @brief Bound ordinary compaction and exercise the long-separator fallback.
 * @param file Test-only log path.
 */
void MergePolicy(const Path& file) {
    using namespace XOS::Strata::Detail;
    Metadata::Root state;
    state.count_ = 5;
    for (unsigned i = 0; i < state.count_; ++i) {
        state.runs_[i].pages_ = 256U << i;
    }
    STRATA_EXPECT(state.MergeInputs(256) == 4);
    state.runs_[0].pages_ = 6000;
    STRATA_EXPECT(!state.MergeInputs(256));
    state.count_ = Metadata::kRuns;
    STRATA_EXPECT(state.MergeInputs(256) == 1);

    /*
     * Each leaf holds three cells and each first-level node holds four
     * separators. The first level exceeds the eight-page inline buffer.
     */
    auto options                       = Settings();
    options.metadata_checkpoint_bytes_ = 4096;
    const auto        name             = file.string();
    const std::string value(640, 'x');
    auto              key = [](int i) {
        std::string result(8000, 'k');
        result[0] = static_cast<char>(i + 1);
        return result;
    };
    int      fresh = 0;
    Database db;
    STRATA_EXPECT(db.Open(name.c_str(), RegisterContainer(), options, fresh) && fresh);
    for (int i = 0; i < 192; ++i) {
        db.Put(key(i), value);
    }
    STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);
    db.Close();
    STRATA_EXPECT(db.Open(name.c_str(), RegisterContainer(), options, fresh) && !fresh);
    Row row;
    for (int i = 191; i >= 0; --i) {
        const auto current = key(i);
        STRATA_EXPECT(db.Read(current, row) && row.Value() == value);
        STRATA_EXPECT(db.Read(current + "z", row, -1, current) && row.Key() == current);
        STRATA_EXPECT(!db.Read(current + "z", row, -1, current + "x") && !db.error_);
    }

    /*
     * Prime both negative bounds, then insert in a previously empty range
     * and force a new run. A stale bound would hide the new path.
     */
    db.Put("pa", "left");
    db.Put("pc", "middle");
    db.Put("pe", "right");
    STRATA_EXPECT(db.End(true) == SQLITE_OK && db.Begin(true) == SQLITE_OK);
    for (int i = 0; i < 3; ++i) {
        STRATA_EXPECT(!db.Read("pb9", row, -1, "pb") && !db.error_);
        STRATA_EXPECT(!db.Read("pd9", row, -1, "pd") && !db.error_);
        STRATA_EXPECT(db.Read("pc", row, -1, "pc") && row.Value() == "middle");
    }
    db.Put("pb1", "new");
    db.Erase("pc");
    STRATA_EXPECT(db.End(true) == SQLITE_OK && db.Begin(false) == SQLITE_OK);
    STRATA_EXPECT(db.Read("pb9", row, -1, "pb") && row.Value() == "new");
    STRATA_EXPECT(!db.Read("pc", row, -1, "pc") && !db.error_);
}

/**
 * @brief Span multiple stripes and repeatedly rotate a compacted checkpoint into the prefix.
 * @param file Test-only log path.
 */
void Checkpoints(const Path& file) {
    using namespace XOS::Strata::Detail;
    Options options                    = Settings();
    options.metadata_checkpoint_bytes_ = 8192;
    std::string  name                  = file.string();
    std::string  value(512, 'a');
    std::mt19937 rng(985);
    for (auto& byte : value) {
        byte = static_cast<char>(rng());
    }
    int      fresh = 0;
    Database db;
    STRATA_EXPECT(db.Open(name.c_str(), RegisterContainer(), options, fresh) && fresh);
    for (int i = 0; i < 1500; ++i) {
        db.Put(Data(Table::CONFIG, i), value);
    }
    STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);
    STRATA_EXPECT(db.Begin(true) == SQLITE_OK);
    for (int i = 0; i < 1500; i += 2) {
        db.Erase(Data(Table::CONFIG, i));
    }
    STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);

    /*
     * Repeatedly replace the same keys, including an empty secondary value.
     * The committed end must move backward at least once without losing data.
     */
    bool reused = false;
    auto end    = Backing(db).index_;
    for (int i = 0; i < 22; ++i) {
        STRATA_EXPECT(db.Begin(true) == SQLITE_OK);
        for (int k = 1; k < 480; k += 2) {
            db.Put(Data(Table::CONFIG, k), value);
        }
        db.Put(Data(Table::CONFIG, 1501), Data(i));
        db.Put(Data(Table::CONFIG, 1503));
        STRATA_EXPECT(!db.error_ && db.End(true) == SQLITE_OK);
        reused = reused || Backing(db).index_ < end;
        end    = Backing(db).index_;
        db.Close();
        STRATA_EXPECT(db.Open(name.c_str(), RegisterContainer(), options, fresh) && !fresh);
        Row row;
        STRATA_EXPECT(db.Read(Data(Table::CONFIG, 1501), row) && row.Int() == i);
        STRATA_EXPECT(db.Read(Data(Table::CONFIG, 1503), row) && row.Value().empty());
        for (int k = 0; k < 1500; ++k) {
            const bool exists = db.Read(Data(Table::CONFIG, k), row);
            STRATA_EXPECT(!db.error_ && exists == (k % 2 != 0));
            STRATA_EXPECT(!exists || row.Value() == value);
        }
        STRATA_EXPECT(db.End(true) == SQLITE_OK);
    }
    STRATA_EXPECT(reused);
}

}

/**
 * @brief Run all log-only invariants on isolated volumes.
 * @return Zero after all checks pass.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-log-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(std::filesystem::create_directory(root));
    Corruption(root);
    Isolation(root);
    ResumeTail(root / "resume");
    Capacity(root / "capacity");
    BarrierFailure(root / "barriers");
    Spill(root / "spill");
    MergePolicy(root / "policy");
    Checkpoints(root / "rotations");
    STRATA_EXPECT(std::filesystem::remove_all(root) > 0);
    return 0;
}
